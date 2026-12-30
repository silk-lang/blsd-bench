// SQL scripts: tokens, and statements as they are written (spec/m3.md sections 2 and 3).
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include "page.hpp"

namespace sqlb {

enum class TokenKind {
  End, Identifier, Integer, Comma, LeftParen, RightParen, Star, Semicolon, Minus, Dot,
  Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual,
  Select, From, Where, And, Group, By, Order, Asc, Desc, Sum, Count, Join, On, Limit, Insert, Into, Values, Update, Set,
  Begin, Commit, Rollback, Explain,
};

struct Token {
  TokenKind kind = TokenKind::End;
  std::size_t at = 0;
  std::string_view text;
  std::uint64_t magnitude = 0;  // Of an integer, up to 2^63.
};

std::vector<Token> tokenize(std::string_view sql);
bool equalsIgnoringCase(std::string_view text, std::string_view lowerCase);

struct Name {
  std::string_view text;
  std::size_t at = 0;
};

struct Column {
  TableId table{};
  std::uint32_t index = 0;
  bool operator==(const Column&) const = default;
};

/// A column as written. `resolve` finds out which one it is.
struct ColumnRef {
  std::optional<Name> table;
  Name name;
  Column column;

  std::size_t at() const { return table ? table->at : name.at; }
};

/// A thing to select or to sort by.
struct Item {
  enum class Kind { Column, Sum, Count };
  Kind kind = Kind::Column;
  std::size_t at = 0;
  ColumnRef ref;  // Not for Count.
  bool descending = false;

  bool sameAggregate(const Item& other) const {
    return kind == other.kind && (kind == Kind::Count || ref.column == other.ref.column);
  }
};

enum class Comparison { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };
struct Predicate {
  ColumnRef ref;
  Comparison comparison{};
  std::int64_t value = 0;
};

struct Join {
  Name table;
  ColumnRef left, right;
};
struct Limit {
  std::int64_t count;
  std::size_t at;
};

struct Select {
  bool explain = false;
  std::vector<Item> items;
  Name from;
  TableId table{};  // What `from` is, once resolved.
  std::optional<Join> join;
  std::vector<Predicate> where;
  std::vector<ColumnRef> groupBy;
  std::vector<Item> orderBy;
  std::optional<Limit> limit;
};

struct Insert {
  struct Tuple {
    std::size_t at;
    std::vector<std::int64_t> values;
  };
  Name table;
  std::vector<Tuple> tuples;
};

struct Update {
  struct Assignment {
    Name column;
    std::int64_t value;
  };
  Name table;
  std::vector<Assignment> assignments;
  std::vector<Predicate> where;
};

enum class TransactionCommand { Begin, Commit, Rollback };

struct Statement {
  std::size_t at;
  std::variant<Select, Insert, Update, TransactionCommand> body;
};

/// The statements refer to the text, which has to stay.
std::vector<Statement> parseScript(std::string_view sql);

}  // namespace sqlb
