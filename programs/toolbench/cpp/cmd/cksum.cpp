#include "commands.hpp"

#include "diag.hpp"
#include "digest.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runCksum(Args args) {
    const Args operands = operandsOnly(args);
    static Chunk buffer;
    int status = 0;
    for (const std::string& name : inputOperands(operands)) {
        const bool isWell = reported([&] {
            Input in(name);
            Cksum sum;
            for (std::string_view s; !(s = in.read(buffer)).empty();) sum.update(s);
            out.print(sum.value(), ' ', sum.length());
            if (!operands.empty()) out.print(' ', name);
            out.put('\n');
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
