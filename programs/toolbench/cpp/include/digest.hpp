// Checksums and hashes. All take their data in pieces of any size.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace toolb {

/// The checksum of POSIX: a CRC of the data and its length.
class Cksum {
public:
    void update(std::string_view s);
    std::uint32_t value() const;
    std::uint64_t length() const { return length_; }

private:
    std::uint32_t crc_ = 0;
    std::uint64_t length_ = 0;
};

/// The CRC of zlib. Goes on from `crc`, which starts at 0.
std::uint32_t crc32(std::uint32_t crc, std::string_view s);
/// The rotating sum of BSD. Starts at 0.
std::uint32_t bsdSum(std::uint32_t sum, std::string_view s);

// ---------------------------------------------------------------- hashes

using Byte = std::uint8_t;

/// Loads and stores numbers with a given order of bytes.
template <typename Word, std::endian Order>
Word loadWord(const Byte* p) {
    Word v = 0;
    for (std::size_t i = 0; i < sizeof v; i++) v |= static_cast<Word>(p[i]) << 8 * (Order == std::endian::little ? i : sizeof v - 1 - i);
    return v;
}
template <std::endian Order, typename Word>
void storeWord(Byte* p, Word v) {
    for (std::size_t i = 0; i < sizeof v; i++) p[i] = static_cast<Byte>(v >> 8 * (Order == std::endian::little ? i : sizeof v - 1 - i));
}

struct Md5Core {
    static constexpr std::string_view Name = "MD5";
    static constexpr auto Order = std::endian::little;
    static constexpr std::size_t BlockSize = 64;
    using State = std::array<std::uint32_t, 4>;
    static constexpr State Start{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    static void compress(State& h, const Byte* block);
};
struct Sha1Core {
    static constexpr std::string_view Name = "SHA1";
    static constexpr auto Order = std::endian::big;
    static constexpr std::size_t BlockSize = 64;
    using State = std::array<std::uint32_t, 5>;
    static constexpr State Start{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    static void compress(State& h, const Byte* block);
};
struct Sha512Core {
    static constexpr std::string_view Name = "SHA512";
    static constexpr auto Order = std::endian::big;
    static constexpr std::size_t BlockSize = 128;
    using State = std::array<std::uint64_t, 8>;
    static constexpr State Start{0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
                                 0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    static void compress(State& h, const Byte* block);
};
struct Sha256Core {
    static constexpr std::string_view Name = "SHA256";
    static constexpr auto Order = std::endian::big;
    static constexpr std::size_t BlockSize = 64;
    using State = std::array<std::uint32_t, 8>;
    static constexpr State Start = [] {  // The upper halves of those of SHA-512.
        State h{};
        for (std::size_t i = 0; i < h.size(); i++) h[i] = static_cast<std::uint32_t>(Sha512Core::Start[i] >> 32);
        return h;
    }();
    static void compress(State& h, const Byte* block);
};

/// Cuts data into blocks for one of the above and adds the length at the end.
template <typename Core>
class Hash {
public:
    static constexpr std::string_view Name = Core::Name;
    static constexpr std::size_t Size = sizeof(typename Core::State);

    void update(std::string_view s) {
        length_ += s.size();
        if (used_ > 0) {
            const std::size_t n = std::min(s.size(), buffer_.size() - used_);
            s.copy(reinterpret_cast<char*>(buffer_.data()) + used_, n);
            used_ += n;
            s.remove_prefix(n);
            if (used_ < buffer_.size()) return;
            Core::compress(state_, buffer_.data());
            used_ = 0;
        }
        for (; s.size() >= buffer_.size(); s.remove_prefix(buffer_.size())) Core::compress(state_, reinterpret_cast<const Byte*>(s.data()));
        std::ranges::copy(s, buffer_.begin());
        used_ = s.size();
    }

    /// Ends the data and returns the hash.
    std::array<Byte, Size> finish() {
        constexpr std::size_t LengthAt = Core::BlockSize - Core::BlockSize / 8;
        buffer_[used_++] = 0x80;
        if (used_ > LengthAt) {
            std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(used_), buffer_.end(), Byte{0});
            Core::compress(state_, buffer_.data());
            used_ = 0;
        }
        std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(used_), buffer_.end(), Byte{0});
        storeWord<Core::Order>(buffer_.data() + buffer_.size() - 8, length_ * 8);
        Core::compress(state_, buffer_.data());
        std::array<Byte, Size> hash;
        for (std::size_t i = 0; i < state_.size(); i++) storeWord<Core::Order>(hash.data() + i * sizeof state_[0], state_[i]);
        return hash;
    }

private:
    typename Core::State state_ = Core::Start;
    std::uint64_t length_ = 0;
    std::array<Byte, Core::BlockSize> buffer_;
    std::size_t used_ = 0;
};

using Md5 = Hash<Md5Core>;
using Sha1 = Hash<Sha1Core>;
using Sha256 = Hash<Sha256Core>;
using Sha512 = Hash<Sha512Core>;

/// BLAKE2b with 64 bytes and without a key. The last block is special, so a full one waits until more data comes.
class Blake2b {
public:
    static constexpr std::string_view Name = "BLAKE2b";
    static constexpr std::size_t Size = 64;

    Blake2b() { state_[0] ^= 0x01010000 ^ Size; }
    void update(std::string_view s);
    std::array<Byte, Size> finish();

private:
    void compress(bool isLast);

    Sha512Core::State state_ = Sha512Core::Start;
    std::uint64_t length_ = 0;
    std::array<Byte, 128> buffer_;
    std::size_t used_ = 0;
};

}  // namespace toolb
