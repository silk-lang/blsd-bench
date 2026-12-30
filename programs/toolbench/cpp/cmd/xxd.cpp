#include "commands.hpp"

#include <algorithm>
#include <optional>
#include <string>

#include "codec.hpp"
#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// The bytes of a dump. The digits of a line are between `: ` and two spaces. Nothing if it is wrong.
std::optional<std::string> parseDump(std::string_view dump) {
    std::string bytes;
    while (const auto line = takeLine(dump)) {
        std::string_view text = withoutLf(*line);
        const std::size_t colon = text.find(": ");
        if (colon == text.npos) continue;
        text.remove_prefix(colon + 2);
        std::string digits(text.substr(0, text.find("  ")));
        std::erase(digits, ' ');
        const auto part = decodeHex(digits);
        if (!part) return std::nullopt;
        bytes += *part;
    }
    return bytes;
}

}  // namespace

int runXxd(Args args) {
    Options options(args, "prc:");
    bool isPlain = false, reverses = false;
    std::optional<std::string> columnsText;
    while (const char option = options.next()) {
        if (option == 'p') isPlain = true;
        if (option == 'r') reverses = true;
        if (option == 'c') columnsText = options.value();
    }
    const auto columns = static_cast<std::uint64_t>(columnsText ? positiveArgument(*columnsText) : isPlain ? 30 : 16);
    const std::string name = inputOperand(options.operands());
    std::string data = readInput(name);
    if (reverses) {
        if (isPlain) std::erase_if(data, isSpace);
        const auto bytes = isPlain ? decodeHex(data) : parseDump(data);
        if (!bytes) throw FileError(name, "invalid input");
        out.write(*bytes);
        return 0;
    }
    const std::string_view all = data;
    for (std::size_t at = 0; at < all.size(); at += std::min<std::uint64_t>(columns, all.size() - at)) {
        const std::string_view row = all.substr(at, columns);
        if (isPlain) {
            out.print(encodeHex(row), '\n');
            continue;
        }
        out.print(toBase(at, 16, 8), ": ");
        for (std::size_t i = 0; i < row.size(); i += 2) {
            const std::string_view pair = row.substr(i, 2);
            out.print(encodeHex(pair), pair.size() == 2 ? " " : "");
        }
        out.repeat(' ', 2 * columns + (columns + 1) / 2 - (2 * row.size() + row.size() / 2) + 1);
        for (char c : row) out.put(isPrintable(c) ? c : '.');
        out.put('\n');
    }
    return 0;
}

}  // namespace toolb
