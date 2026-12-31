#include "pager.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <utility>

#include "int_map.hpp"
#include "text.hpp"

namespace sqlb {
namespace {

constexpr std::string_view Magic = "SQLBENCH";

enum class ReadResult { Ok, Truncated, Failed };

ReadResult readPage(int fd, std::uint64_t page, std::uint8_t* to) {
  std::size_t got = 0;
  while (got < PageSize) {
    const ssize_t n = ::pread(fd, to + got, PageSize - got, static_cast<off_t>(page * PageSize + got));
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) return ReadResult::Failed;
    if (n == 0) return ReadResult::Truncated;
    got += static_cast<std::size_t>(n);
  }
  return ReadResult::Ok;
}

}  // namespace

void validatePage(std::uint8_t* data, std::uint64_t pageCount) {
  const Page page(data);
  const std::uint32_t n = page.count();
  if (page.table() >= Tables.size()) throw formatError("bad table id");
  if (page.kind() == PageKind::Leaf) {
    const auto table = static_cast<TableId>(page.table());
    const Leaf leaf(data, table);
    if (n < 1 || n > info(table).leafCapacity) throw formatError("bad leaf row count");
    if (leaf.next() >= pageCount) throw formatError("bad next pointer");
    for (std::uint32_t i = 1; i < n; i++)
      if (leaf.id(i) <= leaf.id(i - 1)) throw formatError("keys out of order");
    return;
  }
  if (page.kind() != PageKind::Inner) throw formatError("bad page kind");
  const Inner inner(data);
  if (n < 1 || n > InnerCapacity) throw formatError("bad key count");
  for (std::uint32_t i = 0; i <= n; i++)
    if (inner.child(i) < 1 || inner.child(i) >= pageCount) throw formatError("bad child pointer");
  for (std::uint32_t i = 1; i < n; i++)
    if (inner.key(i) <= inner.key(i - 1)) throw formatError("keys out of order");
}

void Stats::print(std::FILE* to) const {
  const std::string line =
      concat("stats page_reads=", pageReads, " cache_hits=", cacheHits, " page_writes=", pageWrites, " page_allocs=", pageAllocs,
             " leaf_splits=", leafSplits, " internal_splits=", innerSplits, " root_splits=", rootSplits,
             " rows_visited=", rowsVisited, "\n");
  std::fputs(line.c_str(), to);
}

Pager::Pager(const std::string& path, Mode mode)
    : memory_(std::make_unique_for_overwrite<std::uint8_t[]>(CacheFrames * PageSize)), slots_(SlotCount, None) {
  frames_.reserve(CacheFrames);
  if (mode == Mode::Create) {
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd_ < 0) throw ioError("cannot create ", path);
    return;
  }
  fd_ = ::open(path.c_str(), mode == Mode::Write ? O_RDWR : O_RDONLY);
  if (fd_ < 0) throw ioError("cannot open ", path);
  try {
    readHeader(path);
  } catch (...) {
    ::close(fd_);
    throw;
  }
}

Pager::~Pager() {
  if (fd_ >= 0) ::close(fd_);
}

void Pager::close() {
  if (::close(std::exchange(fd_, -1)) != 0) throw ioError("cannot close database");
}

void Pager::readHeader(const std::string& path) {
  std::array<std::uint8_t, PageSize> page;
  const std::uint8_t* h = page.data();
  stats.pageReads = 1;
  switch (readPage(fd_, 0, page.data())) {
    case ReadResult::Failed: throw ioError("cannot read ", path);
    case ReadResult::Truncated: throw formatError("truncated header page");
    case ReadResult::Ok: break;
  }
  if (std::memcmp(h, Magic.data(), Magic.size()) != 0) throw formatError("bad magic");
  if (load<std::uint32_t>(h + 8) != FormatVersion) throw formatError("unsupported version");
  if (load<std::uint32_t>(h + 12) != PageSize || load<std::uint32_t>(h + 24) != Tables.size())
    throw formatError("bad page size or table count");
  struct stat st{};
  if (::fstat(fd_, &st) != 0) throw ioError("cannot stat ", path);
  const auto size = static_cast<std::uint64_t>(st.st_size);
  pageCount_ = load<std::uint64_t>(h + 16);
  if (pageCount_ == 0 || size % PageSize != 0 || size / PageSize != pageCount_)
    throw formatError("file size does not match page count");
  for (TableId table : Tables) {
    const std::uint8_t* d = h + 32 + 32 * index(table);
    TableTree& t = tree(table);
    t = {.root = load<std::uint64_t>(d), .rows = load<std::uint64_t>(d + 8), .first = load<std::uint64_t>(d + 24), .depth = load<std::uint32_t>(d + 20)};
    if (load<std::uint32_t>(d + 16) != info(table).columns) throw formatError("bad column count");
    if (t.root == 0) {
      if (t.rows != 0 || t.depth != 0 || t.first != 0) throw formatError("bad empty table descriptor");
    } else if (t.root >= pageCount_ || t.first < 1 || t.first >= pageCount_ || t.depth < 1 || t.depth > MaxDepth) {
      throw formatError("bad table descriptor");
    }
  }
}

void Pager::writePage(std::uint64_t page, const std::uint8_t* data) {
  std::size_t put = 0;
  while (put < PageSize) {
    const ssize_t n = ::pwrite(fd_, data + put, PageSize - put, static_cast<off_t>(page * PageSize + put));
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) throw ioError("cannot write page ", page);
    put += static_cast<std::size_t>(n);
  }
  stats.pageWrites++;
}

void Pager::readRaw(std::uint64_t page, std::uint8_t* to) const {
  switch (readPage(fd_, page, to)) {
    case ReadResult::Failed: throw ioError("cannot read page ", page);
    case ReadResult::Truncated: throw formatError("truncated page ", page);
    case ReadResult::Ok: break;
  }
}

void Pager::flush() {
  std::vector<Frame*> changed;
  for (Frame& f : frames_)
    if (f.dirty) changed.push_back(&f);
  std::ranges::sort(changed, {}, &Frame::page);
  for (Frame* f : changed) {
    f->dirty = false;
    writePage(f->page, f->data);
  }
  std::array<std::uint8_t, PageSize> page{};
  std::uint8_t* h = page.data();
  std::ranges::copy(Magic, h);
  store(h + 8, FormatVersion);
  store(h + 12, PageSize);
  store(h + 16, pageCount_);
  store(h + 24, static_cast<std::uint32_t>(Tables.size()));
  for (TableId table : Tables) {
    std::uint8_t* d = h + 32 + 32 * index(table);
    const TableTree& t = tree(table);
    store(d, t.root);
    store(d + 8, t.rows);
    store(d + 16, info(table).columns);
    store(d + 20, t.depth);
    store(d + 24, t.first);
  }
  writePage(0, h);
}

// ---------------------------------------------------------------- from pages to frames

static std::size_t homeOf(std::uint64_t page, std::size_t slots) { return mix64(page) & (slots - 1); }

std::int32_t Pager::findFrame(std::uint64_t page) const {
  for (std::size_t s = homeOf(page, SlotCount);; s = (s + 1) % SlotCount) {
    const std::int32_t f = slots_[s];
    if (f == None || frames_[static_cast<std::size_t>(f)].page == page) return f;
  }
}

void Pager::addSlot(std::uint64_t page, std::int32_t frame) {
  std::size_t s = homeOf(page, SlotCount);
  while (slots_[s] != None) s = (s + 1) % SlotCount;
  slots_[s] = frame;
}

/// Later entries move back, so that no search ends too early.
void Pager::removeSlot(std::uint64_t page) {
  const auto pageAt = [&](std::size_t s) { return frames_[static_cast<std::size_t>(slots_[s])].page; };
  std::size_t hole = homeOf(page, SlotCount);
  while (pageAt(hole) != page) hole = (hole + 1) % SlotCount;
  for (std::size_t s = (hole + 1) % SlotCount; slots_[s] != None; s = (s + 1) % SlotCount) {
    const std::size_t home = homeOf(pageAt(s), SlotCount);
    // An entry stays if its home lies behind the hole, going around the end of the table.
    const bool stays = s > hole ? home > hole && home <= s : home > hole || home <= s;
    if (stays) continue;
    slots_[hole] = slots_[s];
    hole = s;
  }
  slots_[hole] = None;
}

// ---------------------------------------------------------------- the order of use

void Pager::detach(std::int32_t frame) {
  Frame& f = frames_[static_cast<std::size_t>(frame)];
  (f.older == None ? oldest_ : frames_[static_cast<std::size_t>(f.older)].newer) = f.newer;
  (f.newer == None ? newest_ : frames_[static_cast<std::size_t>(f.newer)].older) = f.older;
  f.older = f.newer = None;
}

void Pager::makeNewest(std::int32_t frame) {
  Frame& f = frames_[static_cast<std::size_t>(frame)];
  f.older = newest_;
  f.newer = None;
  (newest_ == None ? oldest_ : frames_[static_cast<std::size_t>(newest_)].newer) = frame;
  newest_ = frame;
}

/// A frame for another page: a spare one, a new one, or that of the page not used for the longest time.
std::int32_t Pager::takeFrame() {
  if (spare_ != None) return std::exchange(spare_, None);
  if (frames_.size() < CacheFrames) {
    frames_.emplace_back().data = memory_.get() + frames_.size() * PageSize;
    return static_cast<std::int32_t>(frames_.size() - 1);
  }
  const std::int32_t frame = oldest_;
  Frame& f = frames_[static_cast<std::size_t>(frame)];
  detach(frame);
  removeSlot(f.page);
  if (std::exchange(f.dirty, false)) {
    spare_ = frame;  // Unless the page gets written.
    writePage(f.page, f.data);
    spare_ = None;
  }
  return frame;
}

Frame& Pager::fetch(std::uint64_t page, TableId table, PageKind kind) {
  std::int32_t frame = findFrame(page);
  if (frame != None) {
    stats.cacheHits++;
    if (frame != newest_) {
      detach(frame);
      makeNewest(frame);
    }
  } else {
    frame = takeFrame();
    spare_ = frame;  // Unless it turns out to be a good page.
    std::uint8_t* data = frames_[static_cast<std::size_t>(frame)].data;
    switch (readPage(fd_, page, data)) {
      case ReadResult::Failed: throw ioError("cannot read page ", page);
      case ReadResult::Truncated: throw formatError("truncated page");
      case ReadResult::Ok: break;
    }
    stats.pageReads++;
    validatePage(data, pageCount_);
    spare_ = None;
    frames_[static_cast<std::size_t>(frame)].page = page;
    addSlot(page, frame);
    makeNewest(frame);
  }
  Frame& f = frames_[static_cast<std::size_t>(frame)];
  if (!Page(f.data).is(kind, table)) throw formatError("unexpected page kind or table at page ", page);
  return f;
}

Frame& Pager::allocate() {
  const std::int32_t frame = takeFrame();
  Frame& f = frames_[static_cast<std::size_t>(frame)];
  f.page = pageCount_++;
  f.dirty = true;
  std::memset(f.data, 0, PageSize);
  addSlot(f.page, frame);
  makeNewest(frame);
  stats.pageAllocs++;
  return f;
}

}  // namespace sqlb
