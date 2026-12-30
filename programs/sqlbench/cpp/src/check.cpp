#include <cstdio>
#include <memory>
#include <optional>

#include "csv.hpp"
#include "text.hpp"

namespace sqlb {
namespace {

/// Walks a tree from its root: the limits of the keys, the depth of the leaves, and that no page comes twice.
class TreeChecker {
 public:
  explicit TreeChecker(Pager& pager) : pager_(pager), seen_(pager.pageCount()), pages_(std::make_unique_for_overwrite<std::uint8_t[]>(std::size_t{MaxDepth} * PageSize)) {}

  /// Returns the number of rows.
  std::uint64_t check(TableId table) {
    const TableTree& tree = pager_.tree(table);
    if (tree.root == 0) return 0;
    leaves_.clear();
    std::uint64_t rows = 0;
    visit(table, tree.root, 1, {}, {}, rows);
    const std::string_view name = info(table).name;
    if (tree.first != leaves_[0].page) throw formatError("first leaf of ", name, " is not the leftmost leaf");
    for (std::size_t i = 0; i < leaves_.size(); i++)
      if (leaves_[i].next != (i + 1 < leaves_.size() ? leaves_[i + 1].page : 0))
        throw formatError("leaf chain of ", name, " broken at page ", leaves_[i].page);
    if (rows != tree.rows) throw formatError("row count mismatch for ", name);
    return rows;
  }

  std::uint64_t pagesSeen() const { return pagesSeen_; }

 private:
  using Bound = std::optional<std::int64_t>;

  /// All keys below must be at least `lo` and less than `hi`.
  void visit(TableId table, std::uint64_t page, std::uint32_t level, Bound lo, Bound hi, std::uint64_t& rows) {
    if (page < 1 || page >= pager_.pageCount()) throw formatError("page pointer ", page, " out of range");
    if (seen_[page]) throw formatError("page ", page, " reached twice");
    seen_[page] = true;
    pagesSeen_++;
    std::uint8_t* data = pages_.get() + std::size_t{level - 1} * PageSize;  // Each level has its own.
    pager_.readRaw(page, data);
    validatePage(data, pager_.pageCount());

    const bool isLeaf = level == pager_.tree(table).depth;
    if (!Page(data).is(isLeaf ? PageKind::Leaf : PageKind::Inner, table)) throw formatError("unexpected page kind or table at page ", page);
    const std::uint32_t n = Page(data).count();
    const auto checkBounds = [&](std::int64_t first, std::int64_t last) {
      if ((lo && first < *lo) || (hi && last >= *hi)) throw formatError("key outside parent bounds at page ", page);
    };
    if (isLeaf) {
      const Leaf leaf(data, table);
      checkBounds(leaf.id(0), leaf.id(n - 1));
      leaves_.push_back({page, leaf.next()});
      rows += n;
      return;
    }
    const Inner inner(data);
    checkBounds(inner.key(0), inner.key(n - 1));
    for (std::uint32_t i = 0; i <= n; i++)
      visit(table, inner.child(i), level + 1, i > 0 ? inner.key(i - 1) : lo, i < n ? inner.key(i) : hi, rows);
  }

  struct LeafLink {
    std::uint64_t page, next;
  };

  Pager& pager_;
  std::vector<bool> seen_;
  std::unique_ptr<std::uint8_t[]> pages_;
  std::vector<LeafLink> leaves_;  // In the order of the tree.
  std::uint64_t pagesSeen_ = 0;
};

}  // namespace

void checkFile(Pager& pager) {
  TreeChecker checker(pager);
  const std::uint64_t customers = checker.check(TableId::Customers);
  const std::uint64_t orders = checker.check(TableId::Orders);
  const std::uint64_t others = pager.pageCount() - 1 - checker.pagesSeen();
  if (others != 0) throw formatError(others, " pages belong to no tree");
  std::fputs(concat("ok customers=", customers, " orders=", orders, " pages=", pager.pageCount(), "\n").c_str(), stdout);
}

}  // namespace sqlb
