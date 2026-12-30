// PAM files (spec/m1.md section 1).
#pragma once

#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>

#include "view.hpp"

namespace imgb {

/// An image as read: the whole file, and a view of the pixels inside.
class Image {
public:
    /// Reads and checks a file. Throws `Failure`.
    static Image read(const std::string& path);

    View view() const { return view_; }

private:
    std::unique_ptr<std::uint8_t[]> file_;
    View view_;
};

/// Writes the canonical header and the pixels of a contiguous view.
void writePam(const std::string& path, View view);
void writeFile(const std::string& path, std::initializer_list<std::string_view> parts);

}  // namespace imgb
