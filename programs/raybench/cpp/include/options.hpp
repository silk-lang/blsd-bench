// Command lines: paths first, then options in any order, each at most once (spec m1.2 "Command line").
#pragma once

#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

namespace rayb {

using Args = std::span<const std::string_view>;

/// An option and where its value goes.
class Option {
public:
    Option(std::string_view name, std::string& text) : name_(name), text_(&text) {}
    Option(std::string_view name, bool& flag) : name_(name), flag_(&flag) {}
    Option(std::string_view name, std::uint64_t& number, std::uint64_t lo, std::uint64_t hi) : name_(name), number_(&number), lo_(lo), hi_(hi) {}
    /// A choice of two words. The second one sets the flag.
    Option(std::string_view name, bool& flag, std::string_view no, std::string_view yes) : name_(name), flag_(&flag), no_(no), yes_(yes) {}

    std::string_view name() const { return name_; }
    bool takesValue() const { return !flag_ || !yes_.empty(); }
    void set(std::string_view value) const;

private:
    std::string_view name_;
    std::string* text_ = nullptr;
    bool* flag_ = nullptr;
    std::uint64_t* number_ = nullptr;
    std::uint64_t lo_ = 0, hi_ = 0;
    std::string_view no_, yes_;
};

/// Throws unless there are that many paths and all options are good. The first option is required.
void parseArgs(std::string_view command, Args args, std::size_t paths, std::initializer_list<Option> options);

}  // namespace rayb
