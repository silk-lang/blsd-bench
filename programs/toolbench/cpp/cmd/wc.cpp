#include "commands.hpp"

#include "lines.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runWc(Args args) {
    Options options(args, "lwc");
    bool wantsLines = false, wantsWords = false, wantsBytes = false;
    while (const char option = options.next()) {
        if (option == 'l') wantsLines = true;
        if (option == 'w') wantsWords = true;
        if (option == 'c') wantsBytes = true;
    }
    Input in(inputOperand(options.operands()));
    if (!wantsLines && !wantsWords && !wantsBytes) wantsLines = wantsWords = wantsBytes = true;

    static Chunk buffer;
    std::uint64_t lines = 0, words = 0, bytes = 0;
    bool isInWord = false;
    for (std::string_view s; !(s = in.read(buffer)).empty();) {
        bytes += s.size();
        for (char c : s) {
            lines += c == '\n';
            const bool isWord = !isSpace(c);
            words += isWord && !isInWord;
            isInWord = isWord;
        }
    }

    std::string_view gap = "";
    const auto show = [&](bool isWanted, const auto& value) {
        if (!isWanted) return;
        out.print(gap, value);
        gap = " ";
    };
    show(wantsLines, lines);
    show(wantsWords, words);
    show(wantsBytes, bytes);
    show(!options.operands().empty(), in.name());
    out.put('\n');
    return 0;
}

}  // namespace toolb
