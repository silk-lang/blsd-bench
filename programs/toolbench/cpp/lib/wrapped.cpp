#include "wrapped.hpp"

#include <algorithm>

#include "diag.hpp"
#include "numbers.hpp"
#include "stream.hpp"

namespace toolb {

int runWrappedCode(Args args, std::string (*encode)(std::string_view), std::optional<std::string> (*decode)(std::string_view)) {
    Options options(args, "dw:");
    bool decodes = false;
    std::optional<std::string> columnsText;
    while (const char option = options.next()) {
        if (option == 'd') decodes = true;
        if (option == 'w') columnsText = options.value();
    }
    const auto columns = static_cast<std::size_t>(columnsText ? countArgument(*columnsText) : 76);
    const std::string name = inputOperand(options.operands());
    std::string data = readInput(name);
    if (decodes) {
        std::erase_if(data, [](char c) { return c == '\n' || c == '\r'; });
        const auto bytes = decode(data);
        if (!bytes) throw FileError(name, "invalid input");
        out.write(*bytes);
        return 0;
    }
    const std::string text = encode(data);
    const std::size_t step = columns == 0 ? text.size() : columns;
    for (std::size_t i = 0; i < text.size(); i += std::min(step, text.size() - i)) out.print(std::string_view(text).substr(i, step), '\n');
    return 0;
}

}  // namespace toolb
