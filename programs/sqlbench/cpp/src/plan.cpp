#include "plan.hpp"

#include <algorithm>
#include <functional>
#include <limits>

namespace sqlb {
namespace {

Column find(const ColumnRef& ref, std::span<const TableId> tables) {
  if (ref.table) {
    const auto table = findTable(*ref.table);
    if (!table || std::ranges::find(tables, *table) == tables.end())
      throw queryError("unknown_table", ref.table->at, "table not in FROM");
    const auto column = findColumn(*table, ref.name);
    if (!column) throw queryError("unknown_column", ref.name.at, "no such column");
    return {*table, *column};
  }
  std::optional<Column> found;
  for (TableId table : tables) {
    const auto column = findColumn(table, ref.name);
    if (!column) continue;
    if (found) throw queryError("ambiguous_column", ref.at(), "column in both tables");
    found = {table, *column};
  }
  if (!found) throw queryError("unknown_column", ref.at(), "no such column");
  return *found;
}

bool names(const ColumnRef& ref, std::string_view table, std::string_view column) {
  return ref.table && equalsIgnoringCase(ref.table->text, table) && equalsIgnoringCase(ref.name.text, column);
}

Error semanticError(std::size_t at, std::string_view message) { return queryError("semantic", at, message); }

void checkJoin(const Join& join, TableId from) {
  if (from != TableId::Orders || requireTable(join.table) != TableId::Customers)
    throw semanticError(join.table.at, "only orders JOIN customers is supported");
  const auto matches = [](const ColumnRef& a, const ColumnRef& b) { return names(a, "orders", "customer_id") && names(b, "customers", "id"); };
  if (!matches(join.left, join.right) && !matches(join.right, join.left))
    throw semanticError(join.left.at(), "join condition must be orders.customer_id = customers.id");
}

bool isColumn(const Item& it) { return it.kind == Item::Kind::Column; }

/// The place of a column in GROUP BY, or its size.
std::size_t groupIndex(const Select& s, const Column& c) {
  return static_cast<std::size_t>(std::ranges::find(s.groupBy, c, &ColumnRef::column) - s.groupBy.begin());
}
bool isGrouped(const Select& s, const Item& it) { return groupIndex(s, it.ref.column) < s.groupBy.size(); }

/// The place of an equal aggregate among the items, or their number.
std::size_t aggregateIndex(const Select& s, const Item& key) {
  const auto found = std::ranges::find_if(s.items, [&](const Item& it) { return it.sameAggregate(key); });
  return static_cast<std::size_t>(found - s.items.begin());
}

void checkGroups(const Select& s) {
  const bool hasAggregate = !std::ranges::all_of(s.items, isColumn);
  const bool isGroupedQuery = !s.groupBy.empty();
  for (const Item& it : s.items) {
    if (!isColumn(it)) continue;
    if (isGroupedQuery && !isGrouped(s, it)) throw semanticError(it.at, "column is not grouped");
    if (!isGroupedQuery && hasAggregate) throw semanticError(it.at, "column with aggregates");
  }
  for (const Item& key : s.orderBy) {
    if (hasAggregate && !isGroupedQuery) throw semanticError(key.at, "ORDER BY on a single aggregate row");
    if (!isColumn(key)) {
      if (aggregateIndex(s, key) == s.items.size()) throw semanticError(key.at, "aggregate key not in the select list");
    } else if (isGroupedQuery && !isGrouped(s, key)) {
      throw semanticError(key.at, "ORDER BY column is not grouped");
    }
  }
  if (s.limit && s.orderBy.empty()) throw semanticError(s.limit->at, "LIMIT without ORDER BY");
}

}  // namespace

std::optional<TableId> findTable(const Name& name) {
  for (TableId table : Tables)
    if (equalsIgnoringCase(name.text, info(table).name)) return table;
  return std::nullopt;
}

TableId requireTable(const Name& name) {
  const auto table = findTable(name);
  if (!table) throw queryError("unknown_table", name.at, "no such table");
  return *table;
}

std::optional<std::uint32_t> findColumn(TableId table, const Name& name) {
  for (std::uint32_t c = 0; c < info(table).columns; c++)
    if (equalsIgnoringCase(name.text, info(table).columnNames[c])) return c;
  return std::nullopt;
}

void resolve(std::vector<Predicate>& predicates, TableId table) {
  for (Predicate& p : predicates) p.ref.column = find(p.ref, {&table, 1});
}

/// Looks at the references in the order of the text, so that the first mistake is the one reported.
void resolve(Select& s) {
  s.table = requireTable(s.from);
  std::vector<TableId> tables{s.table};
  if (s.join) {
    requireTable(s.join->table);
    checkJoin(*s.join, s.table);
    tables.push_back(TableId::Customers);
  }
  const auto fill = [&](ColumnRef& ref) { ref.column = find(ref, tables); };
  for (Item& it : s.items)
    if (it.kind != Item::Kind::Count) fill(it.ref);
  if (s.join) {
    fill(s.join->left);
    fill(s.join->right);
  }
  for (Predicate& p : s.where) fill(p.ref);
  for (ColumnRef& ref : s.groupBy) fill(ref);
  for (Item& it : s.orderBy)
    if (it.kind != Item::Kind::Count) fill(it.ref);
  checkGroups(s);
}

bool Filter::passes(const Row& row) const {
  const std::int64_t v = row[column];
  switch (comparison) {
    case Comparison::Equal: return v == value;
    case Comparison::NotEqual: return v != value;
    case Comparison::Less: return v < value;
    case Comparison::LessEqual: return v <= value;
    case Comparison::Greater: return v > value;
    case Comparison::GreaterEqual: return v >= value;
  }
  return false;
}

bool Access::passes(const Row& row) const {
  for (const Filter& f : filters)
    if (!f.passes(row)) return false;
  return true;
}

Access accessFor(TableId table, const std::vector<Predicate>& predicates) {
  using Limits = std::numeric_limits<std::int64_t>;
  Access a{.lo = Limits::min(), .hi = Limits::max(), .filters = {}};
  bool isNarrowed = false;
  const auto atLeast = [&](std::int64_t v) { a.lo = std::max(a.lo, v); };
  const auto atMost = [&](std::int64_t v) { a.hi = std::min(a.hi, v); };
  const auto nothing = [&] { a.lo = Limits::max(), a.hi = Limits::min(); };
  for (const Predicate& p : predicates) {
    if (p.ref.column.table != table) continue;
    a.filters.push_back({p.ref.column.index, p.comparison, p.value});
    if (p.ref.column.index != 0 || p.comparison == Comparison::NotEqual) continue;
    isNarrowed = true;
    switch (p.comparison) {
      case Comparison::Equal: atLeast(p.value), atMost(p.value); break;
      case Comparison::GreaterEqual: atLeast(p.value); break;
      case Comparison::LessEqual: atMost(p.value); break;
      case Comparison::Greater: p.value == Limits::max() ? nothing() : atLeast(p.value + 1); break;
      case Comparison::Less: p.value == Limits::min() ? nothing() : atMost(p.value - 1); break;
      case Comparison::NotEqual: break;
    }
  }
  a.kind = !isNarrowed ? Access::Kind::Scan : a.lo == a.hi ? Access::Kind::Lookup : Access::Kind::Range;
  return a;
}

Plan planSelect(const Select& s) {
  Plan plan;
  plan.driving = s.table;
  plan.drive = accessFor(s.table, s.where);
  if (s.join) plan.build = accessFor(TableId::Customers, s.where);
  plan.aggregates = !s.groupBy.empty() || !std::ranges::all_of(s.items, isColumn);

  for (const ColumnRef& ref : s.groupBy) plan.groupSlots.push_back(slotOf(ref.column));
  for (const Item& it : s.items)
    plan.sources.push_back(isColumn(it) && plan.aggregates ? groupIndex(s, it.ref.column) : slotOf(it.ref.column));

  const Column id{s.table, 0};
  // Rows come in the order of the ids already.
  const bool isOrdered = !plan.aggregates && !s.orderBy.empty() && isColumn(s.orderBy[0]) && s.orderBy[0].ref.column == id && !s.orderBy[0].descending;
  plan.sorts = !s.orderBy.empty() && !isOrdered;

  // After the keys of the query come others that make the order complete.
  const auto isKey = [&](const Column& c) {
    return std::ranges::any_of(s.orderBy, [&](const Item& it) { return isColumn(it) && it.ref.column == c; });
  };
  for (const Item& key : s.orderBy) {
    if (!isColumn(key)) plan.keys.push_back({true, aggregateIndex(s, key), key.descending});
    else plan.keys.push_back({false, plan.aggregates ? groupIndex(s, key.ref.column) : slotOf(key.ref.column), key.descending});
  }
  if (plan.aggregates) {
    for (std::size_t i = 0; i < s.groupBy.size(); i++)
      if (!isKey(s.groupBy[i].column)) plan.keys.push_back({false, i, false});
  } else if (!isKey(id)) {
    plan.keys.push_back({false, slotOf(id), false});
  }
  return plan;
}

static void explainAccess(const Access& a, Output& out) {
  switch (a.kind) {
    case Access::Kind::Scan: out.text("scan"); break;
    case Access::Kind::Lookup: out.text(concat("lookup ", a.lo)); break;
    case Access::Kind::Range: out.text(concat("range ", a.lo, " ", a.hi)); break;
  }
  if (!a.filters.empty()) out.text(concat(" filter ", a.filters.size()));
  out.text("\n");
}

void explain(const Select& s, const Plan& plan, Output& out) {
  if (plan.build) {
    out.text("build customers ");
    explainAccess(*plan.build, out);
    out.text("probe orders ");
  } else {
    out.text(concat("from ", info(plan.driving).name, " "));
  }
  explainAccess(plan.drive, out);
  if (plan.aggregates) {
    const auto aggregates = static_cast<std::size_t>(std::ranges::count_if(s.items, std::not_fn(isColumn)));
    out.text(concat("aggregate keys=", s.groupBy.size(), " aggs=", aggregates, "\n"));
  }
  if (plan.sorts) out.text(concat("sort keys=", plan.keys.size(), "\n"));
  if (s.limit) out.text(concat("limit ", s.limit->count, "\n"));
  out.text(concat("output columns=", s.items.size(), "\n"));
}

}  // namespace sqlb
