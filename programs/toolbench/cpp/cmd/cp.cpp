#include "commands.hpp"

#include <string>
#include <vector>

#include "files.hpp"
#include "options.hpp"

namespace toolb {
int runCp(Args args) {
    Options options(args, "rp");
    bool isRecursive = false, keepsAttributes = false;
    while (const char option = options.next()) {
        if (option == 'r') isRecursive = true;
        if (option == 'p') keepsAttributes = true;
    }
    const Args operands = options.operands();
    const std::vector<std::string> destinations = destinationsFor(operands);
    bool isWell = true;
    for (std::size_t i = 0; i < destinations.size(); i++) isWell &= copyPath(operands[i], destinations[i], isRecursive, keepsAttributes);
    return isWell ? 0 : 2;
}

}  // namespace toolb
