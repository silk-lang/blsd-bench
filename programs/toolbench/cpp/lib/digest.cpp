#include "digest.hpp"

namespace toolb {
namespace {

/// What each byte does to a CRC.
template <typename Step>
constexpr std::array<std::uint32_t, 256> crcTable(Step step) {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; i++) table[i] = step(i);
    return table;
}
constexpr auto CksumTable = crcTable([](std::uint32_t c) {
    c <<= 24;
    for (int k = 0; k < 8; k++) c = c & 0x80000000 ? c << 1 ^ 0x04c11db7 : c << 1;
    return c;
});
constexpr auto Crc32Table = crcTable([](std::uint32_t c) {
    for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320 : c >> 1;
    return c;
});

constexpr std::uint32_t cksumStep(std::uint32_t crc, Byte b) { return crc << 8 ^ CksumTable[crc >> 24 ^ b]; }

}  // namespace

void Cksum::update(std::string_view s) {
    std::uint32_t crc = crc_;
    for (char c : s) crc = cksumStep(crc, static_cast<Byte>(c));
    crc_ = crc;
    length_ += s.size();
}

std::uint32_t Cksum::value() const {
    std::uint32_t crc = crc_;
    for (std::uint64_t n = length_; n > 0; n >>= 8) crc = cksumStep(crc, static_cast<Byte>(n));
    return ~crc;
}

std::uint32_t crc32(std::uint32_t crc, std::string_view s) {
    crc = ~crc;
    for (char c : s) crc = Crc32Table[(crc ^ static_cast<Byte>(c)) & 0xff] ^ crc >> 8;
    return ~crc;
}

std::uint32_t bsdSum(std::uint32_t sum, std::string_view s) {
    for (char c : s) sum = ((sum >> 1) + ((sum & 1) << 15) + static_cast<Byte>(c)) & 0xffff;
    return sum;
}

// ---------------------------------------------------------------- MD5 and SHA-1

namespace {

constexpr std::array<std::uint32_t, 64> Md5Constants{
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
constexpr std::array<std::array<int, 4>, 4> Md5Rotations{{{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}}};

}  // namespace

void Md5Core::compress(State& h, const Byte* block) {
    std::array<std::uint32_t, 16> m;
    for (std::size_t i = 0; i < 16; i++) m[i] = loadWord<std::uint32_t, Order>(block + 4 * i);
    auto [a, b, c, d] = h;
    for (std::size_t i = 0; i < 64; i++) {
        std::uint32_t f;
        std::size_t g;
        switch (i / 16) {
        case 0: f = (b & c) | (~b & d), g = i; break;
        case 1: f = (d & b) | (~d & c), g = 5 * i + 1; break;
        case 2: f = b ^ c ^ d, g = 3 * i + 5; break;
        default: f = c ^ (b | ~d), g = 7 * i; break;
        }
        const std::uint32_t next = b + std::rotl(a + f + Md5Constants[i] + m[g % 16], Md5Rotations[i / 16][i % 4]);
        a = d, d = c, c = b, b = next;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d;
}

void Sha1Core::compress(State& h, const Byte* block) {
    std::array<std::uint32_t, 80> w;
    for (std::size_t i = 0; i < 16; i++) w[i] = loadWord<std::uint32_t, Order>(block + 4 * i);
    for (std::size_t i = 16; i < 80; i++) w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    auto [a, b, c, d, e] = h;
    for (std::size_t i = 0; i < 80; i++) {
        std::uint32_t f, k;
        switch (i / 20) {
        case 0: f = (b & c) | (~b & d), k = 0x5a827999; break;
        case 1: f = b ^ c ^ d, k = 0x6ed9eba1; break;
        case 2: f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc; break;
        default: f = b ^ c ^ d, k = 0xca62c1d6; break;
        }
        const std::uint32_t next = std::rotl(a, 5) + f + e + k + w[i];
        e = d, d = c, c = std::rotl(b, 30), b = a, a = next;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
}

// ---------------------------------------------------------------- SHA-2

namespace {

constexpr std::array<std::uint64_t, 80> Sha512Constants{
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
    0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
    0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
    0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
    0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
    0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
    0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
    0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
    0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
};
constexpr std::array<std::uint32_t, 64> Sha256Constants = [] {
    std::array<std::uint32_t, 64> k{};
    for (std::size_t i = 0; i < k.size(); i++) k[i] = static_cast<std::uint32_t>(Sha512Constants[i] >> 32);
    return k;
}();

/// Mixes three rotations of a word. In the message schedule, the last one is a shift.
template <int A, int B, int C, bool IsShift = false, typename Word>
constexpr Word mix(Word x) {
    return std::rotr(x, A) ^ std::rotr(x, B) ^ (IsShift ? x >> C : std::rotr(x, C));
}

struct Sha256Mixes {
    static constexpr auto small0 = mix<7, 18, 3, true, std::uint32_t>, small1 = mix<17, 19, 10, true, std::uint32_t>;
    static constexpr auto big0 = mix<2, 13, 22, false, std::uint32_t>, big1 = mix<6, 11, 25, false, std::uint32_t>;
};
struct Sha512Mixes {
    static constexpr auto small0 = mix<1, 8, 7, true, std::uint64_t>, small1 = mix<19, 61, 6, true, std::uint64_t>;
    static constexpr auto big0 = mix<28, 34, 39, false, std::uint64_t>, big1 = mix<14, 18, 41, false, std::uint64_t>;
};

template <typename Mixes, typename Word, std::size_t Rounds>
void compressSha2(std::array<Word, 8>& h, const Byte* block, const std::array<Word, Rounds>& constants) {
    std::array<Word, Rounds> w;
    for (std::size_t i = 0; i < 16; i++) w[i] = loadWord<Word, std::endian::big>(block + sizeof(Word) * i);
    for (std::size_t i = 16; i < Rounds; i++) w[i] = w[i - 16] + Mixes::small0(w[i - 15]) + w[i - 7] + Mixes::small1(w[i - 2]);
    auto [a, b, c, d, e, f, g, last] = h;
    for (std::size_t i = 0; i < Rounds; i++) {
        const Word t = last + Mixes::big1(e) + ((e & f) ^ (~e & g)) + constants[i] + w[i];
        const Word next = t + Mixes::big0(a) + ((a & b) ^ (a & c) ^ (b & c));
        last = g, g = f, f = e, e = d + t, d = c, c = b, b = a, a = next;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += last;
}

}  // namespace

void Sha256Core::compress(State& h, const Byte* block) { compressSha2<Sha256Mixes>(h, block, Sha256Constants); }
void Sha512Core::compress(State& h, const Byte* block) { compressSha2<Sha512Mixes>(h, block, Sha512Constants); }

// ---------------------------------------------------------------- BLAKE2b

namespace {

/// Which words each round takes. The rounds after the tenth start again.
constexpr std::array<std::array<Byte, 16>, 10> Orders{{
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
    {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
    {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
    {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
    {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
}};
/// The columns of the state, then its diagonals.
constexpr std::array<std::array<Byte, 4>, 8> Quarters{{
    {0, 4, 8, 12}, {1, 5, 9, 13}, {2, 6, 10, 14}, {3, 7, 11, 15}, {0, 5, 10, 15}, {1, 6, 11, 12}, {2, 7, 8, 13}, {3, 4, 9, 14},
}};

}  // namespace

void Blake2b::compress(bool isLast) {
    std::array<std::uint64_t, 16> v, m;
    for (std::size_t i = 0; i < 16; i++) m[i] = loadWord<std::uint64_t, std::endian::little>(buffer_.data() + 8 * i);
    std::ranges::copy(state_, v.begin());
    std::ranges::copy(Sha512Core::Start, v.begin() + 8);
    v[12] ^= length_;
    if (isLast) v[14] = ~v[14];
    for (std::size_t round = 0; round < 12; round++) {
        const auto& order = Orders[round % Orders.size()];
        for (std::size_t q = 0; q < Quarters.size(); q++) {
            const auto [i, j, k, l] = Quarters[q];
            std::uint64_t &a = v[i], &b = v[j], &c = v[k], &d = v[l];
            a += b + m[order[2 * q]];
            d = std::rotr(d ^ a, 32);
            c += d;
            b = std::rotr(b ^ c, 24);
            a += b + m[order[2 * q + 1]];
            d = std::rotr(d ^ a, 16);
            c += d;
            b = std::rotr(b ^ c, 63);
        }
    }
    for (std::size_t i = 0; i < 8; i++) state_[i] ^= v[i] ^ v[i + 8];
}

void Blake2b::update(std::string_view s) {
    while (!s.empty()) {
        if (used_ == buffer_.size()) {
            length_ += used_;
            compress(false);
            used_ = 0;
        }
        const std::size_t n = std::min(s.size(), buffer_.size() - used_);
        s.copy(reinterpret_cast<char*>(buffer_.data()) + used_, n);
        used_ += n;
        s.remove_prefix(n);
    }
}

std::array<Byte, Blake2b::Size> Blake2b::finish() {
    length_ += used_;
    std::fill(buffer_.begin() + static_cast<std::ptrdiff_t>(used_), buffer_.end(), Byte{0});
    compress(true);
    std::array<Byte, Size> hash;
    for (std::size_t i = 0; i < state_.size(); i++) storeWord<std::endian::little>(hash.data() + 8 * i, state_[i]);
    return hash;
}

}  // namespace toolb
