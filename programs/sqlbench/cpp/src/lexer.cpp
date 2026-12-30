#include <limits>
#include <utility>

#include "sql.hpp"
#include "text.hpp"

namespace sqlb {
namespace {

using enum TokenKind;

constexpr std::pair<std::string_view, TokenKind> Keywords[] = {
    {"select", Select}, {"from", From},     {"where", Where},   {"and", And},           {"group", Group},     {"by", By},
    {"order", Order},   {"asc", Asc},       {"desc", Desc},     {"sum", Sum},           {"count", Count},     {"join", Join},
    {"on", On},         {"limit", Limit},   {"insert", Insert}, {"into", Into},         {"values", Values},   {"update", Update},
    {"set", Set},       {"begin", Begin},   {"commit", Commit}, {"rollback", Rollback}, {"explain", Explain},
};

constexpr std::pair<std::string_view, TokenKind> Symbols[] = {
    // Longer ones first.
    {"!=", NotEqual}, {"<>", NotEqual}, {"<=", LessEqual}, {">=", GreaterEqual}, {"<", Less},       {">", Greater}, {"=", Equal},
    {",", Comma},     {"(", LeftParen}, {")", RightParen}, {"*", Star},          {";", Semicolon},  {"-", Minus},   {".", Dot},
};

constexpr char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
constexpr bool isDigit(char c) { return c >= '0' && c <= '9'; }
constexpr bool isWord(char c) { return (lower(c) >= 'a' && lower(c) <= 'z') || c == '_'; }
constexpr bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/// The length of the start of `s` whose characters all pass the test.
template <typename Test>
std::size_t run(std::string_view s, Test test) {
  std::size_t n = 0;
  while (n < s.size() && test(s[n])) n++;
  return n;
}

TokenKind wordKind(std::string_view word) {
  for (const auto& [text, kind] : Keywords)
    if (equalsIgnoringCase(word, text)) return kind;
  return Identifier;
}

std::uint64_t magnitude(std::string_view digits, std::size_t at) {
  constexpr std::uint64_t Most = std::uint64_t{std::numeric_limits<std::int64_t>::max()} + 1;
  std::uint64_t v = 0;
  for (char c : digits) {
    const auto digit = static_cast<std::uint64_t>(c - '0');
    if (v > (Most - digit) / 10) throw queryError("range", at, "integer literal too large");
    v = v * 10 + digit;
  }
  return v;
}

Token next(std::string_view sql, std::size_t at) {
  const std::string_view rest = sql.substr(at);
  if (rest.empty()) return {End, at, {}};
  if (isWord(rest[0])) {
    const auto word = rest.substr(0, run(rest, [](char c) { return isWord(c) || isDigit(c); }));
    return {wordKind(word), at, word};
  }
  if (isDigit(rest[0])) {
    const auto digits = rest.substr(0, run(rest, isDigit));
    return {Integer, at, digits, magnitude(digits, at)};
  }
  for (const auto& [text, kind] : Symbols)
    if (rest.starts_with(text)) return {kind, at, text};
  throw queryError("lex", at, "unexpected character");
}

}  // namespace

bool equalsIgnoringCase(std::string_view text, std::string_view lowerCase) {
  if (text.size() != lowerCase.size()) return false;
  for (std::size_t i = 0; i < text.size(); i++)
    if (lower(text[i]) != lowerCase[i]) return false;
  return true;
}

std::vector<Token> tokenize(std::string_view sql) {
  std::vector<Token> tokens;
  std::size_t at = 0;
  do {
    at += run(sql.substr(at), isSpace);
    tokens.push_back(next(sql, at));
    at += tokens.back().text.size();
  } while (tokens.back().kind != End);
  return tokens;
}

}  // namespace sqlb
