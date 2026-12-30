#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>

#include "codec.hpp"
#include "diag.hpp"
#include "digest.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

template <typename Hash>
std::string hashOf(const std::string& name) {
    static Chunk buffer;
    Input in(name);
    Hash hash;
    for (std::string_view s; !(s = in.read(buffer)).empty();) hash.update(s);
    const auto digest = hash.finish();
    return encodeHex({reinterpret_cast<const char*>(digest.data()), digest.size()});
}

/// Names with a backslash or LF are shown with escapes, and then the line starts with a backslash.
bool needsEscapes(std::string_view name) { return name.find_first_of("\\\n") != name.npos; }

std::string escaped(std::string_view name) {
    std::string s;
    for (char c : name) {
        if (c == '\\') s += "\\\\";
        else if (c == '\n') s += "\\n";
        else s += c;
    }
    return s;
}

std::optional<std::string> unescaped(std::string_view s) {
    std::string name;
    for (std::size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\') {
            name += s[i];
            continue;
        }
        if (++i == s.size() || (s[i] != '\\' && s[i] != 'n')) return std::nullopt;
        name += s[i] == 'n' ? '\n' : '\\';
    }
    return name;
}

struct Expected {
    std::string hash, name;
};

/// Reads what this command prints. The second space may be a `*`.
std::optional<Expected> parseLine(std::string_view line, std::size_t digits) {
    const bool isEscaped = line.starts_with('\\');
    line.remove_prefix(isEscaped);
    if (line.size() < digits + 3 || line[digits] != ' ' || (line[digits + 1] != ' ' && line[digits + 1] != '*')) return std::nullopt;
    const auto bytes = decodeHex(line.substr(0, digits));
    line.remove_prefix(digits + 2);
    const auto name = isEscaped ? unescaped(line) : std::string(line);
    if (!bytes || !name || name->empty()) return std::nullopt;
    return Expected{encodeHex(*bytes), *name};
}

void warn(std::size_t count, std::string_view one, std::string_view many, std::string_view problem) {
    if (count == 0) return;
    std::string text = "WARNING: " + std::to_string(count) + ' ';
    text += count == 1 ? one : many;
    text += problem;
    diag(text);
}

/// Checks the files in a list. Returns the status of the command.
template <typename Hash>
int check(const std::string& list) {
    const std::string data = readInput(list);
    std::size_t lines = 0, bad = 0, unread = 0, different = 0;
    for (std::string_view line : splitLines(data)) {
        lines++;
        const auto expected = parseLine(withoutLf(line), Hash::Size * 2);
        if (!expected) {
            bad++;
            continue;
        }
        std::string found;
        const bool isRead = reported([&] { found = hashOf<Hash>(expected->name); });
        const bool isSame = found == expected->hash;
        out.print(needsEscapes(expected->name) ? "\\" : "", escaped(expected->name), !isRead ? ": FAILED open or read\n" : isSame ? ": OK\n" : ": FAILED\n");
        unread += !isRead;
        different += isRead && !isSame;
    }
    if (bad == lines) {
        FileError(list, "no properly formatted checksum lines found").report();
        return 1;
    }
    warn(bad, "line is", "lines are", " improperly formatted");
    warn(unread, "listed file", "listed files", " could not be read");
    warn(different, "computed checksum", "computed checksums", " did NOT match");
    return unread + different > 0 ? 1 : 0;
}

template <typename Hash>
int runHashsum(Args args) {
    Options options(args, "c");
    bool checks = false;
    while (options.next()) checks = true;
    int status = 0;
    for (const std::string& name : inputOperands(options.operands())) {
        const bool isWell = reported([&] {
            if (checks) status = std::max(status, check<Hash>(name));
            else {
                const std::string hash = hashOf<Hash>(name);
                out.print(needsEscapes(name) ? "\\" : "", hash, "  ", escaped(name), '\n');
            }
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace

int runMd5sum(Args args) { return runHashsum<Md5>(args); }
int runSha1sum(Args args) { return runHashsum<Sha1>(args); }
int runSha256sum(Args args) { return runHashsum<Sha256>(args); }
int runSha512sum(Args args) { return runHashsum<Sha512>(args); }
int runB2sum(Args args) { return runHashsum<Blake2b>(args); }

}  // namespace toolb
