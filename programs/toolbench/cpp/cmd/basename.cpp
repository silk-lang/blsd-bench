#include "commands.hpp"

#include <string>

#include "files.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runBasename(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 1, 2);
    std::string name = lastPart(operands[0]);
    if (operands.size() == 2) {
        const std::string& suffix = operands[1];
        if (name != "/" && name.size() > suffix.size() && name.ends_with(suffix)) name.resize(name.size() - suffix.size());
    }
    out.print(name, '\n');
    return 0;
}

}  // namespace toolb
