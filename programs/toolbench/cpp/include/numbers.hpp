// Numbers in arguments.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace toolb {

/// 1 to 18 digits.
std::optional<std::int64_t> parseCount(std::string_view s);
/// The same with an optional `-`.
std::optional<std::int64_t> parseInteger(std::string_view s);
/// A count with an optional K, M or G, below 2^63.
std::optional<std::int64_t> parseSize(std::string_view s);

/// These end the command if the text is no such number.
std::int64_t countArgument(std::string_view s);
std::int64_t positiveArgument(std::string_view s);
/// The only byte of an argument.
char byteArgument(std::string_view s);

/// Digits in a base from 2 to 16, with zeros in front up to `width`.
std::string toBase(std::uint64_t v, int base, std::size_t width = 0);

}  // namespace toolb
