#include "commands.hpp"

#include "diag.hpp"
#include "digest.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runCrc32(Args args) {
    static Chunk buffer;
    int status = 0;
    for (const std::string& name : inputOperands(operandsOnly(args))) {
        const bool isWell = reported([&] {
            Input in(name);
            std::uint32_t crc = 0;
            for (std::string_view s; !(s = in.read(buffer)).empty();) crc = crc32(crc, s);
            out.print(toBase(crc, 16, 8), "  ", name, '\n');
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
