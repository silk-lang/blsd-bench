#include "commands.hpp"

#include <optional>
#include <string>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runNl(Args args) {
    Options options(args, "b:w:s:");
    std::string style = "t", separator = "\t";
    std::optional<std::string> widthText;
    while (const char option = options.next()) {
        if (option == 'b') style = options.value();
        if (option == 'w') widthText = options.value();
        if (option == 's') separator = options.value();
    }
    if (style != "t" && style != "a") usage("invalid argument: ", style);
    const auto width = static_cast<std::uint64_t>(widthText ? positiveArgument(*widthText) : 6);
    LineReader in(inputOperand(options.operands()));

    std::uint64_t number = 0;
    while (const auto line = in.next()) {
        if (style == "a" || !withoutLf(*line).empty()) {
            out.padded(++number, width);
            out.write(separator);
        } else {
            out.repeat(' ', width + separator.size());
        }
        out.write(*line);
    }
    return 0;
}

}  // namespace toolb
