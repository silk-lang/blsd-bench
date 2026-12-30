#include "commands.hpp"

#include "codec.hpp"
#include "options.hpp"
#include "wrapped.hpp"

namespace toolb {
int runBase64(Args args) { return runWrappedCode(args, encodeBase64, decodeBase64); }

}  // namespace toolb
