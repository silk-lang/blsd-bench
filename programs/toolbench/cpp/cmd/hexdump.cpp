#include "commands.hpp"

#include <string>

#include "dump.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

void printCanonical(std::string_view row) {
    out.put(' ');
    for (std::size_t i = 0; i < 16; i++) {
        if (i % 8 == 0) out.put(' ');
        if (i < row.size()) out.print(toBase(static_cast<unsigned char>(row[i]), 16, 2), ' ');
        else out.write("   ");
    }
    out.write(" |");
    for (char c : row) out.put(isPrintable(c) ? c : '.');
    out.put('|');
}

}  // namespace

int runHexdump(Args args) {
    Options options(args, "C");
    bool isCanonical = false;
    while (options.next()) isCanonical = true;
    const std::string data = readInput(inputOperand(options.operands()));

    const std::size_t addressWidth = isCanonical ? 8 : 7;
    dumpRows(data, [&](std::size_t at, std::string_view row) {
        out.write(toBase(at, 16, addressWidth));
        if (isCanonical) return printCanonical(row);
        for (std::size_t i = 0; i < row.size(); i += 2) out.print(' ', toBase(pairAt(row, i), 16, 4));
    });
    out.print(toBase(data.size(), 16, addressWidth), '\n');
    return 0;
}

}  // namespace toolb
