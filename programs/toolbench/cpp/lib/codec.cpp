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
        for (std::size_t i = 0; i < bytes.size(); i += GroupBytes, to += GroupDigits) {
            const std::size_t n = std::min(bytes.size() - i, GroupBytes);
            std::uint64_t group = 0;
            for (std::size_t k = 0; k < GroupBytes; k++) group = group << 8 | (k < n ? static_cast<unsigned char>(bytes[i + k]) : 0u);
            for (std::size_t k = 0; k < digitsFor(n); k++) to[k] = alphabet_[group >> (GroupBytes * 8 - Bits * (k + 1)) & ((1u << Bits) - 1)];
        }
        return text;
    }

    std::optional<std::string> decode(std::string_view text) const {
        if (text.size() % GroupDigits != 0) return std::nullopt;
        std::string bytes;
        bytes.reserve(text.size() / GroupDigits * GroupBytes);
        for (; !text.empty(); text.remove_prefix(GroupDigits)) {
            std::string_view digits = text.substr(0, GroupDigits);
            // Only the last group may have padding, and only as much as a number of bytes needs.
            if (text.size() == GroupDigits)
                while (digits.ends_with('=')) digits.remove_suffix(1);
            const std::size_t n = digits.size() * Bits / 8;
            if (n == 0 || digitsFor(n) != digits.size()) return std::nullopt;
            std::uint64_t group = 0;
            for (char c : digits) {
                const int value = values_[static_cast<unsigned char>(c)];
                if (value < 0) return std::nullopt;
                group = group << Bits | static_cast<unsigned>(value);
            }
            group >>= digits.size() * Bits - n * 8;
            for (std::size_t k = n; k-- > 0;) bytes += static_cast<char>(group >> 8 * k);
        }
        return bytes;
    }

private:
    static constexpr std::size_t GroupDigits = GroupBytes * 8 / Bits;
    static constexpr std::size_t digitsFor(std::size_t bytes) { return (bytes * 8 + Bits - 1) / Bits; }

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
