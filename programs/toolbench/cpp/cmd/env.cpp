#include "commands.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "diag.hpp"
#include "options.hpp"
#include "stream.hpp"

extern char** environ;

namespace toolb {
/// Prints the environment as it would be. It does not run anything.
int runEnv(Args args) {
    Options options(args, "iu:");
    bool startsEmpty = false;
    std::vector<std::string> removed;
    while (const char option = options.next()) {
        if (option == 'i') startsEmpty = true;
        if (option == 'u') removed.push_back(options.value());
    }
    std::map<std::string_view, std::string_view> variables;
    if (!startsEmpty) {
        for (char** p = environ; *p; p++) {
            const std::string_view variable = *p;
            const std::size_t equals = variable.find('=');
            if (equals != variable.npos) variables.try_emplace(variable.substr(0, equals), variable.substr(equals + 1));
        }
    }
    for (const std::string& name : removed) variables.erase(name);
    for (const std::string_view operand : options.operands()) {
        const std::size_t equals = operand.find('=');
        if (equals == 0 || equals == operand.npos) usage("invalid argument: ", operand);
        variables[operand.substr(0, equals)] = operand.substr(equals + 1);
    }
    for (const auto& [name, value] : variables) out.print(name, '=', value, '\n');
    return 0;
}

}  // namespace toolb
