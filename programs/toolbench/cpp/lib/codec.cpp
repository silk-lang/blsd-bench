#include "codec.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace toolb {
namespace {

/// A code that packs groups of bytes into digits of `Bits` bits, with `=` for those that are left over.
template <std::size_t Bits, std::size_t GroupBytes>
class PaddedCode {
public:
    explicit constexpr PaddedCode(std::string_view alphabet) : alphabet_(alphabet) {
        values_.fill(-1);
        for (std::size_t i = 0; i < alphabet.size(); i++) values_[static_cast<unsigned char>(alphabet[i])] = static_cast<std::int8_t>(i);
    }

    std::string encode(std::string_view bytes) const {
        std::string text((bytes.size() + GroupBytes - 1) / GroupBytes * GroupDigits, '=');
        char* to = text.data();
        for (; bytes.size() >= GroupBytes; bytes.remove_prefix(GroupBytes), to += GroupDigits) encodeGroup(bytes.data(), to);
        if (!bytes.empty()) {
            std::array<char, GroupBytes> last{};
            std::array<char, GroupDigits> digits;
            std::ranges::copy(bytes, last.begin());
            encodeGroup(last.data(), digits.data());
            std::copy_n(digits.begin(), digitsFor(bytes.size()), to);
        }
        return text;
    }

    std::optional<std::string> decode(std::string_view text) const {
        if (text.size() % GroupDigits != 0) return std::nullopt;
        if (text.empty()) return "";
        // Only the last group may have padding, and only as much as a number of bytes needs.
        std::array<char, GroupDigits> last;
        last.fill(alphabet_[0]);
        std::string_view digits = text.substr(text.size() - GroupDigits);
        while (digits.ends_with('=')) digits.remove_suffix(1);
        const std::size_t n = digits.size() * Bits / 8;
        if (n == 0 || digitsFor(n) != digits.size()) return std::nullopt;
        std::ranges::copy(digits, last.begin());

        std::string bytes(text.size() / GroupDigits * GroupBytes, '\0');
        char* to = bytes.data();
        for (; text.size() > GroupDigits; text.remove_prefix(GroupDigits), to += GroupBytes)
            if (!decodeGroup(text.data(), to)) return std::nullopt;
        if (!decodeGroup(last.data(), to)) return std::nullopt;
        bytes.resize(bytes.size() - GroupBytes + n);
        return bytes;
    }

private:
    static constexpr std::size_t GroupDigits = GroupBytes * 8 / Bits;
    static constexpr std::size_t digitsFor(std::size_t bytes) { return (bytes * 8 + Bits - 1) / Bits; }

    void encodeGroup(const char* bytes, char* digits) const {
        std::uint64_t group = 0;
        for (std::size_t i = 0; i < GroupBytes; i++) group = group << 8 | static_cast<unsigned char>(bytes[i]);
        for (std::size_t i = GroupDigits; i-- > 0; group >>= Bits) digits[i] = alphabet_[group & ((1u << Bits) - 1)];
    }

    /// False if there is a character that is no digit.
    bool decodeGroup(const char* digits, char* bytes) const {
        std::uint64_t group = 0;
        int all = 0;
        for (std::size_t i = 0; i < GroupDigits; i++) {
            const int value = values_[static_cast<unsigned char>(digits[i])];
            all |= value;
            group = group << Bits | static_cast<unsigned>(value);
        }
        for (std::size_t i = GroupBytes; i-- > 0; group >>= 8) bytes[i] = static_cast<char>(group);
        return all >= 0;
    }

    std::string_view alphabet_;
    std::array<std::int8_t, 256> values_{};
};

constexpr PaddedCode<6, 3> Base64("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
constexpr PaddedCode<5, 5> Base32("ABCDEFGHIJKLMNOPQRSTUVWXYZ234567");

}  // namespace

std::string encodeBase64(std::string_view bytes) { return Base64.encode(bytes); }
std::optional<std::string> decodeBase64(std::string_view text) { return Base64.decode(text); }
std::string encodeBase32(std::string_view bytes) { return Base32.encode(bytes); }
std::optional<std::string> decodeBase32(std::string_view text) { return Base32.decode(text); }

std::string encodeHex(std::string_view bytes) {
    constexpr std::string_view Digits = "0123456789abcdef";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (char c : bytes) {
        text += Digits[static_cast<unsigned char>(c) >> 4];
        text += Digits[c & 15];
    }
    return text;
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::optional<std::string> decodeHex(std::string_view text) {
    if (text.size() % 2 != 0) return std::nullopt;
    std::string bytes;
    bytes.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = hexValue(text[i]), low = hexValue(text[i + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        bytes += static_cast<char>(high << 4 | low);
    }
    return bytes;
}

}  // namespace toolb
