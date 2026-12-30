#include "commands.hpp"

#include <string>

#include "lines.hpp"
#include "options.hpp"

namespace toolb {
int runUniq(Args args) {
    Options options(args, "cdu");
    bool showsCount = false, onlyRepeated = false, onlyUnique = false;
    while (const char option = options.next()) {
        if (option == 'c') showsCount = true;
        if (option == 'd') onlyRepeated = true;
        if (option == 'u') onlyUnique = true;
    }
    LineReader in(inputOperand(options.operands()));

    std::string current;
    std::uint64_t count = 0;
    const auto finish = [&] {
        if (count == 0 || (onlyRepeated && count == 1) || (onlyUnique && count > 1)) return;
        if (showsCount) {
            out.padded(count, 7);
            out.put(' ');
        }
        out.print(current, '\n');
    };
    while (const auto line = in.next()) {
        const std::string_view text = withoutLf(*line);
        if (count == 0 || text != current) {
            finish();
            current = text;
            count = 0;
        }
        count++;
    }
    finish();
    return 0;
}

}  // namespace toolb
