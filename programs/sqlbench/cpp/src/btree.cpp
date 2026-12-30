#include "btree.hpp"

#include <algorithm>

#include "text.hpp"

namespace sqlb {

Frame& BTree::descend(std::int64_t key, Path* path) const {
  const TableTree& tree = pager_.tree(table_);
  std::uint64_t page = tree.root;
  for (std::uint32_t level = 1; level < tree.depth; level++) {
    Frame& f = pager_.fetch(page, table_, PageKind::Inner);
    const Inner inner(f.data.get());
    const std::uint32_t child = inner.childFor(key);
    if (path) (*path)[level - 1] = {&f, child};
    page = inner.child(child);
  }
  return pager_.fetch(page, table_, PageKind::Leaf);
}

bool BTree::find(std::int64_t key, Row* row) const {
  if (pager_.tree(table_).root == 0) return false;
  const Leaf leaf(leafFor(key).data.get(), table_);
  const std::uint32_t i = leaf.lowerBound(key);
  if (!leaf.holds(i, key)) return false;
  if (row) leaf.read(i, *row);
  return true;
}

void BTree::update(const Row& row) {
  Frame& f = leafFor(row[0]);
  Leaf leaf(f.data.get(), table_);
  const std::uint32_t i = leaf.lowerBound(row[0]);
  if (!leaf.holds(i, row[0])) throw formatError("updated key ", row[0], " not found");
  leaf.write(i, row);
  f.dirty = true;
}

bool BTree::insert(const Row& row) {
  TableTree& tree = pager_.tree(table_);
  if (tree.root == 0) {
    Frame& f = pager_.allocate();
    Leaf leaf(f.data.get(), table_);
    leaf.init(PageKind::Leaf, table_, 1);
    leaf.write(0, row);
    tree = {.root = f.page, .rows = 1, .first = f.page, .depth = 1};
    return true;
  }

  Path path;
  Frame& f = descend(row[0], &path);
  Leaf leaf(f.data.get(), table_);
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
  std::memset(leaf.at(half), 0, static_cast<std::size_t>(f.data.get() + PageSize - leaf.at(half)));
  leaf.setCount(half);

  Frame& g = pager_.allocate();
  Leaf right(g.data.get(), table_);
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
  struct Pair {
    std::int64_t key;
    std::uint64_t child;
  };
  TableTree& tree = pager_.tree(table_);
  for (std::uint32_t level = tree.depth - 1; level-- > 0;) {
    Frame& f = *path[level].frame;
    const std::uint32_t at = path[level].child;
    Inner inner(f.data.get());
    const std::uint32_t n = inner.count();
    f.dirty = true;
    if (n < InnerCapacity) {
      inner.shift(at);
      inner.setPair(at, key, right);
      inner.setCount(n + 1);
      return;
    }

    std::array<Pair, InnerCapacity + 1> pairs;
    for (std::uint32_t i = 0; i < n; i++) pairs[i < at ? i : i + 1] = {inner.key(i), inner.child(i + 1)};
    pairs[at] = {key, right};
    const std::uint32_t middle = (InnerCapacity + 1) / 2;
    const std::uint64_t first = inner.child(0);
    inner.clear();
    inner.setCount(middle);
    inner.setFirstChild(first);
    for (std::uint32_t i = 0; i < middle; i++) inner.setPair(i, pairs[i].key, pairs[i].child);

    Frame& g = pager_.allocate();
    Inner other(g.data.get());
    other.init(PageKind::Inner, table_, InnerCapacity - middle);
    other.setFirstChild(pairs[middle].child);
    for (std::uint32_t i = middle + 1; i <= InnerCapacity; i++) other.setPair(i - middle - 1, pairs[i].key, pairs[i].child);
    pager_.stats.innerSplits++;
    key = pairs[middle].key;
    left = f.page;
    right = g.page;
  }

  Frame& f = pager_.allocate();
  Inner root(f.data.get());
  root.init(PageKind::Inner, table_, 1);
  root.setFirstChild(left);
  root.setPair(0, key, right);
  tree.root = f.page;
  tree.depth++;
  pager_.stats.rootSplits++;
}

bool RangeCursor::next(Row& row) {
  if (state_ == State::Done) return false;
  if (state_ == State::New) {
    state_ = State::Done;
    if (lo_ > hi_ || pager_.tree(table_).root == 0) return false;
    enter(BTree(pager_, table_).leafFor(lo_));
    at_ = leaf_.lowerBound(lo_);
  }
  while (at_ == count_) {
    const std::uint64_t page = leaf_.next();
    state_ = State::Done;
    if (page == 0) return false;
    if (++hops_ >= pager_.pageCount()) throw formatError("leaf chain cycle");
    enter(pager_.fetch(page, table_, PageKind::Leaf));
    at_ = 0;
  }
  if (leaf_.id(at_) > hi_) {
    state_ = State::Done;
    return false;
  }
  leaf_.read(at_++, row);
  pager_.stats.rowsVisited++;
  return true;
}

bool ScanCursor::next(Row& row) {
  while (at_ == count_) {
    if (next_ == 0) {
      if (seen_ != pager_.tree(table_).rows) throw formatError("row count mismatch");
      return false;
    }
    if (visited_[next_]) throw formatError("leaf chain cycle");
    visited_[next_] = true;
    leaf_ = Leaf(pager_.fetch(next_, table_, PageKind::Leaf).data.get(), table_);
    count_ = leaf_.count();
    at_ = 0;
    next_ = leaf_.next();
  }
  const std::int64_t id = leaf_.id(at_);
  if (seen_ > 0 && id <= previous_) throw formatError("ids not increasing");
  previous_ = id;
  leaf_.read(at_++, row);
  seen_++;
  pager_.stats.rowsVisited++;
  return true;
}

}  // namespace sqlb
