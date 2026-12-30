#include "commands.hpp"

#include <string>

#include "options.hpp"
#include "stream.hpp"

namespace toolb {
/// Prints until nobody reads any more.
int runYes(Args args) {
    std::string line = args.empty() ? "y" : args[0];
    for (std::size_t i = 1; i < args.size(); i++) line += ' ' + args[i];
    line += '\n';
    std::string lines;
    do lines += line;
    while (lines.size() + line.size() <= 8192);
    for (;;) out.write(lines);
}

}  // namespace toolb
