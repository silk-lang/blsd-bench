// The writes of a transaction, and reading through them (spec/m3.md sections 6.1 and 6.4).
#include <algorithm>
#include <utility>

#include "engine.hpp"

namespace sqlb {

void TableWrites::put(const Row& row, bool isNew) {
  if (const std::size_t* i = byKey_.find(row[0])) {
    entries_[*i].row = row;
    return;
  }
  byKey_.put(row[0], entries_.size());
  entries_.push_back({row, isNew});
  if (isNew) {
    newKeys_.push_back(row[0]);
    isSorted_ = false;
  }
}

const std::vector<std::int64_t>& TableWrites::newKeys() {
  if (!std::exchange(isSorted_, true)) std::ranges::sort(newKeys_);
  return newKeys_;
}

std::vector<const TableWrites::Entry*> TableWrites::inOrder() const {
  std::vector<const Entry*> all;
  all.reserve(entries_.size());
  for (const Entry& e : entries_) all.push_back(&e);
  std::ranges::sort(all, {}, [](const Entry* e) { return e->row[0]; });
  return all;
}

void Transaction::commit(Pager& pager) {
  if (std::ranges::all_of(tables, &TableWrites::empty)) return;
  for (TableId table : Tables) {
    BTree tree(pager, table);
    for (const TableWrites::Entry* e : (*this)[table].inOrder()) {
      if (!e->isNew) tree.update(e->row);
      else if (!tree.insert(e->row)) throw formatError("duplicate key ", e->row[0], " at commit");
    }
  }
  pager.flush();
}

Reader::Reader(Pager& pager, Transaction* transaction, TableId table, const Access& access)
    : pager_(pager), table_(table), access_(access), writes_(transaction && !(*transaction)[table].empty() ? &(*transaction)[table] : nullptr) {
  if (access.kind == Access::Kind::Lookup) return;
  const bool isScan = access.kind == Access::Kind::Scan;
  if (isScan) cursor_.emplace<ScanCursor>(pager, table);
  else cursor_.emplace<RangeCursor>(pager, table, access.lo, access.hi);
  if (!writes_) return;
  const auto& keys = writes_->newKeys();
  newKey_ = keys.data();
  newKeysEnd_ = keys.data() + keys.size();
  if (!isScan) {
    newKey_ = std::lower_bound(newKey_, newKeysEnd_, access.lo);
    newKeysEnd_ = access.lo <= access.hi ? std::upper_bound(newKey_, newKeysEnd_, access.hi) : newKey_;
  }
}

bool Reader::nextStored(Row& row) {
  if (auto* scan = std::get_if<ScanCursor>(&cursor_)) return scan->next(row);
  return std::get<RangeCursor>(cursor_).next(row);
}

bool Reader::next(Row& row) {
  if (access_.kind == Access::Kind::Lookup) {
    if (std::exchange(isDone_, true)) return false;
    if (const Row* changed = writes_ ? writes_->find(access_.lo) : nullptr) row = *changed;
    else if (!BTree(pager_, table_).find(access_.lo, &row)) return false;
    pager_.stats.rowsVisited++;
    return true;
  }
  if (!writes_) return nextStored(row);

  if (!pending_ && !isDone_ && !nextStored(pending_.emplace())) {
    pending_.reset();
    isDone_ = true;
  }
  const bool hasNew = newKey_ != newKeysEnd_;
  if (hasNew && (!pending_ || *newKey_ < (*pending_)[0])) {
    row = *writes_->find(*newKey_++);
    pager_.stats.rowsVisited++;
    return true;
  }
  if (!pending_) return false;
  const Row* changed = writes_->find((*pending_)[0]);
  row = changed ? *changed : *pending_;
  pending_.reset();
  return true;
}

}  // namespace sqlb
