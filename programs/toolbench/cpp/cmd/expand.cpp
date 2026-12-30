#include "commands.hpp"

#include <optional>
#include <string>

#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runExpand(Args args) {
    Options options(args, "t:");
    std::optional<std::string> widthText;
    while (options.next()) widthText = options.value();
    const auto width = static_cast<std::uint64_t>(widthText ? positiveArgument(*widthText) : 8);
    Input in(inputOperand(options.operands()));

    static Chunk buffer;
    std::uint64_t column = 0;
    for (std::string_view s; !(s = in.read(buffer)).empty();) {
        std::size_t written = 0;
        for (std::size_t i = 0; i < s.size(); i++) {
            if (s[i] == '\t') {
                out.write(s.substr(written, i - written));
                written = i + 1;
                const std::uint64_t spaces = width - column % width;
                out.repeat(' ', spaces);
                column += spaces;
            } else {
                column = s[i] == '\n' ? 0 : column + 1;
            }
        }
        out.write(s.substr(written));
    }
    return 0;
}

}  // namespace toolb
