#include "commands.hpp"

#include <algorithm>
#include <string>

#include "codec.hpp"
#include "diag.hpp"
#include "lines.hpp"
#include "options.hpp"

namespace toolb {
int runHex(Args args) {
    Options options(args, "d");
    bool decodes = false;
    while (options.next()) decodes = true;
    const std::string name = inputOperand(options.operands());
    std::string data = readInput(name);
    if (decodes) {
        std::erase_if(data, isSpace);
        const auto bytes = decodeHex(data);
        if (!bytes) throw FileError(name, "invalid input");
        out.write(*bytes);
        return 0;
    }
    constexpr std::size_t PerLine = 32;
    for (std::string_view rest = data; !rest.empty(); rest.remove_prefix(std::min(rest.size(), PerLine))) out.print(encodeHex(rest.substr(0, PerLine)), '\n');
    return 0;
}

}  // namespace toolb
