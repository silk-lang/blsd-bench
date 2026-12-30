// One B+ tree per table, with the id as its key (spec/format.md sections 5 and 6), and two ways to walk its leaves.
#pragma once

#include <vector>

#include "pager.hpp"

namespace sqlb {

class BTree {
 public:
  BTree(Pager& pager, TableId table) : pager_(pager), table_(table) {}

  /// Whether the key is there. If so, `row` gets its columns.
  bool find(std::int64_t key, Row* row = nullptr) const;
  /// Adds a row. False if its id is there already.
  bool insert(const Row& row);
  /// Overwrites the row with the same id, which must be there.
  void update(const Row& row);

  /// The leaf that has the key if any does. The tree must have rows.
  Frame& leafFor(std::int64_t key) const { return descend(key, nullptr); }

 private:
  struct Step {
    Frame* frame;
    std::uint32_t child;
  };
  using Path = std::array<Step, MaxDepth>;

  Frame& descend(std::int64_t key, Path* path) const;
  void insertIntoParents(const Path& path, std::int64_t key, std::uint64_t left, std::uint64_t right);

  Pager& pager_;
  TableId table_;
};

/// The rows with ids from `lo` to `hi`. A leaf is read only when one of its rows is asked for.
class RangeCursor {
 public:
  RangeCursor(Pager& pager, TableId table, std::int64_t lo, std::int64_t hi) : pager_(pager), table_(table), lo_(lo), hi_(hi) {}
  bool next(Row& row);

 private:
  enum class State { New, Running, Done };

  void enter(Frame& frame) {
    leaf_ = Leaf(frame.data.get(), table_);
    count_ = leaf_.count();
    state_ = State::Running;
  }

  Pager& pager_;
  TableId table_;
  std::int64_t lo_, hi_;
  State state_ = State::New;
  Leaf leaf_{nullptr, table_};
  std::uint32_t count_ = 0, at_ = 0;
  std::uint64_t hops_ = 0;
};

/// All rows, from leaf to leaf, with checks of the chain.
class ScanCursor {
 public:
  ScanCursor(Pager& pager, TableId table)
      : pager_(pager), table_(table), next_(pager.tree(table).first), visited_(pager.pageCount()) {}
  bool next(Row& row);

 private:
  Pager& pager_;
  TableId table_;
  Leaf leaf_{nullptr, table_};
  std::uint32_t count_ = 0, at_ = 0;
  std::uint64_t next_, seen_ = 0;
  std::vector<bool> visited_;
  std::int64_t previous_ = 0;
};

}  // namespace sqlb
