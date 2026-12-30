#include "commands.hpp"

#include <optional>
#include <string>

#include "diag.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// Nothing if an escape is wrong.
std::optional<std::string> decode(std::string_view text) {
    constexpr std::string_view Letters = "abfvr\\", Bytes = "\a\b\f\v\r\\";
    std::string bytes;
    while (!text.empty()) {
        if (text[0] != '\\') {
            const std::string_view plain = text.substr(0, text.find('\\'));
            bytes += plain;
            text.remove_prefix(plain.size());
            continue;
        }
        const std::string_view digits = text.substr(1, 3);
        if (const std::size_t i = digits.empty() ? Letters.npos : Letters.find(digits[0]); i != Letters.npos) {
            bytes += Bytes[i];
            text.remove_prefix(2);
        } else if (digits.size() == 3 && digits[0] <= '3' && digits.find_first_not_of("01234567") == digits.npos) {
            bytes += static_cast<char>((digits[0] - '0') << 6 | (digits[1] - '0') << 3 | (digits[2] - '0'));
            text.remove_prefix(4);
        } else {
            return std::nullopt;
        }
    }
    return bytes;
}

}  // namespace

int runUnvis(Args args) {
    const std::string name = inputOperand(operandsOnly(args));
    const auto bytes = decode(readInput(name));
    if (!bytes) throw FileError(name, "invalid input");
    out.write(*bytes);
    return 0;
}

}  // namespace toolb
