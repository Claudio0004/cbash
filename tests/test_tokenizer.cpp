// Standalone tests for Tokenizer (no external framework required).
//
// Layout:
//   root/src/tokenizer.h
//   root/src/tokenizer.cpp
//   root/tests/test_tokenizer.cpp   <- this file
//
// Build & run (from root/):
//   g++ -std=c++17 -Wall -Wextra -o tests/test_tokenizer tests/test_tokenizer.cpp src/tokenizer.cpp
//   ./exe/test_tokenizer
//
// Exit code is 0 if all tests pass, 1 otherwise.

#include "../src/tokenizer.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Minimal test harness
// ---------------------------------------------------------------------------
static int g_checks = 0;
static int g_failures = 0;
static const char *g_currentTest = "";

#define CHECK(cond)                                                            \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(cond)) {                                                             \
      ++g_failures;                                                            \
      std::cerr << "  FAIL [" << g_currentTest << "] " << __FILE__ << ":"     \
                << __LINE__ << ": " << #cond << "\n";                          \
    }                                                                          \
  } while (0)

#define CHECK_EQ(actual, expected)                                             \
  do {                                                                         \
    ++g_checks;                                                                \
    auto _a = (actual);                                                        \
    auto _e = (expected);                                                      \
    if (!(_a == _e)) {                                                         \
      ++g_failures;                                                            \
      std::cerr << "  FAIL [" << g_currentTest << "] " << __FILE__ << ":"     \
                << __LINE__ << ": " << #actual << " == " << #expected          \
                << "\n      actual:   " << _a << "\n      expected: " << _e    \
                << "\n";                                                       \
    }                                                                          \
  } while (0)

#define CHECK_NEAR(actual, expected)                                           \
  do {                                                                         \
    ++g_checks;                                                                \
    double _a = (actual);                                                      \
    double _e = (expected);                                                    \
    if (std::fabs(_a - _e) > 1e-9 * (1.0 + std::fabs(_e))) {                   \
      ++g_failures;                                                            \
      std::cerr << "  FAIL [" << g_currentTest << "] " << __FILE__ << ":"     \
                << __LINE__ << ": " << #actual << " ~= " << #expected          \
                << "\n      actual:   " << _a << "\n      expected: " << _e    \
                << "\n";                                                       \
    }                                                                          \
  } while (0)

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
struct Tok {
  int type;
  int row;
  int col;
  std::string id;
  double num;
};

// Tokenize the entire input, including the final TOK_EOF.
static std::vector<Tok> lex(const std::string &src) {
  std::istringstream ss(src);
  Tokenizer t(ss);
  std::vector<Tok> out;
  for (int i = 0; i < 10000; ++i) { // guard against infinite loops
    int k = t.gettok();
    out.push_back({k, t.tokRow, t.tokCol, t.IdStr, t.NumVal});
    if (k == TOK_EOF) break;
  }
  return out;
}

// Just the token types.
static std::vector<int> types(const std::string &src) {
  std::vector<int> r;
  for (const Tok &t : lex(src)) r.push_back(t.type);
  return r;
}

template <typename T>
static std::ostream &operator<<(std::ostream &os, const std::vector<T> &v) {
  os << "[";
  for (size_t i = 0; i < v.size(); ++i) os << (i ? ", " : "") << v[i];
  return os << "]";
}

// ---------------------------------------------------------------------------
// EOF / empty input
// ---------------------------------------------------------------------------
static void test_empty_input() {
  auto t = lex("");
  CHECK_EQ(t.size(), (size_t)1);
  CHECK_EQ(t[0].type, (int)TOK_EOF);
  CHECK_EQ(t[0].row, 1);
  CHECK_EQ(t[0].col, 1);
}

static void test_whitespace_only() {
  auto t = lex("  \n  ");
  CHECK_EQ(t.size(), (size_t)1);
  CHECK_EQ(t[0].type, (int)TOK_EOF);
  CHECK_EQ(t[0].row, 2);
  CHECK_EQ(t[0].col, 3);
}

static void test_eof_is_sticky() {
  std::istringstream ss("x");
  Tokenizer t(ss);
  CHECK_EQ(t.gettok(), (int)TOK_ID);
  CHECK_EQ(t.gettok(), (int)TOK_EOF);
  CHECK_EQ(t.gettok(), (int)TOK_EOF);
  CHECK_EQ(t.gettok(), (int)TOK_EOF);
}

// ---------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------
static void test_integer() {
  auto t = lex("42");
  CHECK_EQ(t.size(), (size_t)2);
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 42.0);
  CHECK_EQ(t[1].type, (int)TOK_EOF);
}

static void test_zero_and_leading_zeros() {
  auto t = lex("0 007");
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 0.0);
  CHECK_EQ(t[1].type, (int)TOK_NUM);
  CHECK_NEAR(t[1].num, 7.0);
}

static void test_decimal() {
  auto t = lex("3.14 0.5 10.25");
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 3.14);
  CHECK_NEAR(t[1].num, 0.5);
  CHECK_NEAR(t[2].num, 10.25);
  CHECK_EQ(t[3].type, (int)TOK_EOF);
}

static void test_large_number() {
  auto t = lex("123456789012");
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 123456789012.0);
}

static void test_trailing_dot_not_part_of_number() {
  // "1." -> NUM(1), '.'
  auto t = lex("1.");
  CHECK_EQ(t.size(), (size_t)3);
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 1.0);
  CHECK_EQ(t[1].type, (int)'.');
  CHECK_EQ(t[1].col, 2);
  CHECK_EQ(t[2].type, (int)TOK_EOF);
}

static void test_dot_followed_by_identifier() {
  // "1.x" -> NUM(1), '.', ID(x)
  auto t = lex("1.x");
  CHECK_EQ(t.size(), (size_t)4);
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 1.0);
  CHECK_EQ(t[1].type, (int)'.');
  CHECK_EQ(t[2].type, (int)TOK_ID);
  CHECK_EQ(t[2].id, std::string("x"));
  CHECK_EQ(t[3].type, (int)TOK_EOF);
}

static void test_two_dots_in_number() {
  // "1.2.3" -> NUM(1.2), '.', NUM(3)
  auto t = lex("1.2.3");
  CHECK_EQ(t.size(), (size_t)4);
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 1.2);
  CHECK_EQ(t[0].col, 1);
  CHECK_EQ(t[1].type, (int)'.');
  CHECK_EQ(t[1].col, 4);
  CHECK_EQ(t[2].type, (int)TOK_NUM);
  CHECK_NEAR(t[2].num, 3.0);
  CHECK_EQ(t[2].col, 5);
}

static void test_leading_dot_is_not_number() {
  // ".5" -> '.', NUM(5)
  auto t = lex(".5");
  CHECK_EQ(t.size(), (size_t)3);
  CHECK_EQ(t[0].type, (int)'.');
  CHECK_EQ(t[1].type, (int)TOK_NUM);
  CHECK_NEAR(t[1].num, 5.0);
}

static void test_number_followed_by_letters() {
  // "12abc" -> NUM(12), ID(abc)
  auto t = lex("12abc");
  CHECK_EQ(t.size(), (size_t)3);
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_NEAR(t[0].num, 12.0);
  CHECK_EQ(t[1].type, (int)TOK_ID);
  CHECK_EQ(t[1].id, std::string("abc"));
  CHECK_EQ(t[1].col, 3);
}

static void test_negative_number_is_minus_then_number() {
  auto t = lex("-5");
  CHECK_EQ(t.size(), (size_t)3);
  CHECK_EQ(t[0].type, (int)'-');
  CHECK_EQ(t[1].type, (int)TOK_NUM);
  CHECK_NEAR(t[1].num, 5.0);
}

static void test_number_adjacent_to_symbols() {
  CHECK_EQ(types("(1.5)"),
           (std::vector<int>{'(', TOK_NUM, ')', TOK_EOF}));
  CHECK_EQ(types("1+2"),
           (std::vector<int>{TOK_NUM, '+', TOK_NUM, TOK_EOF}));
}

// ---------------------------------------------------------------------------
// Identifiers
// ---------------------------------------------------------------------------
static void test_simple_identifier() {
  auto t = lex("foo");
  CHECK_EQ(t.size(), (size_t)2);
  CHECK_EQ(t[0].type, (int)TOK_ID);
  CHECK_EQ(t[0].id, std::string("foo"));
}

static void test_identifier_with_digits_and_underscores() {
  auto t = lex("_x1 foo_bar2 _ __a__ A1");
  CHECK_EQ(t[0].type, (int)TOK_ID);
  CHECK_EQ(t[0].id, std::string("_x1"));
  CHECK_EQ(t[1].id, std::string("foo_bar2"));
  CHECK_EQ(t[2].id, std::string("_"));
  CHECK_EQ(t[3].id, std::string("__a__"));
  CHECK_EQ(t[4].id, std::string("A1"));
  CHECK_EQ(t[5].type, (int)TOK_EOF);
}

static void test_identifier_value_updates_per_token() {
  auto t = lex("abc d");
  CHECK_EQ(t[0].id, std::string("abc"));
  CHECK_EQ(t[1].id, std::string("d"));
}

static void test_identifier_terminated_by_symbol() {
  auto t = lex("a+b");
  CHECK_EQ(t.size(), (size_t)4);
  CHECK_EQ(t[0].type, (int)TOK_ID);
  CHECK_EQ(t[0].id, std::string("a"));
  CHECK_EQ(t[1].type, (int)'+');
  CHECK_EQ(t[2].type, (int)TOK_ID);
  CHECK_EQ(t[2].id, std::string("b"));
}

static void test_identifier_cannot_start_with_digit() {
  // "1abc" is NUM then ID, never a single identifier
  auto t = lex("1abc");
  CHECK_EQ(t[0].type, (int)TOK_NUM);
  CHECK_EQ(t[1].type, (int)TOK_ID);
}

// ---------------------------------------------------------------------------
// Keywords
// ---------------------------------------------------------------------------
static void test_all_keywords() {
  const std::vector<std::pair<std::string, int>> kws = {
      {"if", TOK_IF},         {"else", TOK_ELSE},     {"elif", TOK_ELIF},
      {"while", TOK_WHILE},   {"do", TOK_DO},         {"done", TOK_DONE},
      {"return", TOK_RETURN}, {"import", TOK_IMPORT}, {"def", TOK_DEF},
      {"int", TOK_INT},       {"double", TOK_DOUBLE},
  };
  for (const auto &kw : kws) {
    auto t = lex(kw.first);
    CHECK_EQ(t.size(), (size_t)2);
    CHECK_EQ(t[0].type, kw.second);
    CHECK_EQ(t[1].type, (int)TOK_EOF);
  }
}

static void test_keywords_are_case_sensitive() {
  for (const char *s : {"If", "IF", "Else", "WHILE", "Int", "DOUBLE", "Def"}) {
    auto t = lex(s);
    CHECK_EQ(t[0].type, (int)TOK_ID);
    CHECK_EQ(t[0].id, std::string(s));
  }
}

static void test_keyword_prefixes_and_suffixes_are_identifiers() {
  for (const char *s : {"iff", "elseif", "returns", "do_", "done1", "_if",
                        "ifx", "xif", "integer", "doubles", "imports",
                        "define", "whiles", "dont"}) {
    auto t = lex(s);
    CHECK_EQ(t.size(), (size_t)2);
    CHECK_EQ(t[0].type, (int)TOK_ID);
    CHECK_EQ(t[0].id, std::string(s));
  }
}

static void test_do_done_double_distinct() {
  CHECK_EQ(types("do done double"),
           (std::vector<int>{TOK_DO, TOK_DONE, TOK_DOUBLE, TOK_EOF}));
}

static void test_keyword_adjacent_to_symbols() {
  auto t = lex("if(x)");
  CHECK_EQ(t.size(), (size_t)5);
  CHECK_EQ(t[0].type, (int)TOK_IF);
  CHECK_EQ(t[1].type, (int)'(');
  CHECK_EQ(t[1].col, 3);
  CHECK_EQ(t[2].type, (int)TOK_ID);
  CHECK_EQ(t[3].type, (int)')');
  CHECK_EQ(t[4].type, (int)TOK_EOF);
}

// ---------------------------------------------------------------------------
// Single-character tokens
// ---------------------------------------------------------------------------
static void test_symbols_return_themselves() {
  const std::string syms = "+-*/%<>=!(){}[];,:.&|^~?@$";
  auto t = lex(syms);
  CHECK_EQ(t.size(), syms.size() + 1);
  for (size_t i = 0; i < syms.size() && i < t.size(); ++i) {
    CHECK_EQ(t[i].type, (int)(unsigned char)syms[i]);
    CHECK_EQ(t[i].col, (int)i + 1);
  }
  CHECK_EQ(t.back().type, (int)TOK_EOF);
}

static void test_multichar_operators_are_split() {
  CHECK_EQ(types("=="), (std::vector<int>{'=', '=', TOK_EOF}));
  CHECK_EQ(types("<="), (std::vector<int>{'<', '=', TOK_EOF}));
  CHECK_EQ(types("!="), (std::vector<int>{'!', '=', TOK_EOF}));
}

static void test_non_ascii_bytes_returned_as_is() {
  // UTF-8 "é" = 0xC3 0xA9; each byte comes back as a positive int
  CHECK_EQ(types("\xC3\xA9"),
           (std::vector<int>{0xC3, 0xA9, TOK_EOF}));
}

// ---------------------------------------------------------------------------
// Whitespace and comments
// ---------------------------------------------------------------------------
static void test_whitespace_variants_ignored() {
  CHECK_EQ(types("  a\t\tb\n\nc\r\nd  "),
           (std::vector<int>{TOK_ID, TOK_ID, TOK_ID, TOK_ID, TOK_EOF}));
}

static void test_comment_skipped() {
  auto t = lex("# comment\nx");
  CHECK_EQ(t.size(), (size_t)2);
  CHECK_EQ(t[0].type, (int)TOK_ID);
  CHECK_EQ(t[0].id, std::string("x"));
  CHECK_EQ(t[0].row, 2);
  CHECK_EQ(t[0].col, 1);
}

static void test_comment_only() {
  CHECK_EQ(types("# nothing here"), (std::vector<int>{TOK_EOF}));
  CHECK_EQ(types("# nothing here\n"), (std::vector<int>{TOK_EOF}));
  CHECK_EQ(types("#"), (std::vector<int>{TOK_EOF}));
}

static void test_comment_at_eof_without_newline() {
  CHECK_EQ(types("x # trailing"), (std::vector<int>{TOK_ID, TOK_EOF}));
}

static void test_consecutive_comments_and_blank_lines() {
  auto t = lex("# one\n# two\n\n   # three\n  y");
  CHECK_EQ(t.size(), (size_t)2);
  CHECK_EQ(t[0].type, (int)TOK_ID);
  CHECK_EQ(t[0].id, std::string("y"));
  CHECK_EQ(t[0].row, 5);
  CHECK_EQ(t[0].col, 3);
}

static void test_comment_directly_after_tokens() {
  // '#' terminates identifiers and numbers
  CHECK_EQ(types("a#b"), (std::vector<int>{TOK_ID, TOK_EOF}));
  CHECK_EQ(types("1#c"), (std::vector<int>{TOK_NUM, TOK_EOF}));
  CHECK_EQ(types("x # c\ny"),
           (std::vector<int>{TOK_ID, TOK_ID, TOK_EOF}));
}

static void test_hash_inside_comment_ignored() {
  CHECK_EQ(types("# a # b # c\nz"), (std::vector<int>{TOK_ID, TOK_EOF}));
}

// ---------------------------------------------------------------------------
// Row / column tracking
// ---------------------------------------------------------------------------
static void test_position_first_token() {
  auto t = lex("x");
  CHECK_EQ(t[0].row, 1);
  CHECK_EQ(t[0].col, 1);
}

static void test_position_same_line() {
  auto t = lex("ab cd  12");
  CHECK_EQ(t[0].col, 1);
  CHECK_EQ(t[1].col, 4);
  CHECK_EQ(t[2].col, 8);
  CHECK_EQ(t[0].row, 1);
  CHECK_EQ(t[2].row, 1);
}

static void test_position_multiple_lines() {
  auto t = lex("a\n  b\n\n    c");
  CHECK_EQ(t[0].row, 1);
  CHECK_EQ(t[0].col, 1);
  CHECK_EQ(t[1].row, 2);
  CHECK_EQ(t[1].col, 3);
  CHECK_EQ(t[2].row, 4);
  CHECK_EQ(t[2].col, 5);
}

static void test_position_leading_blank_lines() {
  auto t = lex("\n\n  x");
  CHECK_EQ(t[0].row, 3);
  CHECK_EQ(t[0].col, 3);
}

static void test_position_tabs_count_as_one_column() {
  auto t = lex("\tx");
  CHECK_EQ(t[0].row, 1);
  CHECK_EQ(t[0].col, 2);
}

static void test_position_crlf() {
  auto t = lex("a\r\nb");
  CHECK_EQ(t[1].row, 2);
  CHECK_EQ(t[1].col, 1);
}

static void test_position_after_comment() {
  auto t = lex("# hi\n  x");
  CHECK_EQ(t[0].row, 2);
  CHECK_EQ(t[0].col, 3);
}

static void test_position_after_multichar_tokens() {
  auto t = lex("while x1 12.5 y");
  CHECK_EQ(t[0].col, 1);  // while
  CHECK_EQ(t[1].col, 7);  // x1
  CHECK_EQ(t[2].col, 10); // 12.5
  CHECK_EQ(t[3].col, 15); // y
}

static void test_position_eof() {
  auto t = lex("ab\ncd\n");
  CHECK_EQ(t.back().type, (int)TOK_EOF);
  CHECK_EQ(t.back().row, 3);
  CHECK_EQ(t.back().col, 1);
}

// ---------------------------------------------------------------------------
// resolveTok
// ---------------------------------------------------------------------------
static void test_resolveTok_named_tokens() {
  std::istringstream ss("");
  Tokenizer t(ss);
  const std::vector<std::pair<int, std::string>> expected = {
      {TOK_EOF, "EOF"},       {TOK_ID, "identifier"}, {TOK_NUM, "number"},
      {TOK_IF, "if"},         {TOK_ELSE, "else"},     {TOK_ELIF, "elif"},
      {TOK_WHILE, "while"},   {TOK_DO, "do"},         {TOK_DONE, "done"},
      {TOK_RETURN, "return"}, {TOK_IMPORT, "import"}, {TOK_DEF, "def"},
      {TOK_INT, "int"},       {TOK_DOUBLE, "double"},
  };
  for (const auto &e : expected) CHECK_EQ(t.resolveTok(e.first), e.second);
}

static void test_resolveTok_characters() {
  std::istringstream ss("");
  Tokenizer t(ss);
  CHECK_EQ(t.resolveTok('+'), std::string("+"));
  CHECK_EQ(t.resolveTok('('), std::string("("));
  CHECK_EQ(t.resolveTok(';'), std::string(";"));
  CHECK_EQ(t.resolveTok('a'), std::string("a"));
}

// ---------------------------------------------------------------------------
// Realistic snippets
// ---------------------------------------------------------------------------
static void test_function_definition() {
  CHECK_EQ(types("def int add(int a, double b) do return a + b; done"),
           (std::vector<int>{TOK_DEF, TOK_INT, TOK_ID, '(', TOK_INT, TOK_ID,
                             ',', TOK_DOUBLE, TOK_ID, ')', TOK_DO, TOK_RETURN,
                             TOK_ID, '+', TOK_ID, ';', TOK_DONE, TOK_EOF}));
}

static void test_while_loop() {
  CHECK_EQ(types("while x < 10 do x = x + 1; done"),
           (std::vector<int>{TOK_WHILE, TOK_ID, '<', TOK_NUM, TOK_DO, TOK_ID,
                             '=', TOK_ID, '+', TOK_NUM, ';', TOK_DONE,
                             TOK_EOF}));
}

static void test_if_elif_else() {
  CHECK_EQ(types("if a do b; elif c do d; else do e; done"),
           (std::vector<int>{TOK_IF, TOK_ID, TOK_DO, TOK_ID, ';', TOK_ELIF,
                             TOK_ID, TOK_DO, TOK_ID, ';', TOK_ELSE, TOK_DO,
                             TOK_ID, ';', TOK_DONE, TOK_EOF}));
}

static void test_import_statement() {
  CHECK_EQ(types("import math;"),
           (std::vector<int>{TOK_IMPORT, TOK_ID, ';', TOK_EOF}));
}

static void test_multiline_program_with_positions() {
  const std::string src =
      "# demo\n"
      "def f(x)\n"
      "  return x * 2.5; # double it\n"
      "done\n";
  auto t = lex(src);
  const std::vector<int> expectedTypes = {TOK_DEF, TOK_ID, '(', TOK_ID, ')',
                                          TOK_RETURN, TOK_ID, '*', TOK_NUM,
                                          ';', TOK_DONE, TOK_EOF};
  CHECK_EQ(t.size(), expectedTypes.size());
  for (size_t i = 0; i < t.size() && i < expectedTypes.size(); ++i)
    CHECK_EQ(t[i].type, expectedTypes[i]);

  CHECK_EQ(t[0].row, 2);  // def
  CHECK_EQ(t[0].col, 1);
  CHECK_EQ(t[5].row, 3);  // return
  CHECK_EQ(t[5].col, 3);
  CHECK_NEAR(t[8].num, 2.5);
  CHECK_EQ(t[8].col, 14); // 2.5
  CHECK_EQ(t[10].row, 4); // done
  CHECK_EQ(t[10].col, 1);
}

static void test_no_trailing_newline() {
  CHECK_EQ(types("x = 1;"),
           (std::vector<int>{TOK_ID, '=', TOK_NUM, ';', TOK_EOF}));
}

// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
int main() {
  struct Test {
    const char *name;
    std::function<void()> fn;
  };
#define T(fn) {#fn, fn}
  const std::vector<Test> tests = {
      // EOF / empty
      T(test_empty_input), T(test_whitespace_only), T(test_eof_is_sticky),
      // numbers
      T(test_integer), T(test_zero_and_leading_zeros), T(test_decimal),
      T(test_large_number), T(test_trailing_dot_not_part_of_number),
      T(test_dot_followed_by_identifier), T(test_two_dots_in_number),
      T(test_leading_dot_is_not_number), T(test_number_followed_by_letters),
      T(test_negative_number_is_minus_then_number),
      T(test_number_adjacent_to_symbols),
      // identifiers
      T(test_simple_identifier),
      T(test_identifier_with_digits_and_underscores),
      T(test_identifier_value_updates_per_token),
      T(test_identifier_terminated_by_symbol),
      T(test_identifier_cannot_start_with_digit),
      // keywords
      T(test_all_keywords), T(test_keywords_are_case_sensitive),
      T(test_keyword_prefixes_and_suffixes_are_identifiers),
      T(test_do_done_double_distinct), T(test_keyword_adjacent_to_symbols),
      // symbols
      T(test_symbols_return_themselves), T(test_multichar_operators_are_split),
      T(test_non_ascii_bytes_returned_as_is),
      // whitespace & comments
      T(test_whitespace_variants_ignored), T(test_comment_skipped),
      T(test_comment_only), T(test_comment_at_eof_without_newline),
      T(test_consecutive_comments_and_blank_lines),
      T(test_comment_directly_after_tokens), T(test_hash_inside_comment_ignored),
      // positions
      T(test_position_first_token), T(test_position_same_line),
      T(test_position_multiple_lines), T(test_position_leading_blank_lines),
      T(test_position_tabs_count_as_one_column), T(test_position_crlf),
      T(test_position_after_comment), T(test_position_after_multichar_tokens),
      T(test_position_eof),
      // resolveTok
      T(test_resolveTok_named_tokens), T(test_resolveTok_characters),
      // snippets
      T(test_function_definition), T(test_while_loop), T(test_if_elif_else),
      T(test_import_statement), T(test_multiline_program_with_positions),
      T(test_no_trailing_newline),
  };
#undef T

  int failedTests = 0;
  for (const Test &t : tests) {
    g_currentTest = t.name;
    int before = g_failures;
    t.fn();
    bool ok = (g_failures == before);
    if (!ok) ++failedTests;
    std::cout << (ok ? "[ PASS ] " : "[ FAIL ] ") << t.name << "\n";
  }

  std::cout << "\n" << (tests.size() - failedTests) << "/" << tests.size()
            << " tests passed (" << g_checks << " checks, " << g_failures
            << " failed)\n";
  return g_failures == 0 ? 0 : 1;
}
