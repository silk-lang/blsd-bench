// What `tar`, `ar` and `cpio` have in common, and the headers of `tar`.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace toolb {

/// Whether a member would end up outside of the current directory.
bool isUnsafeName(std::string_view name);

// ---------------------------------------------------------------- tar

struct BadArchive {};

using TarBlock = std::array<char, 512>;

struct TarMember {
    std::string name, link;
    char type;  // `0` for files, `5` for directories, `2` for symbolic links.
    std::uint64_t mode, size, time;
    std::string_view body;
};

/// The header of a member. Nothing if a name is too long.
std::optional<TarBlock> tarHeader(const TarMember& member);
/// Takes a member from the start of an archive. Nothing at the end. Throws `BadArchive`.
std::optional<TarMember> takeTarMember(std::string_view& archive);

// ---------------------------------------------------------------- extraction

/// Makes the files of an archive. When it goes away, it sets the times of the directories it has made.
class Extractor {
public:
    Extractor() = default;
    Extractor(const Extractor&) = delete;
    Extractor& operator=(const Extractor&) = delete;
    ~Extractor();

    enum class Kind { File, Directory, Link };
    /// Makes one of them. The content of a link is its target. Returns 0 or a value of errno.
    int extract(Kind kind, const std::string& name, std::uint64_t mode, std::int64_t time, std::string_view content);
    int makeParents(std::string_view name);

private:
    int file(const std::string& name, std::uint64_t mode, std::int64_t time, std::string_view data);
    int directory(const std::string& name, std::uint64_t mode, std::int64_t time);
    int symbolicLink(const std::string& name, const std::string& target);

    struct Made {
        std::string name;
        std::int64_t time;
    };
    std::vector<Made> directories_;
};

}  // namespace toolb
