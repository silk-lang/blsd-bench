#include "commands.hpp"

#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <optional>
#include <string>
#include <utility>

#include "archive.hpp"
#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

struct InvalidInput {};

struct Header {
    mode_t mode;
    std::string name;
};

/// Reads `begin MODE NAME`.
std::optional<Header> parseHeader(std::string_view line) {
    if (!line.starts_with("begin ")) return std::nullopt;
    line.remove_prefix(6);
    const std::size_t digits = std::min(line.find_first_not_of("01234567"), line.size());
    if (digits == 0 || line.size() < digits + 2 || line[digits] != ' ') return std::nullopt;
    mode_t mode = 0;
    for (char c : line.substr(0, digits)) mode = (mode * 8 + static_cast<mode_t>(c - '0')) & 0777;
    return Header{mode, std::string(line.substr(digits + 1))};
}

void decodeLine(std::string_view line, std::string& to) {
    const auto digit = [&](std::size_t i) { return static_cast<unsigned>(line[i] - ' ') & 63; };
    const std::size_t size = digit(0), end = to.size() + size;
    if (line.size() - 1 < (size + 2) / 3 * 4) throw InvalidInput{};
    for (std::size_t i = 1; to.size() < end; i += 4) {
        const unsigned group = digit(i) << 18 | digit(i + 1) << 12 | digit(i + 2) << 6 | digit(i + 3);
        for (int shift = 16; shift >= 0; shift -= 8) to += static_cast<char>(group >> shift);
    }
    to.resize(end);
}

struct File {
    Header header;
    std::string data;
};

File parse(std::string_view text) {
    File file;
    for (;;) {
        const auto line = takeLine(text);
        if (!line) throw InvalidInput{};
        if (auto header = parseHeader(withoutLf(*line))) {
            file.header = std::move(*header);
            break;
        }
    }
    for (;;) {
        const auto line = takeLine(text);
        if (!line) throw InvalidInput{};
        const std::string_view content = withoutLf(*line);
        if (content == "end") return file;
        if (!content.empty()) decodeLine(content, file.data);
    }
}

}  // namespace

int runUudecode(Args args) {
    Options options(args, "o:");
    std::optional<std::string> target;
    while (options.next()) target = options.value();
    const std::string name = inputOperand(options.operands());
    const std::string text = readInput(name);
    try {
        const File file = parse(text);
        if (!target && isUnsafeName(file.header.name)) throw InvalidInput{};
        if (target == "-") {
            out.write(file.data);
            return 0;
        }
        const std::string path = target.value_or(file.header.name);
        const Descriptor to(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666));
        if (!to || ::fchmod(to.get(), file.header.mode) != 0 || !writeAll(to.get(), file.data)) throw FileError(path, errno);
        return 0;
    } catch (const InvalidInput&) {
        throw FileError(name, "invalid input");
    }
}

}  // namespace toolb
