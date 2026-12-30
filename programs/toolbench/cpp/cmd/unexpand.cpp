#include "commands.hpp"

#include <optional>
#include <string>

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
int runUnexpand(Args args) {
    Options options(args, "at:");
    bool isEverywhere = false;
    std::optional<std::string> widthText;
    while (const char option = options.next()) {
        if (option == 'a') isEverywhere = true;
        if (option == 't') widthText = options.value();
    }
    const auto width = static_cast<std::uint64_t>(widthText ? positiveArgument(*widthText) : 8);
    LineReader in(inputOperand(options.operands()));

    while (const auto next = in.next()) {
        const std::string_view line = *next;
        std::uint64_t column = 0;
        std::size_t written = 0;
        for (std::size_t i = 0; i < line.size();) {
            if (!isBlank(line[i]) || (!isEverywhere && i > 0)) {
                column++;
                i++;
                continue;
            }
            const std::size_t begin = i;
            const std::uint64_t from = column;
            for (; i < line.size() && isBlank(line[i]); i++) column += line[i] == '\t' ? width - column % width : 1;
            const std::uint64_t tabs = column / width - from / width;
            if (tabs == 0 || line.substr(begin, i - begin) == " ") continue;
            out.write(line.substr(written, begin - written));
            out.repeat('\t', tabs);
            out.repeat(' ', column % width);
            written = i;
        }
        out.write(line.substr(written));
    }
    return 0;
}

}  // namespace toolb
