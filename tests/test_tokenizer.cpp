// Build (from the project root):
//   g++ tests/test_tokenizer.cpp src/tokenizer.cpp -o test_tokenizer

#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/tokenizer.h"

static std::string render(Tokenizer &t, int tok) {
  switch (tok) {
    case TOK_EOF:    return "EOF";
    case TOK_IF:     return "IF";
    case TOK_ELSE:   return "ELSE";
    case TOK_ELIF:   return "ELIF";
    case TOK_WHILE:  return "WHILE";
    case TOK_DO:     return "DO";
    case TOK_DONE:   return "DONE";
    case TOK_RETURN: return "RETURN";
    case TOK_IMPORT: return "IMPORT";
    case TOK_DEF:    return "DEF";
    case TOK_ID:     return "ID(" + t.IdStr + ")";
    case TOK_NUM: {
      std::ostringstream ss;
      ss << std::setprecision(15) << "NUM(" << t.NumVal << ")";
      return ss.str();
    }
    default:
      return std::string(1, static_cast<char>(tok));
  }
}

static std::string tokenize(const std::string &src) {
  std::istringstream in(src);  // must outlive the tokenizer
  Tokenizer t(in);
  std::string out;
  for (int count = 0; count < 1000; ++count) {
    int tok = t.gettok();
    if (!out.empty()) out += " ";
    out += render(t, tok);
    if (tok == TOK_EOF) return out;
  }
  return out + " ...TOO MANY TOKENS";
}

// After EOF, further calls must keep returning EOF.
static bool eofIsSticky() {
  std::istringstream in("a");
  Tokenizer t(in);
  if (t.gettok() != TOK_ID) return false;
  for (int i = 0; i < 4; ++i)
    if (t.gettok() != TOK_EOF) return false;
  return true;
}

// Same as tokenize(), but each token carries its start position: tok[row:col]
static std::string tokenizeWithPositions(const std::string &src) {
  std::istringstream in(src);
  Tokenizer t(in);
  std::string out;
  for (int count = 0; count < 1000; ++count) {
    int tok = t.gettok();
    if (!out.empty()) out += " ";
    out += render(t, tok) + "[" + std::to_string(t.tokRow) + ":" +
           std::to_string(t.tokCol) + "]";
    if (tok == TOK_EOF) return out;
  }
  return out + " ...TOO MANY TOKENS";
}

// Once EOF is reached, its position must not drift on further calls.
static bool eofPositionIsStable() {
  std::istringstream in("a\n");
  Tokenizer t(in);
  while (t.gettok() != TOK_EOF) {}
  int row = t.tokRow, col = t.tokCol;
  for (int i = 0; i < 4; ++i) {
    if (t.gettok() != TOK_EOF) return false;
    if (t.tokRow != row || t.tokCol != col) return false;
  }
  return true;
}

struct Case {
  const char *name;
  std::string input;
  std::string expected;
};

int main() {
  std::vector<Case> cases = {
    // --- empty / whitespace ---------------------------------------------
    {"empty input",            "",                       "EOF"},
    {"only whitespace",        "  \t\n \n\t ",           "EOF"},
    {"newline separates",      "a\nb",                   "ID(a) ID(b) EOF"},
    {"tab separates",          "a\tb",                   "ID(a) ID(b) EOF"},

    // --- keywords and identifiers ---------------------------------------
    {"all keywords",           "if else elif while do done return import def",
                               "IF ELSE ELIF WHILE DO DONE RETURN IMPORT DEF EOF"},
    {"keywords are case sensitive", "If IF Def",         "ID(If) ID(IF) ID(Def) EOF"},
    {"keyword prefix is an id", "define done1 iff doo whiled",
                               "ID(define) ID(done1) ID(iff) ID(doo) ID(whiled) EOF"},
    {"do vs done",             "do done",                "DO DONE EOF"},
    {"identifier chars",       "_x a1_b Z9",             "ID(_x) ID(a1_b) ID(Z9) EOF"},
    {"keyword before paren",   "if(",                    "IF ( EOF"},
    {"id before paren",        "f(",                     "ID(f) ( EOF"},
    {"id starting with digit", "1a",                     "NUM(1) ID(a) EOF"},

    // --- numbers --------------------------------------------------------
    {"integers",               "5 12 0",                 "NUM(5) NUM(12) NUM(0) EOF"},
    {"leading zeros",          "007",                    "NUM(7) EOF"},
    {"decimals",               "1.5 0.25 10.0",          "NUM(1.5) NUM(0.25) NUM(10) EOF"},
    {"long decimal",           "123456789.125",          "NUM(123456789.125) EOF"},
    {"trailing dot",           "5.",                     "NUM(5) . EOF"},
    {"leading dot",            ".5",                     ". NUM(5) EOF"},
    {"two dots",               "1.2.3",                  "NUM(1.2) . NUM(3) EOF"},
    {"dot then identifier",    "5.x",                    "NUM(5) . ID(x) EOF"},
    {"number then operator",   "5+3",                    "NUM(5) + NUM(3) EOF"},
    {"minus is not a sign",    "-1",                     "- NUM(1) EOF"},

    // --- operators and punctuation --------------------------------------
    {"operators",              "+ - * / = < !",          "+ - * / = < ! EOF"},
    {"punctuation",            "( ) { } , ;",            "( ) { } , ; EOF"},
    {"no spaces: compare",     "a<4",                    "ID(a) < NUM(4) EOF"},
    {"no spaces: subtract",    "a-1",                    "ID(a) - NUM(1) EOF"},
    {"no spaces: assign neg",  "a=-b",                   "ID(a) = - ID(b) EOF"},
    {"double equals is two tokens", "a==b",              "ID(a) = = ID(b) EOF"},
    {"unknown characters",     "@ $ > %",                "@ $ > % EOF"},

    // --- comments -------------------------------------------------------
    {"comment then code",      "# c\na",                 "ID(a) EOF"},
    {"trailing comment with newline", "a # c\n",         "ID(a) EOF"},
    {"trailing comment at EOF", "a # c",                 "ID(a) EOF"},
    {"only comment",           "# only a comment",       "EOF"},
    {"lone hash",              "#",                      "EOF"},
    {"back to back comments",  "# a\n# b\nc",            "ID(c) EOF"},
    {"comment ends identifier", "a#b\nc",                "ID(a) ID(c) EOF"},
    {"comment ends number",    "1#x",                    "NUM(1) EOF"},
    {"hash inside comment",    "# a # b\nc",             "ID(c) EOF"},
    {"comment between tokens", "a # x\n + b",            "ID(a) + ID(b) EOF"},

    // --- realistic snippet ----------------------------------------------
    {"function definition",
     "def add(num1, num2){ return num1 + num2; }",
     "DEF ID(add) ( ID(num1) , ID(num2) ) { RETURN ID(num1) + ID(num2) ; } EOF"},
    {"if elif else",
     "if (a<4){ exit(1); } elif (a<6){ b = 2; } else{ b = 3; }",
     "IF ( ID(a) < NUM(4) ) { ID(exit) ( NUM(1) ) ; } "
     "ELIF ( ID(a) < NUM(6) ) { ID(b) = NUM(2) ; } "
     "ELSE { ID(b) = NUM(3) ; } EOF"},
    {"while loop",
     "while (a < 3) do a = a + 1; done",
     "WHILE ( ID(a) < NUM(3) ) DO ID(a) = ID(a) + NUM(1) ; DONE EOF"},
  };

  int failed = 0;
  int posTotal = 0;
  for (const Case &c : cases) {
    std::string got = tokenize(c.input);
    if (got == c.expected) {
      std::cout << "PASS  " << c.name << "\n";
    } else {
      ++failed;
      std::cout << "FAIL  " << c.name << "\n"
                << "      input:    " << c.input << "\n"
                << "      expected: " << c.expected << "\n"
                << "      got:      " << got << "\n";
    }
  }

  // --- position tracking ------------------------------------------------
  std::vector<Case> posCases = {
    {"pos: empty input",         "",                "EOF[1:1]"},
    {"pos: single token",        "a",               "ID(a)[1:1] EOF[1:2]"},
    {"pos: leading spaces",      "  a",             "ID(a)[1:3] EOF[1:4]"},
    {"pos: leading tab",         "\ta",             "ID(a)[1:2] EOF[1:3]"},
    {"pos: spaces between",      "ab cd",           "ID(ab)[1:1] ID(cd)[1:4] EOF[1:6]"},
    {"pos: trailing newline",    "a\n",             "ID(a)[1:1] EOF[2:1]"},
    {"pos: newline after id",    "a\nb",            "ID(a)[1:1] ID(b)[2:1] EOF[2:2]"},
    {"pos: newline after number", "1\n2",           "NUM(1)[1:1] NUM(2)[2:1] EOF[2:2]"},
    {"pos: newline after char",  ";\nx",            ";[1:1] ID(x)[2:1] EOF[2:2]"},
    {"pos: blank lines",         "a\nb\n\nc",       "ID(a)[1:1] ID(b)[2:1] ID(c)[4:1] EOF[4:2]"},
    {"pos: leading blank lines", "\n\n  a",         "ID(a)[3:3] EOF[3:4]"},
    {"pos: indented second line", "ab cd\n  ef",    "ID(ab)[1:1] ID(cd)[1:4] ID(ef)[2:3] EOF[2:5]"},
    {"pos: CRLF line ending",    "a\r\nb",          "ID(a)[1:1] ID(b)[2:1] EOF[2:2]"},
    {"pos: assignment",          "x = 1;",          "ID(x)[1:1] =[1:3] NUM(1)[1:5] ;[1:6] EOF[1:7]"},
    {"pos: no spaces",           "a<4",             "ID(a)[1:1] <[1:2] NUM(4)[1:3] EOF[1:4]"},
    {"pos: decimal",             "1.5 + z",         "NUM(1.5)[1:1] +[1:5] ID(z)[1:7] EOF[1:8]"},
    {"pos: trailing dot",        "5.",              "NUM(5)[1:1] .[1:2] EOF[1:3]"},
    {"pos: two dots",            "1.2.3",           "NUM(1.2)[1:1] .[1:4] NUM(3)[1:5] EOF[1:6]"},
    {"pos: unknown chars",       "@ $",             "@[1:1] $[1:3] EOF[1:4]"},
    {"pos: comment line first",  "# c\na",          "ID(a)[2:1] EOF[2:2]"},
    {"pos: consecutive comments", "# a\n# b\nc",    "ID(c)[3:1] EOF[3:2]"},
    {"pos: comment then blanks", "# x\n\n  1.5 + z",
                                 "NUM(1.5)[3:3] +[3:7] ID(z)[3:9] EOF[3:10]"},
    {"pos: trailing comment",    "a # c\nb",        "ID(a)[1:1] ID(b)[2:1] EOF[2:2]"},
    {"pos: comment at EOF",      "a # c",           "ID(a)[1:1] EOF[1:6]"},
    {"pos: function header",     "def f(a) {",
                                 "DEF[1:1] ID(f)[1:5] ([1:6] ID(a)[1:7] )[1:8] {[1:10] EOF[1:11]"},
    {"pos: multi-line function", "def f(a) {\n  return a;\n}",
                                 "DEF[1:1] ID(f)[1:5] ([1:6] ID(a)[1:7] )[1:8] {[1:10] "
                                 "RETURN[2:3] ID(a)[2:10] ;[2:11] }[3:1] EOF[3:2]"},
  };

  for (const Case &c : posCases) {
    ++posTotal;
    std::string got = tokenizeWithPositions(c.input);
    if (got == c.expected) {
      std::cout << "PASS  " << c.name << "\n";
    } else {
      ++failed;
      std::cout << "FAIL  " << c.name << "\n"
                << "      input:    " << c.input << "\n"
                << "      expected: " << c.expected << "\n"
                << "      got:      " << got << "\n";
    }
  }

  // --- sticky EOF checks ------------------------------------------------
  struct Check { const char *name; bool ok; };
  std::vector<Check> checks = {
    {"EOF is sticky",              eofIsSticky()},
    {"EOF position is stable",     eofPositionIsStable()},
  };
  for (const Check &c : checks) {
    ++posTotal;
    if (c.ok) {
      std::cout << "PASS  " << c.name << "\n";
    } else {
      ++failed;
      std::cout << "FAIL  " << c.name << "\n";
    }
  }

  int total = static_cast<int>(cases.size()) + posTotal;
  std::cout << "\n" << (total - failed) << "/" << total << " passed\n";
  return failed == 0 ? 0 : 1;
}
