#include "btree.hpp"

#include <algorithm>

#include "text.hpp"

namespace sqlb {

Frame& BTree::descend(std::int64_t key, Path* path) const {
  const TableTree& tree = pager_.tree(table_);
  std::uint64_t page = tree.root;
  for (std::uint32_t level = 1; level < tree.depth; level++) {
    Frame& f = pager_.fetch(page, table_, PageKind::Inner);
    const Inner inner(f.data);
    const std::uint32_t child = inner.childFor(key);
    if (path) (*path)[level - 1] = {&f, child};
    page = inner.child(child);
  }
  return pager_.fetch(page, table_, PageKind::Leaf);
}

bool BTree::find(std::int64_t key, Row* row) const {
  if (pager_.tree(table_).root == 0) return false;
  const Leaf leaf(leafFor(key).data, table_);
  const std::uint32_t i = leaf.lowerBound(key);
  if (!leaf.holds(i, key)) return false;
  if (row) leaf.read(i, *row);
  return true;
}

void BTree::update(const Row& row) {
  Frame& f = leafFor(row[0]);
  Leaf leaf(f.data, table_);
  const std::uint32_t i = leaf.lowerBound(row[0]);
  if (!leaf.holds(i, row[0])) throw formatError("updated key ", row[0], " not found");
  leaf.write(i, row);
  f.dirty = true;
}

bool BTree::insert(const Row& row) {
  TableTree& tree = pager_.tree(table_);
  if (tree.root == 0) {
    Frame& f = pager_.allocate();
    Leaf leaf(f.data, table_);
    leaf.init(PageKind::Leaf, table_, 1);
    leaf.write(0, row);
    tree = {.root = f.page, .rows = 1, .first = f.page, .depth = 1};
    return true;
  }

  Path path;
  Frame& f = descend(row[0], &path);
  Leaf leaf(f.data, table_);
  const std::uint32_t n = leaf.count(), i = leaf.lowerBound(row[0]), rowb = leaf.rowBytes();
  if (leaf.holds(i, row[0])) return false;
  f.dirty = true;
  if (n < info(table_).leafCapacity) {
    std::memmove(leaf.at(i + 1), leaf.at(i), std::size_t{rowb} * (n - i));
    leaf.write(i, row);
    leaf.setCount(n + 1);
    tree.rows++;
    return true;
  }

  // A full leaf becomes two. The left one keeps the first half of all rows with the new one.
  std::array<std::uint8_t, PageSize> all;
  std::memcpy(all.data(), leaf.at(0), std::size_t{rowb} * i);
  leaf.encode(all.data() + rowb * i, row);
  std::memcpy(all.data() + rowb * (i + 1), leaf.at(i), std::size_t{rowb} * (n - i));
  const std::uint32_t half = (n + 1) / 2, rest = n + 1 - half;
  std::memcpy(leaf.at(0), all.data(), std::size_t{rowb} * half);
  std::memset(leaf.at(half), 0, static_cast<std::size_t>(f.data + PageSize - leaf.at(half)));
  leaf.setCount(half);

  Frame& g = pager_.allocate();
  Leaf right(g.data, table_);
  right.init(PageKind::Leaf, table_, rest);
  std::memcpy(right.at(0), all.data() + rowb * half, std::size_t{rowb} * rest);
  right.setNext(leaf.next());
  leaf.setNext(g.page);
  pager_.stats.leafSplits++;
  insertIntoParents(path, right.id(0), f.page, g.page);
  tree.rows++;
  return true;
}

/// Tells the pages above that `left` got split and that keys from `key` on are in `right`.
void BTree::insertIntoParents(const Path& path, std::int64_t key, std::uint64_t left, std::uint64_t right) {
  TableTree& tree = pager_.tree(table_);
  for (std::uint32_t level = tree.depth - 1; level-- > 0;) {
    Frame& f = *path[level].frame;
    const std::uint32_t at = path[level].child;
    Inner inner(f.data);
    const std::uint32_t n = inner.count();
    f.dirty = true;
    if (n < InnerCapacity) {
      inner.shift(at);
      inner.setPair(at, key, right);
      inner.setCount(n + 1);
      return;
    }

    // All pairs with the new one. The one in the middle goes up, except for its child.
    std::array<std::uint8_t, 16 * (InnerCapacity + 1)> all;
    const auto pair = [&](std::uint32_t i) { return all.data() + 16 * i; };
    std::memcpy(pair(0), inner.pair(0), std::size_t{16} * at);
    store(pair(at), key);
    store(pair(at) + 8, right);
    std::memcpy(pair(at + 1), inner.pair(at), std::size_t{16} * (n - at));
    const std::uint32_t middle = (InnerCapacity + 1) / 2;
    std::memcpy(inner.pair(0), pair(0), std::size_t{16} * middle);
    inner.shorten(middle);

    Frame& g = pager_.allocate();
    Inner other(g.data);
    other.init(PageKind::Inner, table_, InnerCapacity - middle);
    other.setFirstChild(load<std::uint64_t>(pair(middle) + 8));
    std::memcpy(other.pair(0), pair(middle + 1), std::size_t{16} * (InnerCapacity - middle));
    pager_.stats.innerSplits++;
    key = load<std::int64_t>(pair(middle));
    left = f.page;
    right = g.page;
  }

  Frame& f = pager_.allocate();
  Inner root(f.data);
  root.init(PageKind::Inner, table_, 1);
  root.setFirstChild(left);
  root.setPair(0, key, right);
  tree.root = f.page;
  tree.depth++;
  pager_.stats.rootSplits++;
}

/// Goes to the first leaf. False if there is none.
bool Cursor::start() {
  isStarted_ = true;
  const TableTree& tree = pager_->tree(table_);
  if (tree.root == 0 || (!isScan_ && lo_ > hi_)) return false;
  if (isScan_) {
    visited_.resize(pager_->pageCount());
    visited_[tree.first] = true;
    enter(pager_->fetch(tree.first, table_, PageKind::Leaf));
  } else {
    enter(BTree(*pager_, table_).leafFor(lo_));
    at_ = leaf_.lowerBound(lo_);
  }
  return true;
}

/// Goes to the leaf after this one. False at the end of the chain.
bool Cursor::enterNext() {
  const std::uint64_t page = leaf_.next();
  if (page == 0) {
    if (isScan_ && seen_ != pager_->tree(table_).rows) throw formatError("row count mismatch");
    return false;
  }
  if (isScan_ ? visited_[page] : ++hops_ >= pager_->pageCount()) throw formatError("leaf chain cycle");
  if (isScan_) visited_[page] = true;
  enter(pager_->fetch(page, table_, PageKind::Leaf));
  return true;
}

bool Cursor::next(Row& row) {
  if (isDone_) return false;
  isDone_ = !isStarted_ && !start();
  while (!isDone_ && at_ == count_) isDone_ = !enterNext();
  if (isDone_) return false;
  const std::int64_t id = leaf_.id(at_);
  if (isScan_) {
    if (seen_ > 0 && id <= previous_) throw formatError("ids not increasing");
    previous_ = id;
    seen_++;
  } else if (id > hi_) {
    isDone_ = true;
    return false;
  }
  leaf_.read(at_++, row);
  pager_->stats.rowsVisited++;
  return true;
}

}  // namespace sqlb
