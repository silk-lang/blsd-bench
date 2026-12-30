#include "commands.hpp"

#include <cstdint>

#include "diag.hpp"
#include "files.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

void printField(char field, const std::string& path, const Status& status) {
    switch (field) {
    case 'n': return out.print(path);
    case 'F': return out.print(typeName(status.st_mode));
    case 's': return out.print(status.st_size);
    case 'a': return out.print(toBase(status.st_mode & 07777, 8));
    case 'A': return out.print(modeString(status.st_mode));
    case 'h': return out.print(status.st_nlink);
    case 'Y': {
        // Before 1970, the nanoseconds count upwards from the second before.
        const timespec time = modificationTime(status);
        return out.print(time.tv_sec + (time.tv_sec < 0 && time.tv_nsec > 0));
    }
    case '%': return out.put('%');
    default: return out.print('%', field);
    }
}

}  // namespace

int runStat(Args args) {
    Options options(args, "Lc:");
    std::string format = "%n %F %a %s";
    bool follows = false;
    while (const char option = options.next()) {
        if (option == 'L') follows = true;
        if (option == 'c') format = options.value();
    }
    expectOperands(options.operands(), 1, SIZE_MAX);
    int result = 0;
    for (const std::string& path : options.operands()) {
        const bool isWell = reported([&] {
            const Status status = statusOf(path, follows);
            for (std::size_t i = 0; i < format.size(); i++) {
                if (format[i] == '%' && i + 1 < format.size()) printField(format[++i], path, status);
                else out.put(format[i]);
            }
            out.put('\n');
        });
        if (!isWell) result = 2;
    }
    return result;
}

}  // namespace toolb
