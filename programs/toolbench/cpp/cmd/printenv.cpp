#include "commands.hpp"

#include <cstdlib>
#include <string>
#include <string_view>

#include "options.hpp"
#include "stream.hpp"

extern char** environ;

namespace toolb {
int runPrintenv(Args args) {
    const Args names = operandsOnly(args);
    if (names.empty())
        for (char** p = environ; *p; p++) out.print(std::string_view(*p), '\n');
    int status = 0;
    for (const std::string& name : names) {
        const char* value = name.find('=') == name.npos ? std::getenv(name.c_str()) : nullptr;
        if (value) out.print(std::string_view(value), '\n');
        else status = 1;
    }
    return status;
}

}  // namespace toolb
