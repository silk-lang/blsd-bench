#include "commands.hpp"

#include "lines.hpp"
#include "options.hpp"

namespace toolb {
/// Searches plain text, so `-F` changes nothing.
int runGrep(Args args) {
    Options options(args, "Fvcn");
    bool isInverted = false, onlyCounts = false, showsNumbers = false;
    while (const char option = options.next()) {
        if (option == 'v') isInverted = true;
        if (option == 'c') onlyCounts = true;
        if (option == 'n') showsNumbers = true;
    }
    const Args operands = options.operands();
    expectOperands(operands, 1, 2);
    const std::string_view pattern = operands[0];
    LineReader in(inputOperand(operands.subspan(1)));

    std::uint64_t number = 0, selected = 0;
    while (const auto line = in.next()) {
        number++;
        const std::string_view text = withoutLf(*line);
        if ((text.find(pattern) != text.npos) == isInverted) continue;
        selected++;
        if (onlyCounts) continue;
        if (showsNumbers) out.print(number, ':');
        out.print(text, '\n');
    }
    if (onlyCounts) out.print(selected, '\n');
    return selected > 0 ? 0 : 1;
}

}  // namespace toolb
