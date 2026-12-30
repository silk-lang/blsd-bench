#pragma once

#include <stdexcept>

/// A wrong option or file. The message goes to stderr, and the program ends with status 2.
class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
