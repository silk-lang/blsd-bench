// Raw deflate streams (RFC 1951).
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace toolb {

/// Unpacks a stream at the start of `data` and adds the result to `out`. Returns how many bytes the stream has, or
/// nothing if it is damaged.
std::optional<std::size_t> inflate(std::string_view data, std::string& out);
/// Adds the data as one block with the fixed codes.
void deflate(std::string_view data, std::string& out);

}  // namespace toolb
