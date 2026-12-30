#include "commands.hpp"

#include <string>

#include "options.hpp"
#include "stream.hpp"

namespace toolb {
int runDos2unix(Args args) {
    const std::string data = readInput(inputOperand(operandsOnly(args)));
    for (std::size_t i = 0; i < data.size(); i++)
        if (data[i] != '\r' || i + 1 == data.size() || data[i + 1] != '\n') out.put(data[i]);
    return 0;
}

}  // namespace toolb
