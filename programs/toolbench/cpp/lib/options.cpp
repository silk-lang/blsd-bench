#include "options.hpp"

#include "diag.hpp"

namespace toolb {

char Options::next() {
    if (place_ == 0) {
        if (args_.empty() || args_[0].size() < 2 || args_[0][0] != '-') return 0;
        if (args_[0] == "--") {
            args_ = args_.subspan(1);
            return 0;
        }
        place_ = 1;
    }
    const std::string& arg = args_[0];
    const char letter = arg[place_++];
    const std::string option{'-', letter};
    const std::size_t found = letters_.find(letter);
    if (found == letters_.npos || letter == ':') usage("invalid option: ", option);
    const bool takesValue = letters_.substr(found + 1).starts_with(':');
    if (takesValue) {
        if (place_ < arg.size()) value_ = arg.substr(place_);
        else if (args_.size() > 1) {
            args_ = args_.subspan(1);
            value_ = args_[0];
        } else usage("missing argument: ", option);
    }
    if (takesValue || place_ == arg.size()) {
        args_ = args_.subspan(1);
        place_ = 0;
    }
    return letter;
}

Args operandsOnly(Args args) {
    Options options(args);
    options.next();
    return options.operands();
}

void expectOperands(Args operands, std::size_t least, std::size_t most) {
    if (operands.size() < least) usage("missing operand");
    if (operands.size() > most) usage("extra operand: ", operands[most]);
}

std::string inputOperand(Args operands) {
    expectOperands(operands, 0, 1);
    return operands.empty() ? "-" : operands[0];
}

Args operandsOr(Args operands, const std::string& usual) { return operands.empty() ? Args(&usual, 1) : operands; }

Args inputOperands(Args operands) {
    static const std::string StandardInput = "-";
    return operandsOr(operands, StandardInput);
}

}  // namespace toolb
