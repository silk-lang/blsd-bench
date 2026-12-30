// All commands in one program. It runs the one that it is called by, or the one that its first argument names.
#include <string>
#include <string_view>
#include <vector>

#include "commands.hpp"
#include "diag.hpp"
#include "stream.hpp"

namespace {

using namespace toolb;

constexpr std::string_view ProgramName = "toolb";

[[noreturn]] void failUsage() {
    diagPlain("usage: toolb NAME [ARG]...");
    throw Exit{2};
}

const CommandInfo& commandFor(std::string_view name) {
    setCommandName(name);
    if (const CommandInfo* command = findCommand(name)) return *command;
    diag("command not found");
    throw Exit{127};
}

int run(const CommandInfo& command, Args args) {
    try {
        return command.run(args);
    } catch (const FileError& e) {
        e.report();
        return 2;
    }
}

int dispatch(std::string_view program, Args args) {
    program.remove_prefix(program.rfind('/') + 1);
    if (program != ProgramName) return run(commandFor(program), args);
    if (args.empty()) failUsage();
    const std::string_view first = args[0];
    if (first == "--list" && args.size() == 1) {
        for (const CommandInfo& command : allCommands()) out.print(command.name, '\n');
        return 0;
    }
    if (first == "--help" && args.size() == 2) {
        out.write(commandFor(args[1]).help);
        return 0;
    }
    if (first.starts_with('-')) failUsage();
    return run(commandFor(first), args.subspan(1));
}

}  // namespace

int main(int argc, char** argv) {
    int status;
    try {
        const std::vector<std::string> args(argv + (argc > 0), argv + argc);
        status = dispatch(argc > 0 ? std::string_view(argv[0]) : ProgramName, args);
    } catch (const Exit& e) {
        status = e.status;
    }
    out.flush();
    return status;
}
