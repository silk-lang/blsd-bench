// `base32` and `base64`, which differ only in their code.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "options.hpp"

namespace toolb {

int runWrappedCode(Args args, std::string (*encode)(std::string_view), std::optional<std::string> (*decode)(std::string_view));

}  // namespace toolb
