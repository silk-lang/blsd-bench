// Bytes as text (RFC 4648). The decoders want text without line breaks, and return nothing if it is wrong.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace toolb {

std::string encodeBase64(std::string_view bytes);
std::optional<std::string> decodeBase64(std::string_view text);
std::string encodeBase32(std::string_view bytes);
std::optional<std::string> decodeBase32(std::string_view text);
/// In lower case. Both cases can be decoded.
std::string encodeHex(std::string_view bytes);
std::optional<std::string> decodeHex(std::string_view text);
/// The value of a hexadecimal digit, or -1.
int hexValue(char c);

}  // namespace toolb
