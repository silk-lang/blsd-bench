#include "commands.hpp"

#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runEcho(Args args) {
    const bool endsLine = args.empty() || args[0] != "-n";
    while (!args.empty() && args[0] == "-n") args = args.subspan(1);
    for (std::size_t i = 0; i < args.size(); i++) out.print(i > 0 ? " " : "", args[i]);
    if (endsLine) out.put('\n');
    return 0;
}

}  // namespace toolb
