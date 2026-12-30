// sqlb, the C++ port of sqlbench (spec/m2.md section 1, spec/m3.md section 1, spec/m4.md section 2).
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <span>

#include "csv.hpp"
#include "engine.hpp"
#include "text.hpp"

namespace sqlb {
namespace {

using Args = std::span<const std::string_view>;
using Clock = std::chrono::steady_clock;

constexpr std::string_view Usage =
    "usage: sqlb [--stats] load DB CUSTOMERS_CSV ORDERS_CSV | append DB TABLE CSV | query DB SQL | "
    "get DB TABLE KEY | range DB TABLE LO HI | check DB | trace DB TRACE [LATFILE]";

/// Arguments that make no sense.
struct UsageError {};

std::optional<TableId> tableNamed(std::string_view name) {
  for (TableId table : Tables)
    if (info(table).name == name) return table;
  return std::nullopt;
}

template <typename T>
T orUsage(std::optional<T> value) {
  if (!value) throw UsageError{};
  return *value;
}

void finishOutput(Output& out) {
  if (!out.flush() || std::fflush(stdout) != 0) throw ioError("cannot write stdout");
}

/// Runs something that prints. What came before an error is printed too.
template <typename Print>
void print(Print body) {
  Output out(stdout);
  try {
    body(out);
  } catch (...) {
    out.flush();
    throw;
  }
  finishOutput(out);
}

// ---------------------------------------------------------------- commands

void load(Pager& pager, Args args) {
  insertCsv(pager, TableId::Customers, std::string(args[1]));
  insertCsv(pager, TableId::Orders, std::string(args[2]));
  pager.flush();
}

Error badOperation(std::uint64_t line) { return {2, concat("trace at line ", line, ": bad op")}; }

void runQuery(Session& session, std::string_view sql, Output& out) {
  auto script = parseScript(sql.substr(0, sql.find('\0')));
  session.run(script, out);
}

void runOperation(Session& session, std::string_view line, std::uint64_t number, Output& out) {
  if (line.starts_with("Q ")) {
    try {
      runQuery(session, line.substr(2), out);
    } catch (const Error& e) {
      if (e.code() == 1) throw Error(1, concat("trace at line ", number, ": ", e.what()));
      throw;
    }
    return;
  }
  std::array<std::string_view, 4> fields;
  std::size_t n = 0;
  for (std::string_view rest = line;; n++) {
    if (n == fields.size()) throw badOperation(number);
    const std::size_t space = rest.find(' ');
    fields[n] = rest.substr(0, space);
    if (space == rest.npos) break;
    rest.remove_prefix(space + 1);
  }
  const bool isLookup = n == 2 && fields[0] == "L", isRange = n == 3 && fields[0] == "R";
  if (!isLookup && !isRange) throw badOperation(number);
  const auto table = tableNamed(fields[1]);
  const auto lo = parseInt(fields[2]), hi = isRange ? parseInt(fields[3]) : lo;
  if (!table || !lo || !hi) throw badOperation(number);
  if (isLookup) session.lookup(*table, *lo, out);
  else session.range(*table, *lo, *hi, out);
}

void writeLatencies(const std::string& path, const std::vector<std::int64_t>& latencies) {
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (!file) throw ioError("cannot open ", path);
  Output out(file);
  for (std::int64_t ns : latencies) out.line(&ns, 1);
  const bool isWritten = out.flush();
  if (std::fclose(file) != 0 || !isWritten) throw ioError("cannot write ", path);
}

std::int64_t nanoseconds(Clock::duration d) { return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count(); }

void trace(Pager& pager, const std::string& operations, std::optional<std::string> latencyFile) {
  Session session(pager);
  Output out;
  std::vector<std::int64_t> latencies;
  std::uint64_t digest = 0xcbf29ce484222325, rows = 0, count = 0;
  const auto start = Clock::now();
  auto previous = start;
  for (std::string_view rest = operations; !rest.empty();) {
    const std::size_t end = rest.find('\n');
    runOperation(session, rest.substr(0, end), ++count, out);
    rest.remove_prefix(end + 1);
    for (char c : out.view()) {
      digest = (digest ^ static_cast<unsigned char>(c)) * 0x100000001b3;
      rows += c == '\n';
    }
    out.clear();
    if (latencyFile) {
      const auto now = Clock::now();
      latencies.push_back(nanoseconds(now - previous));
      previous = now;
    }
  }
  const auto time = Clock::now() - start;
  if (latencyFile) writeLatencies(*latencyFile, latencies);
  std::array<char, 16> hex;
  const auto digits = static_cast<std::size_t>(std::to_chars(hex.data(), hex.data() + hex.size(), digest, 16).ptr - hex.data());
  const std::string padded = std::string(16 - digits, '0') + std::string(hex.data(), digits);
  std::fputs(concat("digest ", padded, " rows ", rows, " ops ", count, "\n").c_str(), stdout);
  std::fputs(concat("batch_ns ", nanoseconds(time), "\n").c_str(), stderr);
}

/// Opens the database, does the work, closes it and prints the counters if asked to.
template <typename Work>
void withPager(std::string_view path, Pager::Mode mode, bool showStats, Work work) {
  Pager pager{std::string(path), mode};
  work(pager);
  pager.close();
  if (std::fflush(stdout) != 0) throw ioError("cannot write stdout");
  if (showStats) pager.stats.print(stderr);
}

void run(Args args) {
  const bool showStats = !args.empty() && args[0] == "--stats";
  if (showStats) args = args.subspan(1);
  if (args.size() < 2) throw UsageError{};
  const std::string_view command = args[0], database = args[1];
  args = args.subspan(1);  // The database and what follows.
  const auto with = [&](Pager::Mode mode, auto work) { withPager(database, mode, showStats, work); };
  using enum Pager::Mode;

  if (command == "load" && args.size() == 3) {
    with(Create, [&](Pager& p) { load(p, args); });
  } else if (command == "append" && args.size() == 3) {
    const TableId table = orUsage(tableNamed(args[1]));
    with(Write, [&](Pager& p) {
      insertCsv(p, table, std::string(args[2]));
      p.flush();
    });
  } else if (command == "query" && args.size() == 2) {
    auto script = parseScript(args[1]);
    with(Write, [&](Pager& p) { print([&](Output& out) { Session(p).run(script, out); }); });
  } else if (command == "get" && args.size() == 3) {
    const TableId table = orUsage(tableNamed(args[1]));
    const std::int64_t key = orUsage(parseInt(args[2]));
    with(Read, [&](Pager& p) { print([&](Output& out) { Session(p).lookup(table, key, out); }); });
  } else if (command == "range" && args.size() == 4) {
    const TableId table = orUsage(tableNamed(args[1]));
    const std::int64_t lo = orUsage(parseInt(args[2])), hi = orUsage(parseInt(args[3]));
    with(Read, [&](Pager& p) { print([&](Output& out) { Session(p).range(table, lo, hi, out); }); });
  } else if (command == "check" && args.size() == 1) {
    with(Read, checkFile);
  } else if (command == "trace" && (args.size() == 2 || args.size() == 3)) {
    const std::string operations = readFile(std::string(args[1]));
    if (!operations.empty() && operations.back() != '\n') throw badOperation(1);
    with(Write, [&](Pager& p) { trace(p, operations, args.size() == 3 ? std::optional(std::string(args[2])) : std::nullopt); });
  } else {
    throw UsageError{};
  }
}

int fail(int code, std::string_view message) {
  std::fflush(stdout);
  std::fputs(concat("error: ", message, "\n").c_str(), stderr);
  return code;
}

}  // namespace
}  // namespace sqlb

int main(int argc, char** argv) {
  const std::vector<std::string_view> args(argv + std::min(argc, 1), argv + argc);
  try {
    sqlb::run(args);
  } catch (const sqlb::UsageError&) {
    return sqlb::fail(2, sqlb::Usage);
  } catch (const sqlb::Error& e) {
    return sqlb::fail(e.code(), e.what());
  }
  return 0;
}
