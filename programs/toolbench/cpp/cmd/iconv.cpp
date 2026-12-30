#include "commands.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "digest.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

enum class Encoding { Utf8, Ascii, Latin1, Utf16Little, Utf16Big, Utf32Little, Utf32Big };

Encoding encodingFor(const std::string& name) {
    static constexpr std::array<std::pair<std::string_view, Encoding>, 11> Names{{
        {"UTF-8", Encoding::Utf8},
        {"UTF8", Encoding::Utf8},
        {"ASCII", Encoding::Ascii},
        {"US-ASCII", Encoding::Ascii},
        {"LATIN1", Encoding::Latin1},
        {"ISO-8859-1", Encoding::Latin1},
        {"ISO8859-1", Encoding::Latin1},
        {"UTF-16LE", Encoding::Utf16Little},
        {"UTF-16BE", Encoding::Utf16Big},
        {"UTF-32LE", Encoding::Utf32Little},
        {"UTF-32BE", Encoding::Utf32Big},
    }};
    std::string upper = name;
    std::ranges::transform(upper, upper.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    for (const auto& [known, encoding] : Names)
        if (upper == known) return encoding;
    usage("invalid argument: ", name);
}

struct Unconvertible {
    std::string_view reason;
};
constexpr Unconvertible Invalid{"invalid input"};

constexpr bool isSurrogate(char32_t c) { return c >= 0xd800 && c <= 0xdfff; }

/// Takes characters from the start of a text.
class Decoder {
public:
    Decoder(std::string_view text, Encoding encoding) : text_(text), encoding_(encoding) {}
    bool isAtEnd() const { return text_.empty(); }

    char32_t next() {
        switch (encoding_) {
        case Encoding::Utf8: return utf8();
        case Encoding::Ascii: {
            const char32_t c = unit<Byte, std::endian::big>();
            if (c > 0x7f) throw Invalid;
            return c;
        }
        case Encoding::Latin1: return unit<Byte, std::endian::big>();
        case Encoding::Utf16Little: return utf16<std::endian::little>();
        case Encoding::Utf16Big: return utf16<std::endian::big>();
        case Encoding::Utf32Little: return checked(unit<std::uint32_t, std::endian::little>());
        case Encoding::Utf32Big: break;
        }
        return checked(unit<std::uint32_t, std::endian::big>());
    }

private:
    template <typename Unit, std::endian Order>
    Unit unit() {
        if (text_.size() < sizeof(Unit)) throw Invalid;
        const Unit v = loadWord<Unit, Order>(reinterpret_cast<const Byte*>(text_.data()));
        text_.remove_prefix(sizeof(Unit));
        return v;
    }

    static char32_t checked(char32_t c) {
        if (c > 0x10ffff || isSurrogate(c)) throw Invalid;
        return c;
    }

    char32_t utf8() {
        const auto first = unit<Byte, std::endian::big>();
        if (first < 0x80) return first;
        const int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
        if (first < 0xc2 || first > 0xf4) throw Invalid;
        char32_t c = first & (0x3f >> more);
        for (int i = 0; i < more; i++) {
            const auto next = unit<Byte, std::endian::big>();
            if ((next & 0xc0) != 0x80) throw Invalid;
            c = c << 6 | (next & 0x3f);
        }
        constexpr std::array<char32_t, 4> Smallest{0, 0x80, 0x800, 0x10000};
        if (c < Smallest[static_cast<std::size_t>(more)]) throw Invalid;
        return checked(c);
    }

    template <std::endian Order>
    char32_t utf16() {
        const char32_t first = unit<std::uint16_t, Order>();
        if (!isSurrogate(first)) return first;
        if (first >= 0xdc00) throw Invalid;
        const char32_t second = unit<std::uint16_t, Order>();
        if (second < 0xdc00 || !isSurrogate(second)) throw Invalid;
        return 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00);
    }

    std::string_view text_;
    Encoding encoding_;
};

class Encoder {
public:
    explicit Encoder(Encoding encoding) : encoding_(encoding) {}

    void put(char32_t c) {
        switch (encoding_) {
        case Encoding::Utf8: return utf8(c);
        case Encoding::Ascii: return byte(c, 0x7f);
        case Encoding::Latin1: return byte(c, 0xff);
        case Encoding::Utf16Little: return utf16<std::endian::little>(c);
        case Encoding::Utf16Big: return utf16<std::endian::big>(c);
        case Encoding::Utf32Little: return unit<std::endian::little>(static_cast<std::uint32_t>(c));
        case Encoding::Utf32Big: return unit<std::endian::big>(static_cast<std::uint32_t>(c));
        }
    }
    const std::string& text() const { return text_; }

private:
    void byte(char32_t c, char32_t most) {
        if (c > most) throw Unconvertible{"cannot convert"};
        text_ += static_cast<char>(c);
    }

    template <std::endian Order, typename Unit>
    void unit(Unit v) {
        std::array<Byte, sizeof v> bytes;
        storeWord<Order>(bytes.data(), v);
        text_.append(bytes.begin(), bytes.end());
    }

    void utf8(char32_t c) {
        if (c < 0x80) return byte(c, 0x7f);
        const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        text_ += static_cast<char>((0xff00 >> (more + 1) & 0xff) | c >> 6 * more);
        for (int i = more - 1; i >= 0; i--) text_ += static_cast<char>(0x80 | (c >> 6 * i & 0x3f));
    }

    template <std::endian Order>
    void utf16(char32_t c) {
        if (c < 0x10000) return unit<Order>(static_cast<std::uint16_t>(c));
        unit<Order>(static_cast<std::uint16_t>(0xd800 + ((c - 0x10000) >> 10)));
        unit<Order>(static_cast<std::uint16_t>(0xdc00 + ((c - 0x10000) & 0x3ff)));
    }

    Encoding encoding_;
    std::string text_;
};

}  // namespace

int runIconv(Args args) {
    Options options(args, "f:t:");
    std::optional<std::string> fromName, toName;
    while (const char option = options.next()) {
        if (option == 'f') fromName = options.value();
        if (option == 't') toName = options.value();
    }
    if (!fromName || !toName) usage("missing option");
    const Encoding from = encodingFor(*fromName), to = encodingFor(*toName);
    const std::string name = inputOperand(options.operands());
    const std::string data = readInput(name);
    try {
        // Wrong input is worse than what cannot be converted, wherever they are.
        std::vector<char32_t> characters;
        for (Decoder decoder(data, from); !decoder.isAtEnd();) characters.push_back(decoder.next());
        Encoder encoder(to);
        for (char32_t c : characters) encoder.put(c);
        out.write(encoder.text());
    } catch (const Unconvertible& e) {
        throw FileError(name, e.reason);
    }
    return 0;
}

}  // namespace toolb
