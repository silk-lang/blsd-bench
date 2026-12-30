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

/// Reads a number that ends with `end` and goes on to what follows, in one pass over the text.
bool readField(std::string_view text, std::size_t& at, char end, std::int64_t& value) {
  std::size_t i = at;
  const bool isNegative = i < text.size() && text[i] == '-';
  if (isNegative) i++;
  const std::uint64_t limit = std::uint64_t{INT64_MAX} + (isNegative ? 1 : 0);
  const std::size_t start = i;
  std::uint64_t size = 0;
  for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; i++) {
    const auto digit = static_cast<std::uint64_t>(text[i] - '0');
    if (size > (limit - digit) / 10) return false;
    size = size * 10 + digit;
  }
  if (i == start || i == text.size() || text[i] != end) return false;
  value = static_cast<std::int64_t>(isNegative ? 0 - size : size);
  at = i + 1;
  return true;
}

}  // namespace

void insertCsv(Pager& pager, TableId table, const std::string& path) {
  const std::string file = readFile(path);
  std::uint64_t line = 1;
  const auto fail = [&](const auto&... parts) { return Error(2, concat("csv ", info(table).name, " at line ", line, ": ", parts...)); };

  const std::string first = header(table);
  if (!file.starts_with(first)) throw fail("bad header");
  std::size_t at = first.size();

  BTree tree(pager, table);
  const BTree customers(pager, TableId::Customers);
  const std::uint32_t columns = info(table).columns;
  while (at < file.size()) {
    line++;
    Row row{};
    for (std::uint32_t c = 0; c < columns; c++)
      if (!readField(file, at, c + 1 < columns ? ',' : '\n', row[c])) throw fail("bad field");
    if (row[0] < 1) throw fail("id must be positive");
    if (table == TableId::Orders && !customers.find(row[1])) throw fail("unknown customer ", row[1]);
    if (!tree.insert(row)) throw fail("duplicate id ", row[0]);
  }
}

}  // namespace sqlb
