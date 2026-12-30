// The arguments of a command.
#pragma once

#include <span>
#include <string>
#include <string_view>

namespace toolb {

/// Without the name of the command.
using Args = std::span<const std::string>;

/// Goes through options as POSIX has them. `letters` has all that exist, with a `:` after those that take a value.
/// Ends the command if one is wrong.
class Options {
public:
    explicit Options(Args args, std::string_view letters = "") : args_(args), letters_(letters) {}

    /// The next letter, or 0 after the last one.
    char next();
    /// What belongs to the letter.
    const std::string& value() const { return value_; }
    /// What follows the options.
    Args operands() const { return args_; }

private:
    Args args_;
    std::string_view letters_;
    std::size_t place_ = 0;  // Within an argument with several letters.
    std::string value_;
};

/// The operands of a command without options.
Args operandsOnly(Args args);
/// Ends the command if there are too few or too many operands.
void expectOperands(Args operands, std::size_t least, std::size_t most);
/// The only operand, or `-` if there is none.
std::string inputOperand(Args operands);
/// The operands, or `usual` if there are none.
Args operandsOr(Args operands, const std::string& usual);
/// All operands, or `-` if there are none.
Args inputOperands(Args operands);

}  // namespace toolb
