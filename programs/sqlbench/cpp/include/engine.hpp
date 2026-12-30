// Runs statements (spec/m3.md sections 5.2 and 6, spec/m4.md section 2).
#pragma once

#include <array>
#include <optional>
#include <variant>
#include <vector>

#include "btree.hpp"
#include "int_map.hpp"
#include "plan.hpp"
#include "sql.hpp"
#include "text.hpp"

namespace sqlb {

/// The rows of a table that a transaction has changed.
class TableWrites {
 public:
  struct Entry {
    Row row;
    bool isNew;  // Not in the tree.
  };

  bool empty() const { return entries_.empty(); }
  const Row* find(std::int64_t key) const {
    const std::size_t* i = entries_.empty() ? nullptr : byKey_.find(key);
    return i ? &entries_[*i].row : nullptr;
  }
  /// The new value of a row. One that is here already stays new or not.
  void put(const Row& row, bool isNew);
  /// The keys that are not in the tree, in order.
  const std::vector<std::int64_t>& newKeys();
  /// All changed rows in the order of their keys.
  std::vector<const Entry*> inOrder() const;

 private:
  std::vector<Entry> entries_;
  IntMap<std::size_t> byKey_;
  std::vector<std::int64_t> newKeys_;
  bool isSorted_ = true;
};

struct Transaction {
  std::array<TableWrites, 2> tables;

  TableWrites& operator[](TableId t) { return tables[index(t)]; }
  /// Changes the trees, then the file.
  void commit(Pager& pager);
};

/// The rows of an access path as a transaction sees them, in the order of their ids.
class Reader {
 public:
  Reader(Pager& pager, Transaction* transaction, TableId table, const Access& access);
  bool next(Row& row);
  /// The next one that passes the filters.
  bool nextMatch(Row& row) {
    while (next(row))
      if (access_.passes(row)) return true;
    return false;
  }

 private:
  bool nextStored(Row& row);

  Pager& pager_;
  TableId table_;
  const Access& access_;
  TableWrites* writes_;  // None if nothing has changed.
  std::variant<std::monostate, ScanCursor, RangeCursor> cursor_;  // None for a single row.
  bool isDone_ = false;
  const std::int64_t *newKey_ = nullptr, *newKeysEnd_ = nullptr;
  std::optional<Row> pending_;  // Read from the tree, but a new row may come first.
};

/// Runs scripts one after the other. A transaction stays open until its end, and is lost with the session.
class Session {
 public:
  explicit Session(Pager& pager) : pager_(pager) {}

  void run(std::vector<Statement>& script, Output& out);
  void lookup(TableId table, std::int64_t key, Output& out);
  void range(TableId table, std::int64_t lo, std::int64_t hi, Output& out);

 private:
  void execute(TransactionCommand command, std::size_t at);
  void execute(Select& select, Output& out);
  void execute(const Insert& insert, Transaction& transaction);
  void execute(Update& update, std::size_t at, Transaction& transaction);

  /// Runs a change in the open transaction, or in one of its own.
  template <typename Change>
  void change(Change apply);
  bool exists(Transaction& transaction, TableId table, std::int64_t key);
  void print(TableId table, const Access& access, Output& out);
  Transaction* open() { return open_ ? &*open_ : nullptr; }

  Pager& pager_;
  std::optional<Transaction> open_;
};

}  // namespace sqlb
