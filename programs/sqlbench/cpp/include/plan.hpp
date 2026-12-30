// From names to columns, and how a query gets its rows (spec/m3.md sections 4 and 5).
#pragma once

#include <optional>
#include <span>
#include <vector>

#include "sql.hpp"
#include "text.hpp"

namespace sqlb {

/// The columns of `orders`, then those of `customers`: what a query sees of a row or of a joined pair.
using QueryRow = std::array<std::int64_t, 7>;
constexpr std::size_t slotOf(Column c) { return (c.table == TableId::Orders ? 0 : 5) + c.index; }

struct Filter {
  std::uint32_t column;  // Within its table.
  Comparison comparison;
  std::int64_t value;

  bool passes(const Row& row) const;
};

/// How to get at the rows of a table: all, one or those in a range of ids. The filters look at each afterwards.
struct Access {
  enum class Kind { Scan, Lookup, Range };
  Kind kind = Kind::Scan;
  std::int64_t lo = 0, hi = 0;
  std::vector<Filter> filters;

  bool passes(const Row& row) const;
};

struct SortKey {
  bool isAggregate;    // Then `source` is an item.
  std::size_t source;  // Else a key of the groups if there are any, or a slot of the row.
  bool descending;
};

struct Plan {
  TableId driving{};
  bool aggregates = false;
  bool sorts = false;
  Access drive;
  std::optional<Access> build;           // The customers to join with.
  std::vector<std::size_t> groupSlots;
  std::vector<std::size_t> sources;      // Per item: a slot, or the key of the group for a plain column of one.
  std::vector<SortKey> keys;
};

std::optional<TableId> findTable(const Name& name);
/// The table, or an error if there is none of this name.
TableId requireTable(const Name& name);
std::optional<std::uint32_t> findColumn(TableId table, const Name& name);

void resolve(Select& select);
void resolve(std::vector<Predicate>& predicates, TableId table);

Access accessFor(TableId table, const std::vector<Predicate>& predicates);
Plan planSelect(const Select& select);
void explain(const Select& select, const Plan& plan, Output& out);

}  // namespace sqlb
