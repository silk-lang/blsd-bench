#include "commands.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "files.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct Line {
    std::string_view text;
    bool hasLf;
    bool operator==(const Line&) const = default;
};
using Lines = std::vector<Line>;

Lines linesOf(std::string_view data) {
    Lines lines;
    while (const auto line = takeLine(data)) lines.push_back({withoutLf(*line), line->ends_with('\n')});
    return lines;
}

// ---------------------------------------------------------------- the patch

struct InvalidPatch {};

/// The lines of one version of a file. The first one has number 1.
struct Side {
    std::uint64_t first = 0, count = 1;
    Lines lines;
};

struct Hunk {
    Side before, after;
};

struct FilePatch {
    std::string oldName, newName;
    std::vector<Hunk> hunks;
};

class PatchParser {
public:
    explicit PatchParser(std::string_view data) : lines_(linesOf(data)) {}

    std::vector<FilePatch> run() {
        std::vector<FilePatch> patches;
        while (at_ < lines_.size()) {
            if (!startsWith(at_, "--- ") || !startsWith(at_ + 1, "+++ ")) {
                at_++;
                continue;
            }
            FilePatch& patch = patches.emplace_back(FilePatch{nameIn(at_), nameIn(at_ + 1), {}});
            at_ += 2;
            while (startsWith(at_, "@@")) patch.hunks.push_back(hunk());
            if (patch.hunks.empty()) throw InvalidPatch{};
        }
        if (patches.empty()) throw InvalidPatch{};
        return patches;
    }

private:
    bool startsWith(std::size_t i, std::string_view start) const { return i < lines_.size() && lines_[i].text.starts_with(start); }

    /// A time may follow after a tab.
    std::string nameIn(std::size_t i) const {
        const std::string_view name = lines_[i].text.substr(4);
        return std::string(name.substr(0, name.find('\t')));
    }

    static void expect(std::string_view& s, std::string_view start) {
        if (!s.starts_with(start)) throw InvalidPatch{};
        s.remove_prefix(start.size());
    }
    static std::uint64_t number(std::string_view& s) {
        const std::string_view digits = s.substr(0, s.find_first_not_of("0123456789"));
        const auto v = parseCount(digits);
        if (!v) throw InvalidPatch{};
        s.remove_prefix(digits.size());
        return static_cast<std::uint64_t>(*v);
    }
    /// `FIRST` or `FIRST,COUNT`.
    static Side range(std::string_view& s) {
        Side side;
        side.first = number(s);
        if (s.starts_with(',')) {
            s.remove_prefix(1);
            side.count = number(s);
        }
        return side;
    }

    Hunk hunk() {
        Hunk h;
        std::string_view header = lines_[at_++].text;
        expect(header, "@@ -");
        h.before = range(header);
        expect(header, " +");
        h.after = range(header);
        expect(header, " @@");
        if (!header.empty() && header[0] != ' ') throw InvalidPatch{};

        // Those that the line before belongs to.
        bool isInBefore = false, isInAfter = false;
        const auto removeLf = [&] {
            if (!isInBefore && !isInAfter) throw InvalidPatch{};
            if (std::exchange(isInBefore, false)) h.before.lines.back().hasLf = false;
            if (std::exchange(isInAfter, false)) h.after.lines.back().hasLf = false;
        };
        for (;;) {
            const bool needsBefore = h.before.lines.size() < h.before.count, needsAfter = h.after.lines.size() < h.after.count;
            const bool isDone = !needsBefore && !needsAfter;
            if (startsWith(at_, "\\")) {
                removeLf();
                at_++;
                if (isDone) return h;
                continue;
            }
            if (isDone) return h;
            if (at_ == lines_.size() || lines_[at_].text.empty()) throw InvalidPatch{};
            const std::string_view line = lines_[at_++].text;
            isInBefore = line[0] == ' ' || line[0] == '-';
            isInAfter = line[0] == ' ' || line[0] == '+';
            if ((!isInBefore && !isInAfter) || (isInBefore && !needsBefore) || (isInAfter && !needsAfter)) throw InvalidPatch{};
            if (isInBefore) h.before.lines.push_back({line.substr(1), true});
            if (isInAfter) h.after.lines.push_back({line.substr(1), true});
        }
    }

    Lines lines_;
    std::size_t at_ = 0;
};

/// Without the first directories.
std::string stripped(std::string_view name, std::int64_t count) {
    for (; count > 0 && !name.empty(); count--) {
        const std::size_t slash = name.find('/');
        const std::size_t next = slash == name.npos ? slash : name.find_first_not_of('/', slash);
        name.remove_prefix(std::min(next, name.size()));
    }
    return std::string(name);
}

// ---------------------------------------------------------------- applying it

class Patcher {
public:
    explicit Patcher(Lines text) : text_(std::move(text)) {}

    /// Returns whether a place for the hunk was found.
    bool apply(const Side& before, const Side& after, std::size_t number) {
        const std::int64_t expected = static_cast<std::int64_t>(before.first + (before.count == 0)) + growth_;
        const auto found = find(before.lines, expected + offset_);
        if (!found) {
            out.print("Hunk #", number, " FAILED at ", before.first, ".\n");
            return false;
        }
        offset_ = *found - expected;
        if (offset_ != 0) out.print("Hunk #", number, " succeeded at ", *found, " (offset ", offset_, offset_ == 1 || offset_ == -1 ? " line).\n" : " lines).\n");
        const auto place = text_.begin() + (*found - 1);
        text_.insert(text_.erase(place, place + std::ssize(before.lines)), after.lines.begin(), after.lines.end());
        growth_ += std::ssize(after.lines) - std::ssize(before.lines);
        return true;
    }

    std::string result() const {
        std::string s;
        for (const Line& line : text_) {
            s += line.text;
            if (line.hasLf) s += '\n';
        }
        return s;
    }

private:
    /// Searches both ways from the line where the lines should be. The first line has number 1.
    std::optional<std::int64_t> find(const Lines& lines, std::int64_t guess) const {
        const std::int64_t last = std::ssize(text_) - std::ssize(lines) + 1;
        for (std::int64_t distance = 0; guess + distance <= last || guess - distance >= 1; distance++)
            for (std::int64_t number : {guess + distance, guess - distance})
                if (number >= 1 && number <= last && std::equal(lines.begin(), lines.end(), text_.begin() + (number - 1))) return number;
        return std::nullopt;
    }

    Lines text_;
    std::int64_t growth_ = 0;  // How many lines there are more than before.
    std::int64_t offset_ = 0;  // How far off the last hunk was.
};

constexpr std::string_view Nothing = "/dev/null";  // The name of a file that does not exist.

/// Returns whether all hunks fit.
bool patchFile(const std::string& path, const FilePatch& patch, bool isReversed) {
    std::string data;
    if (patch.oldName != Nothing || findStatus(path, true) || errno != ENOENT) data = readInput(path);
    out.print("patching file ", path, '\n');
    Patcher patcher(linesOf(data));
    bool isWell = true;
    for (std::size_t i = 0; i < patch.hunks.size(); i++) {
        const auto& [before, after] = patch.hunks[i];
        isWell &= isReversed ? patcher.apply(after, before, i + 1) : patcher.apply(before, after, i + 1);
    }
    const std::string result = patcher.result();
    if (patch.newName != Nothing || !result.empty()) writeFile(path, result);
    else if (::unlink(path.c_str()) != 0) throw FileError(path, errno);
    return isWell;
}

}  // namespace

int runPatch(Args args) {
    Options options(args, "Rp:i:");
    bool isReversed = false;
    std::optional<std::string> countText;
    std::string input = "-";
    while (const char option = options.next()) {
        if (option == 'R') isReversed = true;
        if (option == 'p') countText = options.value();
        if (option == 'i') input = options.value();
    }
    const std::int64_t count = countText ? countArgument(*countText) : 0;
    const Args operands = options.operands();
    expectOperands(operands, 0, 1);
    const std::string data = readInput(input);
    std::vector<FilePatch> patches;
    try {
        patches = PatchParser(data).run();
    } catch (const InvalidPatch&) {
        throw FileError(input, "invalid input");
    }
    int status = 0;
    for (const FilePatch& patch : patches) {
        const std::string path = !operands.empty() ? operands[0] : stripped(patch.newName == Nothing ? patch.oldName : patch.newName, count);
        bool fits = true;
        const bool isWell = reported([&] { fits = patchFile(path, patch, isReversed); });
        status = std::max(status, !isWell ? 2 : !fits ? 1 : 0);
    }
    return status;
}

}  // namespace toolb
