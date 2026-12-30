#include "commands.hpp"

#include "diag.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runCat(Args args) {
    static Chunk buffer;
    int status = 0;
    for (const std::string& name : inputOperands(operandsOnly(args))) {
        const bool isWell = reported([&] {
            Input in(name);
            for (std::string_view s; !(s = in.read(buffer)).empty();) out.write(s);
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
