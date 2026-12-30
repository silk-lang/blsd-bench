#include "deflate.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace toolb {
namespace {

/// Lengths and distances come as a symbol for the smallest one and some bits to add.
struct Range {
    std::uint16_t base;
    std::uint8_t extraBits;
};
constexpr std::array<Range, 29> Lengths{{
    {3, 0},  {4, 0},  {5, 0},  {6, 0},  {7, 0},  {8, 0},  {9, 0},  {10, 0}, {11, 1},  {13, 1},  {15, 1},  {17, 1},  {19, 2},  {23, 2},  {27, 2},
    {31, 2}, {35, 3}, {43, 3}, {51, 3}, {59, 3}, {67, 4}, {83, 4}, {99, 4}, {115, 4}, {131, 5}, {163, 5}, {195, 5}, {227, 5}, {258, 0},
}};
constexpr std::array<Range, 30> Distances{{
    {1, 0},   {2, 0},   {3, 0},   {4, 0},   {5, 1},   {7, 1},    {9, 2},    {13, 2},   {17, 3},   {25, 3},   {33, 4},   {49, 4},    {65, 5},    {97, 5},    {129, 6},
    {193, 6}, {257, 7}, {385, 7}, {513, 8}, {769, 8}, {1025, 9}, {1537, 9}, {2049, 10}, {3073, 10}, {4097, 11}, {6145, 11}, {8193, 12}, {12289, 12}, {16385, 13}, {24577, 13},
}};
constexpr unsigned EndOfBlock = 256;

// ---------------------------------------------------------------- inflate

struct BadStream {};

/// Takes bits, the lowest of each byte first.
class BitReader {
public:
    explicit BitReader(std::string_view data) : data_(data) {}

    unsigned take(unsigned count) {
        while (available_ < count) {
            bits_ |= static_cast<std::uint32_t>(byte()) << available_;
            available_ += 8;
        }
        const unsigned value = bits_ & ((1u << count) - 1);
        bits_ >>= count;
        available_ -= count;
        return value;
    }
    /// Whole bytes after dropping the rest of the current one.
    std::string_view takeBytes(std::size_t count) {
        bits_ = available_ = 0;
        if (data_.size() - at_ < count) throw BadStream{};
        return data_.substr(std::exchange(at_, at_ + count), count);
    }
    std::size_t position() const { return at_; }

private:
    unsigned char byte() {
        if (at_ == data_.size()) throw BadStream{};
        return static_cast<unsigned char>(data_[at_++]);
    }

    std::string_view data_;
    std::size_t at_ = 0;
    std::uint32_t bits_ = 0;
    unsigned available_ = 0;
};

/// A canonical Huffman code, given by the length of the code of each symbol.
class HuffmanCode {
public:
    enum class Fill { Complete, MayHaveOneSymbol };

    HuffmanCode(std::span<const std::uint8_t> lengths, Fill fill) {
        for (std::uint8_t length : lengths) counts_[length]++;
        const std::size_t used = lengths.size() - counts_[0];
        counts_[0] = 0;
        int free = 1;
        std::array<std::uint16_t, MaxLength + 2> next{};
        for (std::size_t length = 1; length <= MaxLength; length++) {
            free = free * 2 - counts_[length];
            if (free < 0) throw BadStream{};
            next[length + 1] = static_cast<std::uint16_t>(next[length] + counts_[length]);
        }
        const bool hasOneShortCode = used == 1 && counts_[1] == 1;
        if (used > 0 && free > 0 && !(fill == Fill::MayHaveOneSymbol && hasOneShortCode)) throw BadStream{};
        for (std::size_t symbol = 0; symbol < lengths.size(); symbol++)
            if (lengths[symbol] > 0) symbols_[next[lengths[symbol]]++] = static_cast<std::uint16_t>(symbol);
    }

    unsigned read(BitReader& in) const {
        int code = 0, first = 0;
        std::size_t index = 0;
        for (std::size_t length = 1; length <= MaxLength; length++) {
            code |= static_cast<int>(in.take(1));
            const int count = counts_[length];
            if (code - first < count) return symbols_[index + static_cast<std::size_t>(code - first)];
            index += static_cast<std::size_t>(count);
            first = (first + count) * 2;
            code *= 2;
        }
        throw BadStream{};
    }

private:
    static constexpr std::size_t MaxLength = 15;
    std::array<std::uint16_t, MaxLength + 1> counts_{};
    std::array<std::uint16_t, 288> symbols_{};
};

class Inflater {
public:
    Inflater(std::string_view data, std::string& out) : in_(data), out_(out), start_(out.size()) {}

    std::size_t run() {
        for (bool isLast = false; !isLast;) {
            isLast = in_.take(1);
            switch (in_.take(2)) {
            case 0: stored(); break;
            case 1: fixed(); break;
            case 2: dynamic(); break;
            default: throw BadStream{};
            }
        }
        return in_.position();
    }

private:
    void stored() {
        const std::string_view header = in_.takeBytes(4);
        const auto number = [&](std::size_t i) { return static_cast<unsigned char>(header[i]) | static_cast<unsigned>(static_cast<unsigned char>(header[i + 1])) << 8; };
        if (number(0) != (~number(2) & 0xffff)) throw BadStream{};
        out_ += in_.takeBytes(number(0));
    }

    void fixed() {
        static const auto Codes = [] {
            std::array<std::uint8_t, 288> literals;
            std::fill(literals.begin(), literals.end(), std::uint8_t{8});
            std::fill(literals.begin() + 144, literals.begin() + 256, std::uint8_t{9});
            std::fill(literals.begin() + 256, literals.begin() + 280, std::uint8_t{7});
            std::array<std::uint8_t, 32> distances;
            distances.fill(5);
            return std::pair{HuffmanCode(literals, HuffmanCode::Fill::Complete), HuffmanCode(distances, HuffmanCode::Fill::Complete)};
        }();
        block(Codes.first, Codes.second);
    }

    void dynamic() {
        constexpr std::array<std::uint8_t, 19> Order{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const std::size_t literals = in_.take(5) + 257, distances = in_.take(5) + 1, used = in_.take(4) + 4;
        if (literals > 286 || distances > Distances.size()) throw BadStream{};
        std::array<std::uint8_t, Order.size()> lengthLengths{};
        for (std::size_t i = 0; i < used; i++) lengthLengths[Order[i]] = static_cast<std::uint8_t>(in_.take(3));
        const HuffmanCode lengthCode(lengthLengths, HuffmanCode::Fill::Complete);

        std::array<std::uint8_t, 320> lengths{};
        const std::size_t total = literals + distances;
        for (std::size_t i = 0; i < total;) {
            const unsigned symbol = lengthCode.read(in_);
            if (symbol < 16) {
                lengths[i++] = static_cast<std::uint8_t>(symbol);
                continue;
            }
            if (symbol == 16 && i == 0) throw BadStream{};
            const std::uint8_t length = symbol == 16 ? lengths[i - 1] : std::uint8_t{0};
            const std::size_t count = symbol == 16 ? in_.take(2) + 3 : symbol == 17 ? in_.take(3) + 3 : in_.take(7) + 11;
            if (i + count > total) throw BadStream{};
            for (const std::size_t end = i + count; i < end; i++) lengths[i] = length;
        }
        if (lengths[EndOfBlock] == 0) throw BadStream{};
        const std::span all(lengths);
        const auto fill = HuffmanCode::Fill::MayHaveOneSymbol;
        block(HuffmanCode(all.first(literals), fill), HuffmanCode(all.subspan(literals, distances), fill));
    }

    void block(const HuffmanCode& literals, const HuffmanCode& distances) {
        for (;;) {
            const unsigned symbol = literals.read(in_);
            if (symbol < EndOfBlock) {
                out_ += static_cast<char>(symbol);
                continue;
            }
            if (symbol == EndOfBlock) return;
            const std::size_t length = number(Lengths, symbol - EndOfBlock - 1), distance = number(Distances, distances.read(in_));
            if (distance > out_.size() - start_) throw BadStream{};
            // The source may reach into what is added.
            const std::size_t at = out_.size();
            out_.resize(at + length);
            for (std::size_t i = at; i < at + length; i++) out_[i] = out_[i - distance];
        }
    }

    template <std::size_t N>
    std::size_t number(const std::array<Range, N>& ranges, unsigned symbol) {
        if (symbol >= N) throw BadStream{};
        return ranges[symbol].base + in_.take(ranges[symbol].extraBits);
    }

    BitReader in_;
    std::string& out_;
    std::size_t start_;
};

// ---------------------------------------------------------------- deflate

class BitWriter {
public:
    explicit BitWriter(std::string& out) : out_(out) {}

    void put(unsigned value, unsigned count) {
        bits_ |= std::uint64_t{value} << used_;
        for (used_ += count; used_ >= 8; used_ -= 8) {
            out_ += static_cast<char>(bits_);
            bits_ >>= 8;
        }
    }
    /// Codes start with their highest bit.
    void putCode(unsigned code, unsigned length) {
        for (unsigned i = length; i-- > 0;) put(code >> i & 1, 1);
    }
    /// A symbol of the fixed code for literals and lengths.
    void putSymbol(unsigned symbol) {
        if (symbol < 144) putCode(0x30 + symbol, 8);
        else if (symbol < 256) putCode(0x190 + symbol - 144, 9);
        else if (symbol < 280) putCode(symbol - 256, 7);
        else putCode(0xc0 + symbol - 280, 8);
    }
    void finish() {
        if (used_ > 0) put(0, 8 - used_);
    }

private:
    std::string& out_;
    std::uint64_t bits_ = 0;
    unsigned used_ = 0;
};

/// Finds earlier places with the same bytes.
class MatchFinder {
public:
    struct Match {
        std::size_t length = 0, distance = 0;
    };

    explicit MatchFinder(std::string_view data) : data_(data), latest_(std::size_t{1} << HashBits, None), previous_(data.size()) {}

    /// The longest match for the data at `at`, and the nearest of those.
    Match find(std::size_t at) const {
        Match best;
        if (data_.size() - at < MinLength) return best;
        const std::size_t longest = std::min(data_.size() - at, MaxLength);
        const char *text = data_.data(), *here = text + at;
        int seen = 0;
        for (std::size_t place = latest_[hashAt(at)]; place != None && at - place <= Window && seen < MaxSeen; place = previous_[place]) {
            const char* there = text + place;
            if (std::memcmp(there, here, MinLength) != 0) continue;
            seen++;
            if (best.length > 0 && there[best.length] != here[best.length]) continue;
            std::size_t length = MinLength;
            while (length < longest && there[length] == here[length]) length++;
            if (length <= best.length) continue;
            best = {length, at - place};
            if (length == longest) break;
        }
        return best;
    }

    void add(std::size_t at) {
        if (at + MinLength <= data_.size()) previous_[at] = std::exchange(latest_[hashAt(at)], at);
    }

private:
    static constexpr std::size_t None = SIZE_MAX, MinLength = 3, MaxLength = 258, Window = 32768;
    static constexpr int HashBits = 16, MaxSeen = 128;

    std::size_t hashAt(std::size_t at) const {
        const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(data_[at + i])); };
        return (byte(0) << 16 | byte(1) << 8 | byte(2)) * 2654435761u >> (32 - HashBits);
    }

    std::string_view data_;
    std::vector<std::size_t> latest_;    // By hash.
    std::vector<std::size_t> previous_;  // By place, the one before with the same hash.
};

/// The symbol for a length or a distance.
template <std::size_t N>
unsigned symbolFor(const std::array<Range, N>& ranges, std::size_t v) {
    return static_cast<unsigned>(std::ranges::upper_bound(ranges, v, {}, &Range::base) - ranges.begin()) - 1;
}

}  // namespace

std::optional<std::size_t> inflate(std::string_view data, std::string& out) {
    try {
        return Inflater(data, out).run();
    } catch (const BadStream&) {
        return std::nullopt;
    }
}

void deflate(std::string_view data, std::string& out) {
    BitWriter writer(out);
    writer.put(1, 1);  // The last block,
    writer.put(1, 2);  // with the fixed codes.
    MatchFinder finder(data);
    for (std::size_t at = 0; at < data.size();) {
        const auto [length, distance] = finder.find(at);
        if (length == 0) {
            writer.putSymbol(static_cast<unsigned char>(data[at]));
            finder.add(at++);
            continue;
        }
        const unsigned l = symbolFor(Lengths, length), d = symbolFor(Distances, distance);
        writer.putSymbol(EndOfBlock + 1 + l);
        writer.put(static_cast<unsigned>(length - Lengths[l].base), Lengths[l].extraBits);
        writer.putCode(d, 5);
        writer.put(static_cast<unsigned>(distance - Distances[d].base), Distances[d].extraBits);
        for (const std::size_t end = at + length; at < end; at++) finder.add(at);
    }
    writer.putSymbol(EndOfBlock);
    writer.finish();
}

}  // namespace toolb
