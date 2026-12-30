// Recursive descent. The whole script gets parsed before anything runs.
#include <limits>
#include <utility>

#include "sql.hpp"
#include "text.hpp"

namespace sqlb {
namespace {

constexpr std::uint64_t MaxInt = std::numeric_limits<std::int64_t>::max();

class Parser {
 public:
  explicit Parser(std::string_view sql) : tokens_(tokenize(sql)) {}

  std::vector<Statement> script() {
    std::vector<Statement> all;
    do all.push_back(statement());
    while (accept(TokenKind::Semicolon) && peek().kind != TokenKind::End);
    expect(TokenKind::End);
    return all;
  }

 private:
  const Token& peek() const { return tokens_[at_]; }
  [[noreturn]] void unexpected() const { throw queryError("syntax", peek().at, "unexpected token"); }

  bool accept(TokenKind kind) {
    if (peek().kind != kind) return false;
    at_++;
    return true;
  }
  const Token& expect(TokenKind kind) {
    if (peek().kind != kind) unexpected();
    return kind == TokenKind::End ? tokens_[at_] : tokens_[at_++];
  }

  Name name() {
    const Token& t = expect(TokenKind::Identifier);
    return {t.text, t.at};
  }

  ColumnRef columnRef() {
    Name first = name();
    if (!accept(TokenKind::Dot)) return {std::nullopt, first, {}};
    return {first, name(), {}};
  }

  std::int64_t literal() {
    const bool isNegative = accept(TokenKind::Minus);
    const Token& t = expect(TokenKind::Integer);
    if (!isNegative && t.magnitude > MaxInt) throw queryError("range", t.at, "integer literal out of range");
    return static_cast<std::int64_t>(isNegative ? 0 - t.magnitude : t.magnitude);
  }

  /// One or more things with commas between them.
  template <typename Parse>
  auto list(Parse parse) {
    std::vector<decltype(parse())> all;
    do all.push_back(parse());
    while (accept(TokenKind::Comma));
    return all;
  }

  Item item() {
    Item it;
    it.at = peek().at;
    if (accept(TokenKind::Sum)) {
      it.kind = Item::Kind::Sum;
      expect(TokenKind::LeftParen);
      it.ref = columnRef();
      expect(TokenKind::RightParen);
    } else if (accept(TokenKind::Count)) {
      it.kind = Item::Kind::Count;
      expect(TokenKind::LeftParen);
      expect(TokenKind::Star);
      expect(TokenKind::RightParen);
    } else {
      it.ref = columnRef();
    }
    return it;
  }

  Item sortItem() {
    Item it = item();
    if (accept(TokenKind::Desc)) it.descending = true;
    else accept(TokenKind::Asc);
    return it;
  }

  Comparison comparison() {
    static constexpr std::pair<TokenKind, Comparison> All[] = {
        {TokenKind::Equal, Comparison::Equal},     {TokenKind::NotEqual, Comparison::NotEqual},
        {TokenKind::Less, Comparison::Less},       {TokenKind::LessEqual, Comparison::LessEqual},
        {TokenKind::Greater, Comparison::Greater}, {TokenKind::GreaterEqual, Comparison::GreaterEqual},
    };
    for (const auto& [token, comparison] : All)
      if (accept(token)) return comparison;
    unexpected();
  }

  std::vector<Predicate> predicates() {
    std::vector<Predicate> all;
    if (!accept(TokenKind::Where)) return all;
    do {
      Predicate p;
      p.ref = columnRef();
      p.comparison = comparison();
      p.value = literal();
      all.push_back(p);
    } while (accept(TokenKind::And));
    return all;
  }

  Select select() {
    Select s;
    s.items = list([&] { return item(); });
    expect(TokenKind::From);
    s.from = name();
    if (accept(TokenKind::Join)) {
      Join& j = s.join.emplace();
      j.table = name();
      expect(TokenKind::On);
      j.left = columnRef();
      expect(TokenKind::Equal);
      j.right = columnRef();
    }
    s.where = predicates();
    if (accept(TokenKind::Group)) {
      expect(TokenKind::By);
      s.groupBy = list([&] { return columnRef(); });
    }
    if (accept(TokenKind::Order)) {
      expect(TokenKind::By);
      s.orderBy = list([&] { return sortItem(); });
    }
    const std::size_t at = peek().at;
    if (accept(TokenKind::Limit)) {
      const Token& t = expect(TokenKind::Integer);
      if (t.magnitude > MaxInt) throw queryError("range", t.at, "LIMIT out of range");
      s.limit = {static_cast<std::int64_t>(t.magnitude), at};
    }
    return s;
  }

  Insert insert() {
    Insert s;
    expect(TokenKind::Into);
    s.table = name();
    expect(TokenKind::Values);
    s.tuples = list([&] {
      Insert::Tuple t{peek().at, {}};
      expect(TokenKind::LeftParen);
      t.values = list([&] { return literal(); });
      expect(TokenKind::RightParen);
      return t;
    });
    return s;
  }

  Update update() {
    Update s;
    s.table = name();
    expect(TokenKind::Set);
    s.assignments = list([&] {
      const Name column = name();
      expect(TokenKind::Equal);
      return Update::Assignment{column, literal()};
    });
    s.where = predicates();
    return s;
  }

  Statement statement() {
    const std::size_t at = peek().at;
    if (accept(TokenKind::Select)) return {at, select()};
    if (accept(TokenKind::Insert)) return {at, insert()};
    if (accept(TokenKind::Update)) return {at, update()};
    if (accept(TokenKind::Begin)) return {at, TransactionCommand::Begin};
    if (accept(TokenKind::Commit)) return {at, TransactionCommand::Commit};
    if (accept(TokenKind::Rollback)) return {at, TransactionCommand::Rollback};
    if (!accept(TokenKind::Explain)) unexpected();
    const std::size_t inner = expect(TokenKind::Select).at;
    Select s = select();
    s.explain = true;
    return {inner, std::move(s)};
  }

  std::vector<Token> tokens_;
  std::size_t at_ = 0;
};

}  // namespace

std::vector<Statement> parseScript(std::string_view sql) { return Parser(sql).script(); }

}  // namespace sqlb
