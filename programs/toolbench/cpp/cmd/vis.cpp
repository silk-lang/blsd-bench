#include "commands.hpp"

#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runVis(Args args) {
    Options options(args, "o");
    bool isOctal = false;
    while (options.next()) isOctal = true;
    constexpr std::string_view Bytes = "\a\b\f\v\r", Letters = "abfvr";
    for (char c : readInput(inputOperand(options.operands()))) {
        if (c == '\\') out.write("\\\\");
        else if (isPrintable(c) || c == '\t' || c == '\n') out.put(c);
        else if (const std::size_t i = Bytes.find(c); i != Bytes.npos && !isOctal) out.print('\\', Letters[i]);
        else out.print('\\', toBase(static_cast<unsigned char>(c), 8, 3));
    }
    return 0;
}

}  // namespace toolb
