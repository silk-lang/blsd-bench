#include "csv.hpp"

#include "btree.hpp"
#include "text.hpp"

namespace sqlb {
namespace {

std::string header(TableId table) {
  std::string line;
  for (std::uint32_t c = 0; c < info(table).columns; c++) {
    line += info(table).columnNames[c];
    line += c + 1 < info(table).columns ? ',' : '\n';
  }
  return line;
}

/// Takes a number and the character after it from the start of the text.
std::optional<std::int64_t> takeField(std::string_view& text, char end) {
  const std::size_t n = text.find_first_of(",\n");
  if (n == text.npos || text[n] != end) return std::nullopt;
  const auto value = parseInt(text.substr(0, n));
  text.remove_prefix(n + 1);
  return value;
}

}  // namespace

void insertCsv(Pager& pager, TableId table, const std::string& path) {
  const std::string file = readFile(path);
  std::string_view rest = file;
  std::uint64_t line = 1;
  const auto fail = [&](const auto&... parts) { return Error(2, concat("csv ", info(table).name, " at line ", line, ": ", parts...)); };

  const std::string first = header(table);
  if (!rest.starts_with(first)) throw fail("bad header");
  rest.remove_prefix(first.size());

  BTree tree(pager, table);
  const BTree customers(pager, TableId::Customers);
  const std::uint32_t columns = info(table).columns;
  while (!rest.empty()) {
    line++;
    Row row{};
    for (std::uint32_t c = 0; c < columns; c++) {
      const auto value = takeField(rest, c + 1 < columns ? ',' : '\n');
      if (!value) throw fail("bad field");
      row[c] = *value;
    }
    if (row[0] < 1) throw fail("id must be positive");
    if (table == TableId::Orders && !customers.find(row[1])) throw fail("unknown customer ", row[1]);
    if (!tree.insert(row)) throw fail("duplicate id ", row[0]);
  }
}

}  // namespace sqlb
