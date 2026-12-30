#include "engine.hpp"

#include <algorithm>
#include <numeric>
#include <utility>

namespace sqlb {
namespace {

Error constraintError(std::size_t at, std::string_view message) { return queryError("constraint", at, message); }

/// The rows of a query before grouping and sorting.
class Source {
 public:
  Source(Pager& pager, Transaction* transaction, const Plan& plan) : reader_(pager, transaction, plan.driving, plan.drive), table_(plan.driving) {
    if (!plan.build) return;
    regions_.emplace();
    Reader customers(pager, transaction, TableId::Customers, *plan.build);
    Row row;
    while (customers.nextMatch(row)) regions_->put(row[0], row[1]);
  }

  bool next(QueryRow& out) {
    Row row;
    while (reader_.nextMatch(row)) {
      if (!regions_) {
        std::copy_n(row.begin(), info(table_).columns, out.begin() + slotOf({table_, 0}));
        return true;
      }
      const std::int64_t customer = row[1];
      const std::int64_t* region = regions_->find(customer);
      if (!region) continue;
      std::ranges::copy(row, out.begin());
      out[5] = customer;
      out[6] = *region;
      return true;
    }
    return false;
  }

 private:
  Reader reader_;
  TableId table_;
  std::optional<IntMap<std::int64_t>> regions_;  // By customer, for a join.
};

/// Groups in the order of their first rows, with a hash table of them.
class Groups {
 public:
  Groups(std::size_t keys, std::size_t values) : keyCount_(keys), valueCount_(values), slots_(16) {}

  std::size_t size() const { return rows_.size(); }
  const std::int64_t* keys(std::size_t group) const { return keys_.data() + group * keyCount_; }
  std::int64_t* values(std::size_t group) { return values_.data() + group * valueCount_; }
  const std::int64_t* values(std::size_t group) const { return values_.data() + group * valueCount_; }
  std::int64_t& rows(std::size_t group) { return rows_[group]; }
  std::int64_t rows(std::size_t group) const { return rows_[group]; }

  std::size_t add(const std::int64_t* key) {
    keys_.insert(keys_.end(), key, key + keyCount_);
    values_.resize(values_.size() + valueCount_);
    rows_.push_back(0);
    return rows_.size() - 1;
  }

  std::size_t findOrAdd(const std::int64_t* key) {
    const std::size_t slot = place(key);
    if (slots_[slot] != 0) return slots_[slot] - 1;
    const std::size_t group = add(key);
    slots_[slot] = group + 1;
    if (size() * 2 > slots_.size()) {
      slots_.assign(slots_.size() * 2, 0);
      for (std::size_t g = 0; g < size(); g++) slots_[place(keys(g))] = g + 1;
    }
    return group;
  }

 private:
  std::size_t place(const std::int64_t* key) const {
    std::uint64_t hash = 0;
    for (std::size_t i = 0; i < keyCount_; i++) hash = mix64(hash ^ static_cast<std::uint64_t>(key[i]));
    const std::size_t mask = slots_.size() - 1;
    std::size_t at = hash & mask;
    while (slots_[at] != 0 && !std::equal(key, key + keyCount_, keys(slots_[at] - 1))) at = (at + 1) & mask;
    return at;
  }

  std::size_t keyCount_, valueCount_;
  std::vector<std::int64_t> keys_, values_, rows_;
  std::vector<std::size_t> slots_;  // Groups from 1 on. 0 is free.
};

/// Whether `a` comes before `b`. `value(row, key)` is what a key looks at.
template <typename Value>
bool comesBefore(const std::vector<SortKey>& keys, Value value) {
  for (const SortKey& k : keys) {
    const auto [a, b] = value(k);
    if (a != b) return (a < b) != k.descending;
  }
  return false;
}

std::size_t limited(const Select& s, std::size_t rows) {
  return s.limit ? std::min<std::uint64_t>(rows, static_cast<std::uint64_t>(s.limit->count)) : rows;
}

void printRow(const Plan& plan, const QueryRow& row, Output& out) {
  for (std::size_t i = 0; i < plan.sources.size(); i++) {
    if (i > 0) out.text(",");
    out.number(row[plan.sources[i]]);
  }
  out.text("\n");
}

void printGroup(const Select& s, const Plan& plan, const Groups& groups, std::size_t group, Output& out) {
  for (std::size_t i = 0; i < s.items.size(); i++) {
    if (i > 0) out.text(",");
    if (s.items[i].kind == Item::Kind::Column) out.number(groups.keys(group)[plan.sources[i]]);
    else if (s.items[i].kind == Item::Kind::Sum && groups.rows(group) == 0) out.text("NULL");
    else out.number(groups.values(group)[i]);
  }
  out.text("\n");
}

void aggregate(const Select& s, const Plan& plan, Source& source, Output& out) {
  Groups groups(s.groupBy.size(), s.items.size());
  std::vector<std::int64_t> key(s.groupBy.size());
  if (key.empty()) groups.add(key.data());
  QueryRow row;
  while (source.next(row)) {
    std::size_t group = 0;
    if (!key.empty()) {
      for (std::size_t i = 0; i < key.size(); i++) key[i] = row[plan.groupSlots[i]];
      group = groups.findOrAdd(key.data());
    }
    groups.rows(group)++;
    std::int64_t* values = groups.values(group);
    for (std::size_t i = 0; i < s.items.size(); i++) {
      if (s.items[i].kind == Item::Kind::Count) values[i]++;
      if (s.items[i].kind != Item::Kind::Sum) continue;
      const auto sum = addChecked(values[i], row[plan.sources[i]]);
      if (!sum) throw queryError("overflow", s.items[i].at, "integer overflow in SUM");
      values[i] = *sum;
    }
  }
  std::vector<std::size_t> order(groups.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  if (plan.sorts) {
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
      return comesBefore(plan.keys, [&](const SortKey& k) {
        const auto of = [&](std::size_t g) { return k.isAggregate ? std::as_const(groups).values(g)[k.source] : groups.keys(g)[k.source]; };
        return std::pair{of(a), of(b)};
      });
    });
  }
  order.resize(limited(s, order.size()));
  for (std::size_t group : order) printGroup(s, plan, groups, group, out);
}

void sortRows(const Select& s, const Plan& plan, Source& source, Output& out) {
  std::vector<QueryRow> rows;
  QueryRow row{};
  while (source.next(row)) rows.push_back(row);
  std::ranges::sort(rows, [&](const QueryRow& a, const QueryRow& b) {
    return comesBefore(plan.keys, [&](const SortKey& k) { return std::pair{a[k.source], b[k.source]}; });
  });
  const std::size_t n = limited(s, rows.size());
  for (std::size_t i = 0; i < n; i++) printRow(plan, rows[i], out);
}

void streamRows(const Select& s, const Plan& plan, Source& source, Output& out) {
  QueryRow row{};
  for (std::int64_t n = 0; (!s.limit || n < s.limit->count) && source.next(row); n++) printRow(plan, row, out);
}

}  // namespace

void Session::execute(Select& s, Output& out) {
  resolve(s);
  const Plan plan = planSelect(s);
  if (s.explain) return explain(s, plan, out);
  if (s.limit && s.limit->count == 0) return;
  Source source(pager_, open(), plan);
  if (plan.aggregates) aggregate(s, plan, source, out);
  else if (plan.sorts) sortRows(s, plan, source, out);
  else streamRows(s, plan, source, out);
}

bool Session::exists(Transaction& transaction, TableId table, std::int64_t key) {
  return transaction[table].find(key) || BTree(pager_, table).find(key);
}

void Session::execute(const Insert& s, Transaction& transaction) {
  const TableId table = requireTable(s.table);
  const std::size_t columns = info(table).columns;
  for (const auto& t : s.tuples)
    if (t.values.size() != columns) throw queryError("semantic", t.at, "wrong number of values");
  for (const auto& t : s.tuples) {
    Row row{};
    std::ranges::copy(t.values, row.begin());
    if (row[0] < 1) throw constraintError(t.at, "id must be positive");
    if (table == TableId::Orders && !exists(transaction, TableId::Customers, row[1])) throw constraintError(t.at, "unknown customer");
    if (exists(transaction, table, row[0])) throw constraintError(t.at, "duplicate id");
    transaction[table].put(row, true);
  }
}

void Session::execute(Update& s, std::size_t at, Transaction& transaction) {
  const TableId table = requireTable(s.table);
  std::vector<std::pair<std::uint32_t, std::int64_t>> changes;
  for (const auto& a : s.assignments) {
    const auto column = findColumn(table, a.column);
    if (!column) throw queryError("unknown_column", a.column.at, "no such column");
    if (*column == 0) throw queryError("semantic", a.column.at, "cannot set id");
    if (std::ranges::any_of(changes, [&](const auto& c) { return c.first == *column; }))
      throw queryError("semantic", a.column.at, "column set twice");
    changes.emplace_back(*column, a.value);
  }
  resolve(s.where, table);

  // All matching rows first, so that no change is seen by the search.
  std::vector<Row> rows;
  const Access access = accessFor(table, s.where);
  Reader reader(pager_, &transaction, table, access);
  for (Row row{}; reader.nextMatch(row);) rows.push_back(row);
  for (Row& row : rows) {
    const std::int64_t before = row[1];
    for (const auto& [column, value] : changes) row[column] = value;
    if (table == TableId::Orders && row[1] != before && !exists(transaction, TableId::Customers, row[1]))
      throw constraintError(at, "unknown customer");
    transaction[table].put(row, false);
  }
}

void Session::execute(TransactionCommand command, std::size_t at) {
  if (command == TransactionCommand::Begin) {
    if (open_) throw queryError("txn", at, "transaction already open");
    open_.emplace();
    return;
  }
  if (!open_) throw queryError("txn", at, "no open transaction");
  Transaction transaction = std::move(*open_);
  open_.reset();
  if (command == TransactionCommand::Commit) transaction.commit(pager_);
}

template <typename Change>
void Session::change(Change apply) {
  if (open_) return apply(*open_);
  Transaction own;
  apply(own);
  own.commit(pager_);
}

void Session::run(std::vector<Statement>& script, Output& out) {
  for (Statement& s : script) {
    if (auto* select = std::get_if<Select>(&s.body)) execute(*select, out);
    else if (const auto* insert = std::get_if<Insert>(&s.body)) change([&](Transaction& t) { execute(*insert, t); });
    else if (auto* update = std::get_if<Update>(&s.body)) change([&](Transaction& t) { execute(*update, s.at, t); });
    else execute(std::get<TransactionCommand>(s.body), s.at);
  }
}

void Session::print(TableId table, const Access& access, Output& out) {
  Reader reader(pager_, open(), table, access);
  for (Row row; reader.next(row);) out.line(row.data(), info(table).columns);
}

void Session::lookup(TableId table, std::int64_t key, Output& out) {
  print(table, {.kind = Access::Kind::Lookup, .lo = key, .hi = key, .filters = {}}, out);
}

void Session::range(TableId table, std::int64_t lo, std::int64_t hi, Output& out) {
  print(table, {.kind = Access::Kind::Range, .lo = lo, .hi = hi, .filters = {}}, out);
}

}  // namespace sqlb
