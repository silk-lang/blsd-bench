#include "commands.hpp"

#include <algorithm>
#include <iterator>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"

namespace toolb {
namespace {

constexpr std::uint64_t MaxCells = 25'000'000;

struct Line {
    std::string_view text;  // With its LF.
    std::size_t id;         // The same for lines with the same text.
};
using Lines = std::vector<Line>;

/// A line that is in both files (`=`), or only in the first (`-`) or second one (`+`). The places are where both files
/// are at that step.
struct Step {
    char kind;
    std::size_t first, second;
};
using Steps = std::vector<Step>;

/// Steps between lines that both files have.
struct Block {
    std::size_t begin, end;
};

/// Finds a longest common subsequence, and out of those one that removes lines as early as possible.
Steps compare(std::span<const Line> a, std::span<const Line> b, std::size_t offset) {
    // Where removing a line is at least as good as adding one, from the last pair of lines to the first.
    const std::size_t width = b.size() + 1;
    std::vector<bool> removes(a.size() * width);
    std::vector<std::uint32_t> row(width), below(width);
    for (std::size_t i = a.size(); i-- > 0; std::swap(row, below)) {
        row[b.size()] = 0;
        for (std::size_t j = b.size(); j-- > 0;) {
            if (a[i].id == b[j].id) {
                row[j] = below[j + 1] + 1;
            } else {
                removes[i * width + j] = below[j] >= row[j + 1];
                row[j] = std::max(below[j], row[j + 1]);
            }
        }
    }
    Steps steps;
    std::size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        char kind;
        if (i == a.size()) kind = '+';
        else if (j == b.size()) kind = '-';
        else if (a[i].id == b[j].id) kind = '=';
        else kind = removes[i * width + j] ? '-' : '+';
        steps.push_back({kind, offset + i, offset + j});
        i += kind != '+';
        j += kind != '-';
    }
    return steps;
}

std::vector<Block> changesIn(const Steps& steps) {
    std::vector<Block> blocks;
    for (std::size_t i = 0; i < steps.size(); i++) {
        if (steps[i].kind == '=') continue;
        const std::size_t begin = i;
        while (i < steps.size() && steps[i].kind != '=') i++;
        blocks.push_back({begin, i});
    }
    return blocks;
}

class Printer {
public:
    Printer(const Lines& first, const Lines& second, const Steps& steps) : first_(first), second_(second), steps_(steps) {}

    void normal(Block block) const {
        const std::size_t removed = count(block, '-'), added = block.end - block.begin - removed;
        const Step at = steps_[block.begin];
        // The added lines may start before or after the removed ones, but both start at the same places.
        if (removed > 0) range(at.first + 1, at.first + removed);
        else out.print(at.first);
        out.put(removed == 0 ? 'a' : added == 0 ? 'd' : 'c');
        if (added > 0) range(at.second + 1, at.second + added);
        else out.print(at.second);
        out.put('\n');
        lines(block, '-', "< ");
        if (removed > 0 && added > 0) out.write("---\n");
        lines(block, '+', "> ");
    }

    /// Changes with up to three lines around them. Those that are near each other are in one hunk.
    void unified(std::span<const Block> blocks) const {
        constexpr std::size_t Context = 3;
        while (!blocks.empty()) {
            std::size_t n = 1;
            while (n < blocks.size() && blocks[n].begin - blocks[n - 1].end <= 2 * Context) n++;
            const Block hunk{blocks[0].begin - std::min(blocks[0].begin, Context), std::min(blocks[n - 1].end + Context, steps_.size())};
            const std::size_t both = count(hunk, '=');
            out.write("@@ -");
            size(steps_[hunk.begin].first, both + count(hunk, '-'));
            out.write(" +");
            size(steps_[hunk.begin].second, both + count(hunk, '+'));
            out.write(" @@\n");
            std::size_t at = hunk.begin;
            for (const Block& block : blocks.first(n)) {
                lines({at, block.begin}, '=', " ");
                lines(block, '-', "-");
                lines(block, '+', "+");
                at = block.end;
            }
            lines({at, hunk.end}, '=', " ");
            blocks = blocks.subspan(n);
        }
    }

private:
    std::size_t count(Block block, char kind) const {
        return static_cast<std::size_t>(std::ranges::count(std::span(steps_).subspan(block.begin, block.end - block.begin), kind, &Step::kind));
    }
    void lines(Block block, char kind, std::string_view mark) const {
        for (std::size_t i = block.begin; i < block.end; i++) {
            const Step& step = steps_[i];
            if (step.kind != kind) continue;
            const std::string_view text = kind == '+' ? second_[step.second].text : first_[step.first].text;
            out.print(mark, text);
            if (!text.ends_with('\n')) out.write("\n\\ No newline at end of file\n");
        }
    }
    static void range(std::size_t first, std::size_t last) {
        out.print(first);
        if (last != first) out.print(',', last);
    }
    static void size(std::size_t place, std::size_t count) {
        out.print(place + (count > 0));
        if (count != 1) out.print(',', count);
    }

    const Lines &first_, &second_;
    const Steps& steps_;
};

}  // namespace

int runDiff(Args args) {
    Options options(args, "u");
    bool isUnified = false;
    while (options.next()) isUnified = true;
    const Args operands = options.operands();
    expectOperands(operands, 2, 2);
    const std::string data1 = readInput(operands[0]), data2 = readInput(operands[1]);
    std::unordered_map<std::string_view, std::size_t> ids;
    const auto linesOf = [&](std::string_view rest) {
        Lines lines;
        while (const auto line = takeLine(rest)) lines.push_back({*line, ids.try_emplace(*line, ids.size()).first->second});
        return lines;
    };
    const Lines first = linesOf(data1), second = linesOf(data2);

    // What is the same at the start and at the end does not need a search.
    const std::size_t most = std::min(first.size(), second.size());
    std::size_t before = 0, after = 0;
    while (before < most && first[before].id == second[before].id) before++;
    while (after < most - before && first[first.size() - 1 - after].id == second[second.size() - 1 - after].id) after++;
    const auto middle = [&](const Lines& lines) { return std::span(lines).subspan(before, lines.size() - before - after); };
    const std::span<const Line> a = middle(first), b = middle(second);
    if (std::uint64_t{a.size()} * b.size() > MaxCells) {
        diag("input too large");
        return 2;
    }
    Steps steps;
    for (std::size_t i = 0; i < before; i++) steps.push_back({'=', i, i});
    std::ranges::copy(compare(a, b, before), std::back_inserter(steps));
    for (std::size_t i = after; i > 0; i--) steps.push_back({'=', first.size() - i, second.size() - i});

    const std::vector<Block> changes = changesIn(steps);
    if (changes.empty()) return 0;
    const Printer printer(first, second, steps);
    if (isUnified) {
        out.print("--- ", operands[0], "\n+++ ", operands[1], '\n');
        printer.unified(changes);
    } else {
        for (const Block& change : changes) printer.normal(change);
    }
    return 1;
}

}  // namespace toolb
