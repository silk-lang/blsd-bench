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

/// Rows in the order of their ids, from leaf to leaf: those from `lo` to `hi`, or all of them with checks of the chain.
/// A leaf is read only when one of its rows is asked for.
class Cursor {
 public:
  static Cursor range(Pager& pager, TableId table, std::int64_t lo, std::int64_t hi) { return {pager, table, false, lo, hi}; }
  static Cursor scan(Pager& pager, TableId table) { return {pager, table, true, 0, 0}; }
  bool next(Row& row);

 private:
  Cursor(Pager& pager, TableId table, bool isScan, std::int64_t lo, std::int64_t hi)
      : pager_(&pager), table_(table), isScan_(isScan), lo_(lo), hi_(hi) {}

  bool start();
  bool enterNext();
  void enter(const Frame& frame) {
    leaf_ = Leaf(frame.data, table_);
    count_ = leaf_.count();
    at_ = 0;
  }

  Pager* pager_;
  TableId table_;
  bool isScan_;
  bool isStarted_ = false, isDone_ = false;
  std::int64_t lo_, hi_;
  Leaf leaf_{nullptr, table_};
  std::uint32_t count_ = 0, at_ = 0;
  std::uint64_t hops_ = 0;      // Of a range.
  std::vector<bool> visited_;   // Pages that a scan has seen.
  std::uint64_t seen_ = 0;      // Rows that a scan has seen.
  std::int64_t previous_ = 0;
};

}  // namespace sqlb
