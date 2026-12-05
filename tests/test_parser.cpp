// tests/test_parser.cpp
//
// Build (from the project root):
//   g++ tests/test_parser.cpp src/parser.cpp src/tokenizer.cpp -o test_parser

#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../src/ast.h"
#include "../src/parser.h"
#include "../src/tokenizer.h"

// ---------------------------------------------------------------------------
// AST printer: one S-expression per node
// ---------------------------------------------------------------------------
class Printer : public Visitor {
public:
  std::string out;

  void visit(ASTProgram &n) override {
    for (size_t i = 0; i < n.items.size(); ++i) {
      if (i) out += " ";
      n.items[i]->accept(*this);
    }
  }

  void visit(ASTFunction &n) override {
    out += "(def ";
    n.proto->accept(*this);
    out += " ";
    n.body->accept(*this);
    out += ")";
  }

  void visit(ASTPrototype &n) override {
    out += "(proto " + n.name;
    for (auto &a : n.args) out += " " + a;
    out += ")";
  }

  void visit(ASTImport &n) override {
    out += "(import ";
    n.proto->accept(*this);
    out += ")";
  }

  void visit(ASTBlock &n) override {
    out += "(block";
    for (auto &s : n.statements) {
      out += " ";
      s->accept(*this);
    }
    out += ")";
  }

  void visit(ASTIf &n) override {
    out += "(if ";
    n.cond->accept(*this);
    out += " ";
    n.then->accept(*this);
    if (n.elseBranch) {
      out += " ";
      n.elseBranch->accept(*this);
    }
    out += ")";
  }

  void visit(ASTWhile &n) override {
    out += "(while ";
    n.cond->accept(*this);
    out += " ";
    n.block->accept(*this);
    out += ")";
  }

  void visit(ASTReturn &n) override {
    out += "(return ";
    n.val->accept(*this);
    out += ")";
  }

  void visit(ASTBinaryOp &n) override {
    out += "(" + opName(n.op) + " ";
    n.lhs->accept(*this);
    out += " ";
    n.rhs->accept(*this);
    out += ")";
  }

  void visit(ASTUnaryOp &n) override {
    out += n.op == UnOp::Neg ? "(neg " : "(not ";
    n.operand->accept(*this);
    out += ")";
  }

  void visit(ASTNum &n) override {
    std::ostringstream ss;
    ss << n.num;
    out += ss.str();
  }

  void visit(ASTVar &n) override { out += n.name; }

  void visit(ASTCall &n) override {
    out += "(call " + n.fname;
    for (auto &a : n.args) {
      out += " ";
      a->accept(*this);
    }
    out += ")";
  }

private:
  static std::string opName(BinOp op) {
    switch (op) {
      case BinOp::Assign: return "=";
      case BinOp::Less:   return "<";
      case BinOp::Add:    return "+";
      case BinOp::Sub:    return "-";
      case BinOp::Mul:    return "*";
      case BinOp::Div:    return "/";
    }
    return "?";
  }
};

// ---------------------------------------------------------------------------
// Test harness
// ---------------------------------------------------------------------------
static const std::string ERR = "ERROR";

static std::string parseToString(const std::string &src) {
  std::istringstream in(src);  // must outlive the tokenizer
  Parser parser(std::make_unique<Tokenizer>(in));
  try {
    auto program = parser.parse();
    Printer p;
    program->accept(p);
    return p.out;
  } catch (const std::runtime_error &) {
    return ERR;
  }
}

// Returns the parser's error message, or "<no error>" if parsing succeeded.
static std::string parseError(const std::string &src) {
  std::istringstream in(src);
  Parser parser(std::make_unique<Tokenizer>(in));
  try {
    parser.parse();
    return "<no error>";
  } catch (const std::runtime_error &e) {
    return e.what();
  }
}

struct Case {
  const char *name;
  std::string input;
  std::string expected;
};

int main() {
  std::vector<Case> cases = {
    // --- basics ---------------------------------------------------------
    {"empty program",            "",                         ""},
    {"number statement",         "1;",                       "1"},
    {"decimal number",           "1.5 + 2;",                 "(+ 1.5 2)"},
    {"variable statement",       "a;",                       "a"},
    {"comment skipped",          "# hi\na = 1; # tail",      "(= a 1)"},

    // --- precedence and associativity -----------------------------------
    {"mul over add",             "a + b * c;",               "(+ a (* b c))"},
    {"left assoc sub",           "a - b - c;",               "(- (- a b) c)"},
    {"left assoc div",           "a / b / c;",               "(/ (/ a b) c)"},
    {"mixed",                    "a = b + c * d - e;",       "(= a (- (+ b (* c d)) e))"},
    {"right assoc assign",       "a = b = 1;",               "(= a (= b 1))"},
    {"compare lower than add",   "a + 1 < b * 2;",           "(< (+ a 1) (* b 2))"},
    {"assign lower than compare","a = b < c + 1;",           "(= a (< b (+ c 1)))"},
    {"parens override",          "(a + b) * c;",             "(* (+ a b) c)"},
    {"nested parens",            "((a));",                   "a"},

    // --- unary ----------------------------------------------------------
    {"unary minus binds tight",  "-a * b;",                  "(* (neg a) b)"},
    {"not binds tight",          "!a < b;",                  "(< (not a) b)"},
    {"binary then unary minus",  "a - -b;",                  "(- a (neg b))"},
    {"stacked unary",            "!!a;",                     "(not (not a))"},
    {"unary on call",            "-f(1);",                   "(neg (call f 1))"},
    {"unary on parens",          "-(a + 1);",                "(neg (+ a 1))"},
    {"no-space subtraction",     "a-1;",                     "(- a 1)"},

    // --- calls ----------------------------------------------------------
    {"call no args",             "f();",                     "(call f)"},
    {"call one arg",             "f(1);",                    "(call f 1)"},
    {"nested calls",             "f(a, g(b, 1), 2);",        "(call f a (call g b 1) 2)"},
    {"call args are exprs",      "f(a + 1, b * 2);",         "(call f (+ a 1) (* b 2))"},

    // --- control flow ---------------------------------------------------
    {"if",                       "if (a < 4) { x = 1; }",
                                 "(if (< a 4) (block (= x 1)))"},
    {"if else",                  "if (a) { x; } else { y; }",
                                 "(if a (block x) (block y))"},
    {"if elif else",             "if (a) { x; } elif (b) { y; } else { z; }",
                                 "(if a (block x) (if b (block y) (block z)))"},
    {"if elif elif",             "if (a) { x; } elif (b) { y; } elif (c) { z; }",
                                 "(if a (block x) (if b (block y) (if c (block z))))"},
    {"empty block",              "if (a) { }",               "(if a (block))"},
    {"statement after if",       "if (a) { x; } y;",         "(if a (block x)) y"},
    {"nested if",                "if (a) { if (b) { x; } }",
                                 "(if a (block (if b (block x))))"},
    {"while",                    "while (a < 3) do a = a + 1; done",
                                 "(while (< a 3) (block (= a (+ a 1))))"},
    {"while empty",              "while (a) do done",        "(while a (block))"},
    {"while multiple stmts",     "while (a) do x; y; done",
                                 "(while a (block x y))"},

    // --- functions and imports ------------------------------------------
    {"function",                 "def f(a, b) { return a + b; }",
                                 "(def (proto f a b) (block (return (+ a b))))"},
    {"function no params",       "def f() { }",              "(def (proto f) (block))"},
    {"function one param",       "def f(a) { return a; }",
                                 "(def (proto f a) (block (return a)))"},
    {"import",                   "import exit(code);",       "(import (proto exit code))"},
    {"return inside if in def",  "def f(a) { if (a) { return 1; } return 2; }",
                                 "(def (proto f a) (block (if a (block (return 1))) (return 2)))"},

    // --- the example program from the spec ------------------------------
    {"spec example",
     "def add(num1, num2){\n"
     "  num = num1 + num2;\n"
     "  return num;\n"
     "}\n"
     "a = 5;\n"
     "if (a<4){\n"
     "  exit(1);\n"
     "}\n"
     "elif (a<6){\n"
     "  a = add(add(a, 1), 2);\n"
     "}\n"
     "else{\n"
     "  a = add(a, 1);\n"
     "}\n",
     "(def (proto add num1 num2) (block (= num (+ num1 num2)) (return num))) "
     "(= a 5) "
     "(if (< a 4) (block (call exit 1)) "
         "(if (< a 6) (block (= a (call add (call add a 1) 2))) "
                     "(block (= a (call add a 1)))))"},

    // --- errors: expressions --------------------------------------------
    {"chained comparison",       "a < b < c;",               ERR},
    {"chained cmp after add",    "a < b + c < d;",           ERR},
    {"assign to binary expr",    "a + b = 5;",               ERR},
    {"assign to unary expr",     "-a = 5;",                  ERR},
    {"assign to call",           "f(a) = 1;",                ERR},
    {"assign to number",         "1 = a;",                   ERR},
    {"missing operand",          "1 +;",                     ERR},
    {"missing semicolon",        "a = 1",                    ERR},
    {"unclosed paren",           "(a + 1;",                  ERR},
    {"unclosed call",            "f(a, b;",                  ERR},
    {"trailing comma in call",   "f(a,);",                   ERR},
    {"empty statement",          ";",                        ERR},

    // --- errors: statements ---------------------------------------------
    {"return at top level",      "return 1;",                ERR},
    {"return after def ends",    "def f() { } return 1;",    ERR},
    {"return without value",     "def f() { return; }",      ERR},
    {"if without parens",        "if a { x; }",              ERR},
    {"if without block",         "if (a) x;",                ERR},
    {"else without if",          "else { x; }",              ERR},
    {"unclosed block",           "if (a) { x;",              ERR},
    {"while missing do",         "while (a) x; done",        ERR},
    {"while missing done",       "while (a) do x;",          ERR},

    // --- errors: definitions --------------------------------------------
    {"param missing comma",      "def f(a b) { }",           ERR},
    {"trailing comma in params", "def f(a,) { }",            ERR},
    {"def without name",         "def (a) { }",              ERR},
    {"def without body",         "def f(a);",                ERR},
    {"def unclosed body",        "def f(a) { return a;",     ERR},
    {"import missing semicolon", "import exit(code)",        ERR},
    {"nested def",               "def f() { def g() { } }",  ERR},
  };

  int failed = 0;
  size_t errTotal = 0;
  for (const Case &c : cases) {
    std::string got = parseToString(c.input);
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

  // --- error messages -----------------------------------------------------
  // The only place that knows the "<row>:<col>: " format.
  auto posPrefix = [](int row, int col) {
    return std::to_string(row) + ":" + std::to_string(col) + ": ";
  };

  struct ErrCase {
    const char *name;
    std::string input;
    int row, col;        // where the offending token starts
    std::string text;    // message text after the position prefix
    bool exact;          // true: whole message must equal prefix + text
                         // false: prefix must match and text must be contained
  };

  std::vector<ErrCase> errCases = {
    // --- produced by Parser::expect: exact text -----------------------------
    {"missing ; at EOF",            "a = 1",                   1,  6, "expected token ;, got EOF", true},
    {"missing ; before identifier", "a = 1\nb = 2;",           2,  1, "expected token ;, got identifier", true},
    {"missing ; before keyword",    "a if",                    1,  3, "expected token ;, got if", true},
    {"missing ; before unknown char", "a @ b;",                1,  3, "expected token ;, got @", true},
    {"missing ; before number",     "1 2;",                    1,  3, "expected token ;, got number", true},
    {"unclosed paren",              "(a + 1;",                 1,  7, "expected token ), got ;", true},
    {"unclosed call",               "f(a, b;",                 1,  7, "expected token ), got ;", true},
    {"import missing ;",            "import exit(code)",       1, 18, "expected token ;, got EOF", true},
    {"if without parens",           "if a { x; }",             1,  4, "expected token (, got identifier", true},
    {"if without block",            "if (a) x;",               1,  8, "expected token {, got identifier", true},
    {"while missing do",            "while (a) x; done",       1, 11, "expected token do, got identifier", true},
    {"param missing comma",         "def f(a b) { }",          1,  9, "expected token ), got identifier", true},
    {"def without body",            "def f(a);",               1,  9, "expected token {, got ;", true},
    {"missing ; on last line",      "a = 1;\nb = 2",           2,  6, "expected token ;, got EOF", true},
    {"missing ; before else",       "a else",                  1,  3, "expected token ;, got else", true},
    {"return missing ;",            "def f() { return 1 }",    1, 20, "expected token ;, got }", true},
    {"unclosed paren after =",      "x = (1 + 2;",             1, 11, "expected token ), got ;", true},
    {"unclosed while condition",    "while (a x) do done",     1, 10, "expected token ), got identifier", true},
    {"else without block",          "if (a) { x; } else y;",   1, 20, "expected token {, got identifier", true},
    {"unclosed param list",         "def f(a",                 1,  8, "expected token ), got EOF", true},

    // --- other errors: position only (add a text fragment if you want) ------
    {"missing operand",             "1 +;",                    1,  4, "", false},
    {"empty statement",             ";",                       1,  1, "", false},
    {"trailing comma in call",      "f(a,);",                  1,  5, "", false},
    {"else without if",             "else { x; }",             1,  1, "", false},
    {"nested def",                  "def f() { def g() { } }", 1, 11, "", false},
    {"return without value",        "def f() { return; }",     1, 17, "", false},
    {"error on second line",        "a = 1;\nb = ;",           2,  5, "", false},
    {"error after line break",      "a = 1 +\n  ;",            2,  3, "", false},
    {"unclosed block (EOF)",        "if (a) { x;",             1, 12, "", false},
    {"while missing done (EOF)",    "while (a) do x;",         1, 16, "", false},
    {"return at top level",         "return 1;",               1,  1, "", false},
    {"return after def ends",       "def f() { }\nreturn 1;",  2,  1, "", false},
    {"def without name",            "def (a) { }",             1,  5, "", false},
    {"trailing comma in params",    "def f(a,) { }",           1,  9, "", false},

    // --- operator rules --------------------------------------------------------
    // These checks run after the right-hand side has been parsed, so the error
    // is reported at the token that FOLLOWS the offending expression. (To point
    // at the operator instead, record tokRow/tokCol before advance() in
    // parseBinOpRhs and report with those; then update the positions below.)
    {"chained comparison",          "a < b < c;",              1,  7, "", false},
    {"assign to binary expr",       "a + b = 5;",              1, 10, "", false},
    {"assign to unary expr",        "-a = 5;",                 1,  7, "", false},
    {"assign to number",            "1 = a;",                  1,  6, "", false},
    {"assign to call",              "f(a) = 1;",               1,  9, "", false},
  };

  for (const ErrCase &c : errCases) {
    ++errTotal;
    std::string got = parseError(c.input);
    std::string prefix = posPrefix(c.row, c.col);

    bool ok = c.exact
        ? got == prefix + c.text
        : got.compare(0, prefix.size(), prefix) == 0 &&
          got.find(c.text, prefix.size()) != std::string::npos;

    if (ok) {
      std::cout << "PASS  error: " << c.name << "\n";
    } else {
      ++failed;
      std::cout << "FAIL  error: " << c.name << "\n"
                << "      input:    " << c.input << "\n"
                << "      expected: " << prefix << (c.exact ? "" : "...") << c.text
                << (c.exact ? "" : "...") << "\n"
                << "      got:      " << got << "\n";
    }
  }

  // Valid input must not raise an error.
  ++errTotal;
  if (parseError("def f(a) { return a; }\nf(1);") == "<no error>") {
    std::cout << "PASS  error: valid program raises nothing\n";
  } else {
    ++failed;
    std::cout << "FAIL  error: valid program raised an error\n";
  }

  size_t total = cases.size() + errTotal;
  std::cout << "\n" << (total - failed) << "/" << total << " passed\n";
  return failed == 0 ? 0 : 1;
}
