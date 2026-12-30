#include "commands.hpp"

#include "diag.hpp"
#include "digest.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// The sum of all bytes, folded into 16 bits.
class SystemVSum {
public:
    void update(std::string_view s) {
        for (char c : s) sum_ += static_cast<unsigned char>(c);
    }
    std::uint32_t value() const { return fold(fold(sum_)); }

private:
    static std::uint32_t fold(std::uint32_t v) { return (v & 0xffff) + (v >> 16); }
    std::uint32_t sum_ = 0;
};

}  // namespace

int runSum(Args args) {
    Options options(args, "rs");
    bool isBsd = false, isSystemV = false;
    while (const char option = options.next()) {
        if (option == 'r') isBsd = true;
        if (option == 's') isSystemV = true;
    }
    if (isBsd && isSystemV) usage("conflicting options");
    static Chunk buffer;
    int status = 0;
    for (const std::string& name : inputOperands(options.operands())) {
        const bool isWell = reported([&] {
            Input in(name);
            SystemVSum systemV;
            std::uint32_t bsd = 0;
            std::uint64_t size = 0;
            for (std::string_view s; !(s = in.read(buffer)).empty();) {
                if (isSystemV) systemV.update(s);
                else bsd = bsdSum(bsd, s);
                size += s.size();
            }
            if (isSystemV) {
                out.print(systemV.value(), ' ', (size + 511) / 512);
            } else {
                out.print(toBase(bsd, 10, 5), ' ');
                out.padded((size + 1023) / 1024, 5);
            }
            if (!options.operands().empty()) out.print(' ', name);
            out.put('\n');
        });
        if (!isWell) status = 2;
    }
    return status;
}

}  // namespace toolb
