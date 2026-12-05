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

  int total = static_cast<int>(cases.size()) + 1;
  if (eofIsSticky()) {
    std::cout << "PASS  EOF is sticky\n";
  } else {
    ++failed;
    std::cout << "FAIL  EOF is sticky (gettok after EOF did not keep returning EOF)\n";
  }

  std::cout << "\n" << (total - failed) << "/" << total << " passed\n";
  return failed == 0 ? 0 : 1;
}
