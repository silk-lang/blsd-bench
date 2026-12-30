#include "commands.hpp"

#include "codec.hpp"
#include "options.hpp"
#include "wrapped.hpp"

namespace toolb {
int runBase32(Args args) { return runWrappedCode(args, encodeBase32, decodeBase32); }

}  // namespace toolb
