// The file format (spec/format.md): 4096-byte pages of little-endian numbers. A page stays as bytes, and the classes
// here read and write its fields.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace sqlb {

inline constexpr std::uint32_t PageSize = 4096;
inline constexpr std::uint32_t FormatVersion = 2;
inline constexpr std::uint32_t MaxDepth = 16;
inline constexpr std::uint32_t PageHeader = 32;
inline constexpr std::uint32_t InnerCapacity = 253;  // Keys of an inner page.

using Row = std::array<std::int64_t, 5>;  // The columns of the widest table.

enum class TableId : std::uint32_t { Customers, Orders };
inline constexpr std::array Tables{TableId::Customers, TableId::Orders};

struct TableInfo {
  std::string_view name;
  std::uint32_t columns;
  std::uint32_t leafCapacity;
  std::array<std::string_view, 5> columnNames;
};
inline constexpr std::array<TableInfo, 2> TableInfos{{
    {"customers", 2, 254, {"id", "region"}},
    {"orders", 5, 101, {"id", "customer_id", "day", "amount_cents", "status"}},
}};
constexpr std::size_t index(TableId t) { return static_cast<std::size_t>(t); }
constexpr const TableInfo& info(TableId t) { return TableInfos[index(t)]; }

template <typename T>
T load(const std::uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  if constexpr (std::endian::native == std::endian::big) {
    v = 0;
    for (std::size_t i = sizeof v; i-- > 0;) v = static_cast<T>(v << 8 | p[i]);
  }
  return v;
}

template <typename T>
void store(std::uint8_t* p, T v) {
  if constexpr (std::endian::native == std::endian::big) {
    for (std::size_t i = 0; i < sizeof v; i++) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
  } else {
    std::memcpy(p, &v, sizeof v);
  }
}

enum class PageKind : std::uint32_t { Leaf = 1, Inner = 2 };

/// The fields that both kinds of tree pages have.
class Page {
 public:
  explicit Page(std::uint8_t* data) : d_(data) {}

  PageKind kind() const { return static_cast<PageKind>(load<std::uint32_t>(d_)); }
  std::uint32_t table() const { return load<std::uint32_t>(d_ + 4); }
  std::uint32_t count() const { return load<std::uint32_t>(d_ + 8); }
  void setCount(std::uint32_t n) { store(d_ + 8, n); }

  bool is(PageKind kind, TableId table) const { return this->kind() == kind && this->table() == static_cast<std::uint32_t>(table); }
  void init(PageKind kind, TableId table, std::uint32_t count) {
    store(d_, static_cast<std::uint32_t>(kind));
    store(d_ + 4, static_cast<std::uint32_t>(table));
    setCount(count);
  }

 protected:
  std::uint8_t* d_;
};

/// Rows in the order of their ids, which are the first column.
class Leaf : public Page {
 public:
  Leaf(std::uint8_t* data, TableId table) : Page(data), columns_(info(table).columns) {}

  std::uint32_t rowBytes() const { return 8 * columns_; }
  std::uint8_t* at(std::uint32_t i) const { return d_ + PageHeader + rowBytes() * i; }
  std::int64_t id(std::uint32_t i) const { return load<std::int64_t>(at(i)); }

  std::uint64_t next() const { return load<std::uint64_t>(d_ + 16); }
  void setNext(std::uint64_t page) { store(d_ + 16, page); }

  void read(std::uint32_t i, Row& row) const {
    for (std::uint32_t c = 0; c < columns_; c++) row[c] = load<std::int64_t>(at(i) + 8 * c);
  }
  void write(std::uint32_t i, const Row& row) { encode(at(i), row); }
  void encode(std::uint8_t* to, const Row& row) const {
    for (std::uint32_t c = 0; c < columns_; c++) store(to + 8 * c, row[c]);
  }

  /// The first row whose id is not below `id`.
  std::uint32_t lowerBound(std::int64_t id) const {
    std::uint32_t lo = 0, hi = count();
    while (lo < hi) {
      const std::uint32_t mid = (lo + hi) / 2;
      if (this->id(mid) < id) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }
  bool holds(std::uint32_t i, std::int64_t id) const { return i < count() && this->id(i) == id; }

 private:
  std::uint32_t columns_;
};

/// Child 0, then pairs of a key and the child for everything from that key on.
class Inner : public Page {
 public:
  using Page::Page;

  std::uint64_t child(std::uint32_t i) const { return load<std::uint64_t>(d_ + PageHeader + 16 * i); }
  std::int64_t key(std::uint32_t i) const { return load<std::int64_t>(pair(i)); }
  std::uint8_t* pair(std::uint32_t i) const { return d_ + PageHeader + 8 + 16 * i; }

  void setFirstChild(std::uint64_t page) { store(d_ + PageHeader, page); }
  void setPair(std::uint32_t i, std::int64_t key, std::uint64_t child) {
    store(pair(i), key);
    store(pair(i) + 8, child);
  }
  /// Makes room for a pair at `i`.
  void shift(std::uint32_t i) { std::memmove(pair(i + 1), pair(i), 16 * std::size_t{count() - i}); }
  /// Removes all pairs from `n` on.
  void shorten(std::uint32_t n) {
    std::memset(pair(n), 0, static_cast<std::size_t>(d_ + PageSize - pair(n)));
    setCount(n);
  }

  /// The child for a key: the number of keys that are not above it.
  std::uint32_t childFor(std::int64_t key) const {
    std::uint32_t lo = 0, hi = count();
    while (lo < hi) {
      const std::uint32_t mid = (lo + hi) / 2;
      if (this->key(mid) <= key) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }
};

/// Checks a tree page by itself (spec/format.md section 9).
void validatePage(std::uint8_t* data, std::uint64_t pageCount);

}  // namespace sqlb
