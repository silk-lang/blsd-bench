// What `od` and `hexdump` have in common.
#pragma once

#include <string_view>
#include <utility>

#include "stream.hpp"

namespace toolb {

/// Goes over rows of 16 bytes. Those that are the same as the one before are shown as one `*`.
template <typename Print>
void dumpRows(std::string_view data, Print&& print) {
    constexpr std::size_t PerRow = 16;
    bool isRepeated = false;
    for (std::size_t at = 0; at < data.size(); at += PerRow) {
        const std::string_view row = data.substr(at, PerRow);
        if (at > 0 && row == data.substr(at - PerRow, PerRow)) {
            if (!std::exchange(isRepeated, true)) out.write("*\n");
            continue;
        }
        isRepeated = false;
        print(at, row);
        out.put('\n');
    }
}

/// Two bytes as a number, the low one first. The second may be missing.
inline unsigned pairAt(std::string_view row, std::size_t i) {
    const auto byte = [&](std::size_t k) { return k < row.size() ? static_cast<unsigned char>(row[k]) : 0u; };
    return byte(i) | byte(i + 1) << 8;
}

}  // namespace toolb
