// The database file with a cache of 4096 pages, of which the least recently used goes first (spec/format.md
// sections 7 and 8).
#pragma once

#include <array>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "page.hpp"

namespace sqlb {

/// Where the tree of a table is.
struct TableTree {
  std::uint64_t root = 0, rows = 0, first = 0;
  std::uint32_t depth = 0;
};

struct Stats {
  std::uint64_t pageReads = 0, cacheHits = 0, pageWrites = 0, pageAllocs = 0;
  std::uint64_t leafSplits = 0, innerSplits = 0, rootSplits = 0, rowsVisited = 0;

  void print(std::FILE* to) const;
};

struct Frame {
  std::uint64_t page = 0;
  std::uint8_t* data = nullptr;
  std::int32_t older = -1, newer = -1;
  bool dirty = false;
};

class Pager {
 public:
  enum class Mode { Create, Read, Write };

  /// Opens the file and checks its header, or starts an empty one.
  Pager(const std::string& path, Mode mode);
  Pager(const Pager&) = delete;
  Pager& operator=(const Pager&) = delete;
  ~Pager();

  /// The page, which must be of this kind and table.
  Frame& fetch(std::uint64_t page, TableId table, PageKind kind);
  /// A new page of zeros at the end of the file.
  Frame& allocate();
  /// Reads a page past the cache.
  void readRaw(std::uint64_t page, std::uint8_t* to) const;

  /// Writes the changed pages in their order, then the header.
  void flush();
  /// Closes the file. The destructor does that too, but cannot tell of an error.
  void close();

  TableTree& tree(TableId t) { return trees_[index(t)]; }
  std::uint64_t pageCount() const { return pageCount_; }

  Stats stats;

 private:
  static constexpr std::int32_t None = -1;
  static constexpr std::size_t CacheFrames = 4096;
  static constexpr std::size_t SlotCount = 2 * CacheFrames;

  void readHeader(const std::string& path);
  void writePage(std::uint64_t page, const std::uint8_t* data);

  std::int32_t findFrame(std::uint64_t page) const;
  void addSlot(std::uint64_t page, std::int32_t frame);
  void removeSlot(std::uint64_t page);
  void detach(std::int32_t frame);
  void makeNewest(std::int32_t frame);
  std::int32_t takeFrame();

  int fd_ = -1;
  std::uint64_t pageCount_ = 1;
  std::array<TableTree, 2> trees_;
  std::unique_ptr<std::uint8_t[]> memory_;  // The pages of all frames, one after the other.
  std::vector<Frame> frames_;           // Grows up to CacheFrames and never moves.
  std::int32_t oldest_ = None, newest_ = None;
  std::int32_t spare_ = None;           // A frame without a page, to use first.
  std::vector<std::int32_t> slots_;     // From pages to frames: open addressing.
};

}  // namespace sqlb
