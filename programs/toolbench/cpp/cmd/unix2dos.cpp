#include "commands.hpp"

#include <string>

#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runUnix2dos(Args args) {
    char last = '\0';
    for (char c : readInput(inputOperand(operandsOnly(args)))) {
        if (c == '\n' && last != '\r') out.put('\r');
        out.put(c);
        last = c;
    }
    return 0;
}

}  // namespace toolb
