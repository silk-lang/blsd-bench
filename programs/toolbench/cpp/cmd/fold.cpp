#include "commands.hpp"

#include <optional>
#include <string>

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runFold(Args args) {
    Options options(args, "sw:");
    bool breaksAtSpaces = false;
    std::optional<std::string> widthText;
    while (const char option = options.next()) {
        if (option == 's') breaksAtSpaces = true;
        if (option == 'w') widthText = options.value();
    }
    const auto width = static_cast<std::size_t>(widthText ? positiveArgument(*widthText) : 80);
    LineReader in(inputOperand(options.operands()));

    while (const auto line = in.next()) {
        std::string_view rest = *line;
        while (withoutLf(rest).size() > width) {
            std::size_t length = width;
            if (breaksAtSpaces)
                if (const std::size_t space = rest.substr(0, width).rfind(' '); space != rest.npos) length = space + 1;
            out.print(rest.substr(0, length), '\n');
            rest.remove_prefix(length);
        }
        out.write(rest);
    }
    return 0;
}

}  // namespace toolb
