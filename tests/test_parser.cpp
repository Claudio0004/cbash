// Standalone tests for Parser (no external framework required).
//
// Layout:
//   root/src/{ast.h, tokenizer.h, tokenizer.cpp, parser.h, parser.cpp}
//   root/tests/test_parser.cpp   <- this file
//
// Build & run (from root/):
//   g++ -std=c++17 -Wall -Wextra -o tests/test_parser tests/test_parser.cpp src/parser.cpp src/tokenizer.cpp
//   ./exe/test_parser
//
// Exit code is 0 if all tests pass, 1 otherwise.
//
// Most tests compare the AST, rendered as an S-expression by the Printer
// visitor below, e.g.  a + b * c  ->  (+ a (* b c)).
// Printed forms:
//   (program item...)          (def PROTO BLOCK)        (import PROTO)
//   (proto <type> <name> (<type> <arg>)...)
//   (block stmt...)            (if COND BLOCK [ELSE])   (while COND BLOCK)
//   (return E)                 (decl <type> <name>)
//   (<op> L R)  op in = < + - * /      (neg E)  (not E)
//   (call f arg...)            <number>                 <variable>

#include "../src/parser.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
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
      std::cerr << "  FAIL [" << g_currentTest << "] line " << __LINE__       \
                << ": " << #cond << "\n";                                      \
    }                                                                          \
  } while (0)

#define CHECK_EQ(actual, expected)                                             \
  do {                                                                         \
    ++g_checks;                                                                \
    auto _a = (actual);                                                        \
    auto _e = (expected);                                                      \
    if (!(_a == _e)) {                                                         \
      ++g_failures;                                                            \
      std::cerr << "  FAIL [" << g_currentTest << "] line " << __LINE__       \
                << ": " << #actual << "\n      actual:   " << _a               \
                << "\n      expected: " << _e << "\n";                         \
    }                                                                          \
  } while (0)

// Passes if `str` contains `sub`.
#define CHECK_HAS(str, sub)                                                    \
  do {                                                                         \
    ++g_checks;                                                                \
    std::string _s = (str);                                                    \
    std::string _sub = (sub);                                                  \
    if (_s.find(_sub) == std::string::npos) {                                  \
      ++g_failures;                                                            \
      std::cerr << "  FAIL [" << g_currentTest << "] line " << __LINE__       \
                << ": " << #str << "\n      actual:      " << _s               \
                << "\n      should have: " << _sub << "\n";                    \
    }                                                                          \
  } while (0)

struct TestCase {
  const char *name;
  void (*fn)();
};
static std::vector<TestCase> &registry() {
  static std::vector<TestCase> r;
  return r;
}
struct Registrar {
  Registrar(const char *n, void (*f)()) { registry().push_back({n, f}); }
};
#define TEST(name)                                                             \
  static void name();                                                          \
  static Registrar reg_##name(#name, name);                                    \
  static void name()

// ---------------------------------------------------------------------------
// AST -> S-expression printer
// ---------------------------------------------------------------------------
class Printer : public Visitor {
public:
  std::string out;

  static std::string of(ASTNode *n) {
    if (!n) return "null";
    Printer p;
    n->accept(p);
    return p.out;
  }

  static std::string typeName(Type t) { return t == Type::Int ? "int" : "double"; }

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

  void visit(ASTProgram &n) override {
    out = "(program";
    for (auto &i : n.items) out += " " + of(i.get());
    out += ")";
  }
  void visit(ASTFunction &n) override {
    out = "(def " + of(n.proto.get()) + " " + of(n.body.get()) + ")";
  }
  void visit(ASTPrototype &n) override {
    out = "(proto " + typeName(n.type) + " " + n.name;
    for (auto &a : n.args) out += " (" + typeName(a.first) + " " + a.second + ")";
    out += ")";
  }
  void visit(ASTImport &n) override { out = "(import " + of(n.proto.get()) + ")"; }
  void visit(ASTBlock &n) override {
    out = "(block";
    for (auto &s : n.statements) out += " " + of(s.get());
    out += ")";
  }
  void visit(ASTIf &n) override {
    out = "(if " + of(n.cond.get()) + " " + of(n.then.get());
    if (n.elseBranch) out += " " + of(n.elseBranch.get());
    out += ")";
  }
  void visit(ASTWhile &n) override {
    out = "(while " + of(n.cond.get()) + " " + of(n.block.get()) + ")";
  }
  void visit(ASTReturn &n) override { out = "(return " + of(n.val.get()) + ")"; }
  void visit(ASTBinaryOp &n) override {
    out = "(" + opName(n.op) + " " + of(n.lhs.get()) + " " + of(n.rhs.get()) + ")";
  }
  void visit(ASTUnaryOp &n) override {
    out = std::string("(") + (n.op == UnOp::Neg ? "neg" : "not") + " " +
          of(n.operand.get()) + ")";
  }
  void visit(ASTNum &n) override {
    std::ostringstream ss;
    ss << n.num;
    out = ss.str();
  }
  void visit(ASTVar &n) override { out = n.name; }
  void visit(ASTCall &n) override {
    out = "(call " + n.fname;
    for (auto &a : n.args) out += " " + of(a.get());
    out += ")";
  }
  void visit(ASTDeclaration &n) override {
    out = "(decl " + typeName(n.type) + " " + n.name + ")";
  }
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static std::unique_ptr<ASTProgram> parseSrc(const std::string &src) {
  std::istringstream ss(src); // must outlive the Parser, not the AST
  Parser p(std::make_unique<Tokenizer>(ss));
  return p.parse();
}

// Parse and print the program, or "<error: msg>" if parsing threw.
static std::string sexp(const std::string &src) {
  try {
    auto prog = parseSrc(src);
    return Printer::of(prog.get());
  } catch (const std::exception &e) {
    return std::string("<error: ") + e.what() + ">";
  }
}

// Error message produced by parsing, or "<no error>".
static std::string err(const std::string &src) {
  try {
    parseSrc(src);
  } catch (const std::runtime_error &e) {
    return e.what();
  }
  return "<no error>";
}

// Parse "<e>;" and return the printed single expression statement.
static std::string expr(const std::string &e) {
  std::string s = sexp(e + ";");
  const std::string pre = "(program ";
  if (s.compare(0, pre.size(), pre) == 0 && s.back() == ')')
    return s.substr(pre.size(), s.size() - pre.size() - 1);
  return s;
}

// ===========================================================================
// Empty programs
// ===========================================================================
TEST(test_empty_program) {
  CHECK_EQ(sexp(""), std::string("(program)"));
}

TEST(test_whitespace_and_comments_only) {
  CHECK_EQ(sexp("  \n\t  "), std::string("(program)"));
  CHECK_EQ(sexp("# just a comment\n# another"), std::string("(program)"));
}

TEST(test_comments_between_statements) {
  CHECK_EQ(sexp("# c1\nx; # c2\ny;\n# c3"), std::string("(program x y)"));
}

// ===========================================================================
// Primary expressions
// ===========================================================================
TEST(test_number_literals) {
  CHECK_EQ(expr("42"), std::string("42"));
  CHECK_EQ(expr("2.5"), std::string("2.5"));
  CHECK_EQ(expr("0"), std::string("0"));
}

TEST(test_number_node_value) {
  auto p = parseSrc("3.5;");
  CHECK_EQ(p->items.size(), (size_t)1);
  auto *n = dynamic_cast<ASTNum *>(p->items[0].get());
  CHECK(n != nullptr);
  if (n) CHECK(std::fabs(n->num - 3.5) < 1e-12);
}

TEST(test_variable) {
  CHECK_EQ(expr("x"), std::string("x"));
  CHECK_EQ(expr("_foo1"), std::string("_foo1"));
}

TEST(test_parentheses_leave_no_node) {
  CHECK_EQ(expr("(a)"), std::string("a"));
  CHECK_EQ(expr("((a))"), std::string("a"));
  CHECK_EQ(expr("((((((1))))))"), std::string("1"));
}

// ===========================================================================
// Function calls
// ===========================================================================
TEST(test_call_no_args) {
  CHECK_EQ(expr("f()"), std::string("(call f)"));
}

TEST(test_call_one_arg) {
  CHECK_EQ(expr("f(1)"), std::string("(call f 1)"));
}

TEST(test_call_many_args_with_expressions) {
  CHECK_EQ(expr("f(1, 2 + 3, x)"), std::string("(call f 1 (+ 2 3) x)"));
}

TEST(test_call_nested) {
  CHECK_EQ(expr("f(g(x), h())"), std::string("(call f (call g x) (call h))"));
}

TEST(test_call_with_space_before_paren) {
  CHECK_EQ(expr("f (x)"), std::string("(call f x)"));
}

TEST(test_call_in_binary_and_unary_context) {
  CHECK_EQ(expr("f(1) + g(2)"), std::string("(+ (call f 1) (call g 2))"));
  CHECK_EQ(expr("-f(x)"), std::string("(neg (call f x))"));
  CHECK_EQ(expr("x = f(1)"), std::string("(= x (call f 1))"));
}

TEST(test_call_assignment_as_argument) {
  CHECK_EQ(expr("f(a = 1)"), std::string("(call f (= a 1))"));
}

TEST(test_call_errors) {
  CHECK_EQ(err("f(1,);"), std::string("1:5: expected expression, got token )"));
  CHECK_EQ(err("f(1;"), std::string("1:4: expected token ')', got ;"));
  CHECK_EQ(err("f(,1);"), std::string("1:3: expected expression, got token ,"));
}

// ===========================================================================
// Unary operators
// ===========================================================================
TEST(test_unary_basic) {
  CHECK_EQ(expr("-a"), std::string("(neg a)"));
  CHECK_EQ(expr("!a"), std::string("(not a)"));
  CHECK_EQ(expr("-1"), std::string("(neg 1)"));
}

TEST(test_unary_stacked) {
  CHECK_EQ(expr("- -a"), std::string("(neg (neg a))"));
  CHECK_EQ(expr("--a"), std::string("(neg (neg a))"));
  CHECK_EQ(expr("!!a"), std::string("(not (not a))"));
  CHECK_EQ(expr("!-a"), std::string("(not (neg a))"));
}

TEST(test_unary_binds_tighter_than_binary) {
  CHECK_EQ(expr("-a * b"), std::string("(* (neg a) b)"));
  CHECK_EQ(expr("-a + b"), std::string("(+ (neg a) b)"));
  CHECK_EQ(expr("!a < b"), std::string("(< (not a) b)"));
  CHECK_EQ(expr("a * -b"), std::string("(* a (neg b))"));
  CHECK_EQ(expr("a - -b"), std::string("(- a (neg b))"));
}

TEST(test_unary_on_parenthesised_expr) {
  CHECK_EQ(expr("-(a + b)"), std::string("(neg (+ a b))"));
}

// ===========================================================================
// Binary operators: precedence and associativity
// ===========================================================================
TEST(test_each_binary_operator) {
  CHECK_EQ(expr("a + b"), std::string("(+ a b)"));
  CHECK_EQ(expr("a - b"), std::string("(- a b)"));
  CHECK_EQ(expr("a * b"), std::string("(* a b)"));
  CHECK_EQ(expr("a / b"), std::string("(/ a b)"));
  CHECK_EQ(expr("a < b"), std::string("(< a b)"));
  CHECK_EQ(expr("a = b"), std::string("(= a b)"));
}

TEST(test_no_whitespace_needed) {
  CHECK_EQ(expr("a+b*c-d"), std::string("(- (+ a (* b c)) d)"));
}

TEST(test_mul_binds_tighter_than_add) {
  CHECK_EQ(expr("a + b * c"), std::string("(+ a (* b c))"));
  CHECK_EQ(expr("a * b + c"), std::string("(+ (* a b) c)"));
  CHECK_EQ(expr("a - b / c"), std::string("(- a (/ b c))"));
  CHECK_EQ(expr("a / b - c"), std::string("(- (/ a b) c)"));
}

TEST(test_left_associativity) {
  CHECK_EQ(expr("a - b - c"), std::string("(- (- a b) c)"));
  CHECK_EQ(expr("a / b / c"), std::string("(/ (/ a b) c)"));
  CHECK_EQ(expr("a - b + c"), std::string("(+ (- a b) c)"));
  CHECK_EQ(expr("a / b * c"), std::string("(* (/ a b) c)"));
  CHECK_EQ(expr("1+2+3+4+5"),
           std::string("(+ (+ (+ (+ 1 2) 3) 4) 5)"));
}

TEST(test_mixed_precedence_chains) {
  CHECK_EQ(expr("a + b * c * d"), std::string("(+ a (* (* b c) d))"));
  CHECK_EQ(expr("a * b * c + d * e"),
           std::string("(+ (* (* a b) c) (* d e))"));
  CHECK_EQ(expr("a + b * c - d / e"),
           std::string("(- (+ a (* b c)) (/ d e))"));
}

TEST(test_parentheses_override_precedence) {
  CHECK_EQ(expr("(a + b) * c"), std::string("(* (+ a b) c)"));
  CHECK_EQ(expr("a * (b + c)"), std::string("(* a (+ b c))"));
  CHECK_EQ(expr("a - (b - c)"), std::string("(- a (- b c))"));
}

TEST(test_less_than_precedence) {
  CHECK_EQ(expr("a + 1 < b * 2"), std::string("(< (+ a 1) (* b 2))"));
}

TEST(test_less_than_is_non_associative) {
  CHECK_EQ(err("a < b < c;"),
           std::string("1:7: comparison operators cannot be chained"));
  CHECK_HAS(err("a < b + c < d;"), "comparison operators cannot be chained");
  CHECK_HAS(err("a < b < c < d;"), "comparison operators cannot be chained");
}

TEST(test_less_than_chaining_ok_with_parentheses) {
  CHECK_EQ(expr("(a < b) < c"), std::string("(< (< a b) c)"));
  CHECK_EQ(expr("a < (b < c)"), std::string("(< a (< b c))"));
}

// ===========================================================================
// Assignment
// ===========================================================================
TEST(test_assignment_is_right_associative) {
  CHECK_EQ(expr("a = b = c"), std::string("(= a (= b c))"));
  CHECK_EQ(expr("a = b = c = d"), std::string("(= a (= b (= c d)))"));
}

TEST(test_assignment_has_lowest_precedence) {
  CHECK_EQ(expr("a = b + c"), std::string("(= a (+ b c))"));
  CHECK_EQ(expr("a = b < c"), std::string("(= a (< b c))"));
  CHECK_EQ(expr("a = b = c + d"), std::string("(= a (= b (+ c d)))"));
  CHECK_EQ(expr("x = -y"), std::string("(= x (neg y))"));
}

TEST(test_assignment_target_must_be_variable) {
  CHECK_HAS(err("1 = 2;"), "invalid assignment target");
  CHECK_HAS(err("a + b = c;"), "invalid assignment target");
  CHECK_HAS(err("-a = 1;"), "invalid assignment target");
  CHECK_HAS(err("f(x) = 1;"), "invalid assignment target");
  CHECK_HAS(err("a = 1 = 2;"), "invalid assignment target");
}

TEST(test_parenthesised_variable_is_valid_assignment_target) {
  // Parentheses leave no node, so "(a) = 1" is the same tree as "a = 1".
  CHECK_EQ(expr("(a) = 1"), std::string("(= a 1)"));
}

// ===========================================================================
// Expression statements and expression errors
// ===========================================================================
TEST(test_expression_statement_requires_semicolon) {
  CHECK_EQ(err("x = 1"), std::string("1:6: expected token ';', got EOF"));
  CHECK_EQ(err("1 2;"), std::string("1:3: expected token ';', got number"));
  CHECK_EQ(err("a $ b;"), std::string("1:3: expected token ';', got $"));
}

TEST(test_expression_errors) {
  CHECK_EQ(err("1 +;"), std::string("1:4: expected expression, got token ;"));
  CHECK_EQ(err("* 3;"), std::string("1:1: expected expression, got token *"));
  CHECK_EQ(err(")"), std::string("1:1: expected expression, got token )"));
  CHECK_EQ(err("(1 + 2;"), std::string("1:7: expected token ')', got ;"));
  CHECK_HAS(err("x = ;"), "expected expression");
  CHECK_HAS(err("();"), "expected expression");
}

TEST(test_error_position_on_later_line) {
  CHECK_EQ(err("int x;\nx = ;"),
           std::string("2:5: expected expression, got token ;"));
}

TEST(test_multiple_statements) {
  CHECK_EQ(sexp("a = 1; b = 2; a + b;"),
           std::string("(program (= a 1) (= b 2) (+ a b))"));
}

// ===========================================================================
// Declarations
// ===========================================================================
TEST(test_declarations) {
  CHECK_EQ(sexp("int x;"), std::string("(program (decl int x))"));
  CHECK_EQ(sexp("double y;"), std::string("(program (decl double y))"));
  CHECK_EQ(sexp("int a; double b;"),
           std::string("(program (decl int a) (decl double b))"));
}

TEST(test_declaration_errors) {
  CHECK_HAS(err("int;"), "expected id in variable declaration");
  CHECK_HAS(err("int 5;"), "expected id in variable declaration");
  CHECK_HAS(err("double (x);"), "expected id in variable declaration");
  CHECK_EQ(err("int x"), std::string("1:6: expected token ';', got EOF"));
  // initialisers are not part of the grammar
  CHECK_EQ(err("int x = 5;"), std::string("1:7: expected token ';', got ="));
}

// ===========================================================================
// if / elif / else
// ===========================================================================
TEST(test_if_simple) {
  CHECK_EQ(sexp("if (a) { b; }"), std::string("(program (if a (block b)))"));
}

TEST(test_if_empty_block) {
  CHECK_EQ(sexp("if (a) { }"), std::string("(program (if a (block)))"));
}

TEST(test_if_complex_condition) {
  CHECK_EQ(sexp("if (a < b + 1) { }"),
           std::string("(program (if (< a (+ b 1)) (block)))"));
}

TEST(test_if_else) {
  CHECK_EQ(sexp("if (a) { b; } else { c; }"),
           std::string("(program (if a (block b) (block c)))"));
}

TEST(test_if_elif_is_nested_if) {
  CHECK_EQ(sexp("if (a) { b; } elif (c) { d; }"),
           std::string("(program (if a (block b) (if c (block d))))"));
}

TEST(test_if_elif_else) {
  CHECK_EQ(sexp("if (a) { b; } elif (c) { d; } else { e; }"),
           std::string("(program (if a (block b) (if c (block d) (block e))))"));
}

TEST(test_if_many_elifs) {
  CHECK_EQ(sexp("if (a) {1;} elif (b) {2;} elif (c) {3;} else {4;}"),
           std::string("(program (if a (block 1) (if b (block 2) "
                       "(if c (block 3) (block 4)))))"));
}

TEST(test_nested_if) {
  CHECK_EQ(sexp("if (a) { if (b) { c; } else { d; } }"),
           std::string("(program (if a (block (if b (block c) (block d)))))"));
}

TEST(test_statement_after_if) {
  CHECK_EQ(sexp("if (a) { } x;"), std::string("(program (if a (block)) x)"));
}

TEST(test_if_ast_branch_types) {
  auto p = parseSrc("if (a) {} if (a) {} else {} if (a) {} elif (b) {}");
  CHECK_EQ(p->items.size(), (size_t)3);
  auto *i0 = dynamic_cast<ASTIf *>(p->items[0].get());
  auto *i1 = dynamic_cast<ASTIf *>(p->items[1].get());
  auto *i2 = dynamic_cast<ASTIf *>(p->items[2].get());
  CHECK(i0 && i1 && i2);
  if (i0 && i1 && i2) {
    CHECK(i0->elseBranch == nullptr);
    CHECK(dynamic_cast<ASTBlock *>(i1->elseBranch.get()) != nullptr);
    CHECK(dynamic_cast<ASTIf *>(i2->elseBranch.get()) != nullptr);
  }
}

TEST(test_if_errors) {
  CHECK_EQ(err("if a { }"), std::string("1:4: expected token '(', got identifier"));
  CHECK_EQ(err("if (a) b;"), std::string("1:8: expected token '{', got identifier"));
  CHECK_EQ(err("if () { }"), std::string("1:5: expected expression, got token )"));
  CHECK_HAS(err("if (a { }"), "expected token ')'");
  CHECK_HAS(err("if (a) { b; "), "missing '}'");
}

TEST(test_else_if_is_not_elif) {
  // 'else' must be followed by a block; use 'elif' for chains.
  CHECK_EQ(err("if (a) { } else if (b) { }"),
           std::string("1:17: expected token '{', got if"));
}

TEST(test_stray_else_and_elif) {
  CHECK_HAS(err("else { }"), "expected expression, got token else");
  CHECK_HAS(err("elif (a) { }"), "expected expression, got token elif");
}

// ===========================================================================
// while
// ===========================================================================
TEST(test_while_basic) {
  CHECK_EQ(sexp("while (a) do b; done"),
           std::string("(program (while a (block b)))"));
}

TEST(test_while_empty_body) {
  CHECK_EQ(sexp("while (a) do done"), std::string("(program (while a (block)))"));
}

TEST(test_while_multiple_statements) {
  CHECK_EQ(sexp("while (a) do b; c; d; done"),
           std::string("(program (while a (block b c d)))"));
}

TEST(test_while_counter_loop) {
  CHECK_EQ(sexp("while (a < 10) do a = a + 1; done"),
           std::string("(program (while (< a 10) (block (= a (+ a 1)))))"));
}

TEST(test_while_nested) {
  CHECK_EQ(sexp("while (a) do while (b) do c; done done"),
           std::string("(program (while a (block (while b (block c)))))"));
}

TEST(test_while_and_if_nesting) {
  CHECK_EQ(sexp("while (a) do if (b) { c; } done"),
           std::string("(program (while a (block (if b (block c)))))"));
  CHECK_EQ(sexp("if (a) { while (b) do c; done }"),
           std::string("(program (if a (block (while b (block c)))))"));
}

TEST(test_while_declaration_in_body) {
  CHECK_EQ(sexp("while (a) do int t; t = a; done"),
           std::string("(program (while a (block (decl int t) (= t a))))"));
}

TEST(test_while_errors) {
  CHECK_EQ(err("while (a) do b;"),
           std::string("1:16: unexpected end of input: missing 'done'"));
  CHECK_EQ(err("while (a) { }"), std::string("1:11: expected token 'do', got {"));
  CHECK_EQ(err("while a do done"),
           std::string("1:7: expected token '(', got identifier"));
  CHECK_HAS(err("while (a) do b done"), "expected token ';', got done");
  CHECK_HAS(err("done"), "expected expression, got token done");
  CHECK_HAS(err("while (a) do }"), "expected expression, got token }");
}

// ===========================================================================
// return
// ===========================================================================
TEST(test_return_outside_function) {
  CHECK_EQ(err("return 1;"), std::string("1:1: 'return' outside of a function"));
  CHECK_HAS(err("while (a) do return 1; done"), "'return' outside of a function");
  CHECK_HAS(err("if (a) { return 1; }"), "'return' outside of a function");
}

TEST(test_return_inside_function) {
  CHECK_EQ(sexp("def int f(int x) { return x + 1; }"),
           std::string("(program (def (proto int f (int x)) "
                       "(block (return (+ x 1)))))"));
}

TEST(test_return_in_nested_constructs_inside_function) {
  CHECK_EQ(sexp("def int f(int x) { if (x) { return 1; } "
                "while (x) do return 2; done return 3; }"),
           std::string("(program (def (proto int f (int x)) (block "
                       "(if x (block (return 1))) "
                       "(while x (block (return 2))) "
                       "(return 3))))"));
}

TEST(test_return_not_allowed_after_function_ends) {
  CHECK_HAS(err("def int f(int x) { return x; } return 1;"),
            "'return' outside of a function");
}

TEST(test_return_errors) {
  CHECK_HAS(err("def int f(int x) { return; }"), "expected expression, got token ;");
  CHECK_HAS(err("def int f(int x) { return 1 }"), "expected token ';', got }");
}

// ===========================================================================
// Functions
// ===========================================================================
TEST(test_function_one_param) {
  CHECK_EQ(sexp("def int f(int x) { }"),
           std::string("(program (def (proto int f (int x)) (block)))"));
}

TEST(test_function_multiple_params) {
  CHECK_EQ(sexp("def double add(int a, double b) { return a + b; }"),
           std::string("(program (def (proto double add (int a) (double b)) "
                       "(block (return (+ a b)))))"));
  CHECK_EQ(sexp("def int g(int a, int b, double c) { }"),
           std::string("(program (def (proto int g (int a) (int b) (double c)) "
                       "(block)))"));
}

TEST(test_function_node_fields) {
  auto p = parseSrc("def double add(int a, double b) { }");
  CHECK_EQ(p->items.size(), (size_t)1);
  auto *f = dynamic_cast<ASTFunction *>(p->items[0].get());
  CHECK(f != nullptr);
  if (f) {
    CHECK(f->proto != nullptr);
    CHECK(f->body != nullptr);
    CHECK(f->proto->type == Type::Double);
    CHECK_EQ(f->proto->name, std::string("add"));
    CHECK_EQ(f->proto->args.size(), (size_t)2);
    CHECK(f->proto->args[0].first == Type::Int);
    CHECK_EQ(f->proto->args[0].second, std::string("a"));
    CHECK(f->proto->args[1].first == Type::Double);
    CHECK_EQ(f->proto->args[1].second, std::string("b"));
    CHECK(f->body->statements.empty());
  }
}

TEST(test_function_body_statements) {
  CHECK_EQ(sexp("def int f(int x) { int y; y = x * 2; return y; }"),
           std::string("(program (def (proto int f (int x)) (block "
                       "(decl int y) (= y (* x 2)) (return y))))"));
}

TEST(test_function_recursive_call) {
  CHECK_EQ(sexp("def int fact(int n) { if (n < 2) { return 1; } "
                "return n * fact(n - 1); }"),
           std::string("(program (def (proto int fact (int n)) (block "
                       "(if (< n 2) (block (return 1))) "
                       "(return (* n (call fact (- n 1)))))))"));
}

TEST(test_multiple_functions_keep_order) {
  CHECK_EQ(sexp("def int f(int x) { } def double g(double y) { }"),
           std::string("(program (def (proto int f (int x)) (block)) "
                       "(def (proto double g (double y)) (block)))"));
}

TEST(test_function_prototype_errors) {
  CHECK_EQ(err("def f(int x) { }"),
           std::string("1:5: expected return type in prototype"));
  CHECK_EQ(err("def int (int x) { }"),
           std::string("1:9: expected function name in prototype"));
  CHECK_EQ(err("def int f int x) { }"),
           std::string("1:11: expected token '(', got int"));
  CHECK_EQ(err("def int f(int x { }"),
           std::string("1:17: expected token ')', got {"));
  CHECK_EQ(err("def int f(int a, ) { }"),
           std::string("1:18: expected parameter declaration after ','"));
  CHECK_EQ(err("def int f(int a b) { }"),
           std::string("1:17: expected token ')', got identifier"));
}

TEST(test_function_body_errors) {
  CHECK_EQ(err("def int f(int x)"), std::string("1:17: expected token '{', got EOF"));
  CHECK_EQ(err("def int f(int x) do done"),
           std::string("1:18: expected token '{', got do"));
  CHECK_EQ(err("def int f(int x) {"),
           std::string("1:19: unexpected end of input: missing '}'"));
}

TEST(test_nested_function_definition_rejected) {
  CHECK_HAS(err("def int f(int x) { def int g(int y) { } }"),
            "expected expression, got token def");
}

TEST(test_stray_closing_brace) {
  CHECK_HAS(err("}"), "expected expression, got token }");
  CHECK_HAS(err("def int f(int x) { } }"), "expected expression, got token }");
}

// ===========================================================================
// Imports
// ===========================================================================
TEST(test_import) {
  CHECK_EQ(sexp("import double sqrt(double x);"),
           std::string("(program (import (proto double sqrt (double x))))"));
  CHECK_EQ(sexp("import int pow(int a, int b);"),
           std::string("(program (import (proto int pow (int a) (int b))))"));
}

TEST(test_import_node_fields) {
  auto p = parseSrc("import double sqrt(double x);");
  CHECK_EQ(p->items.size(), (size_t)1);
  auto *i = dynamic_cast<ASTImport *>(p->items[0].get());
  CHECK(i != nullptr);
  if (i) {
    CHECK(i->proto != nullptr);
    CHECK_EQ(i->proto->name, std::string("sqrt"));
    CHECK(i->proto->type == Type::Double);
  }
}

TEST(test_import_errors) {
  CHECK_HAS(err("import double sqrt(double x)"), "expected token ';', got EOF");
  CHECK_EQ(err("import f(int x);"),
           std::string("1:8: expected return type in prototype"));
  CHECK_HAS(err("import double (double x);"), "expected function name in prototype");
}

// ===========================================================================
// Whole programs
// ===========================================================================
TEST(test_mixed_top_level_items_keep_order) {
  CHECK_EQ(sexp("import int rnd(int n);\n"
                "int x;\n"
                "def int f(int a) { return a; }\n"
                "x = f(1);"),
           std::string("(program (import (proto int rnd (int n))) (decl int x) "
                       "(def (proto int f (int a)) (block (return a))) "
                       "(= x (call f 1)))"));
}

TEST(test_realistic_program) {
  const std::string src =
      "# hypotenuse\n"
      "import double sqrt(double x);\n"
      "def double hyp(double a, double b) {\n"
      "  double s;\n"
      "  s = a * a + b * b;\n"
      "  return sqrt(s);\n"
      "}\n"
      "int i;\n"
      "i = 0;\n"
      "while (i < 3) do\n"
      "  i = i + 1;   # step\n"
      "done\n";
  CHECK_EQ(sexp(src),
           std::string("(program (import (proto double sqrt (double x))) "
                       "(def (proto double hyp (double a) (double b)) (block "
                       "(decl double s) (= s (+ (* a a) (* b b))) "
                       "(return (call sqrt s)))) "
                       "(decl int i) (= i 0) "
                       "(while (< i 3) (block (= i (+ i 1)))))"));
}

// ===========================================================================
// Known issues in parser.cpp
//
// Each test below asserts the behaviour the grammar comments describe and
// currently FAILS. See the notes above each test.
// ===========================================================================

// parsePrototype tests `if (curTok == TOK_INT || TOK_DOUBLE)`; the second
// operand is a non-zero constant, so the parameter-list branch always runs,
// and empty parameter lists "()" are mis-parsed.
TEST(test_known_bug_function_with_no_params) {
  CHECK_EQ(sexp("def int f() { }"),
           std::string("(program (def (proto int f) (block)))"));
  CHECK_EQ(sexp("def double g() { return 1; }"),
           std::string("(program (def (proto double g) (block (return 1))))"));
}

TEST(test_known_bug_import_with_no_params) {
  CHECK_EQ(sexp("import int rand();"),
           std::string("(program (import (proto int rand)))"));
}

// Parameter names are never checked to be identifiers (TOK_ID), so a stale
// IdStr is silently used as the name.
TEST(test_known_bug_param_name_must_be_identifier) {
  CHECK(err("def int f(int 5) { }") != "<no error>");
  CHECK(err("def int f(int) { }") != "<no error>");
  CHECK(err("def int f(int a, int) { }") != "<no error>");
  CHECK(err("def int f(int a, double 1.5) { }") != "<no error>");
}

// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
int main() {
  int failedTests = 0;
  for (const TestCase &t : registry()) {
    g_currentTest = t.name;
    int before = g_failures;
    t.fn();
    bool ok = (g_failures == before);
    if (!ok) ++failedTests;
    std::cout << (ok ? "[ PASS ] " : "[ FAIL ] ") << t.name << "\n";
  }
  std::cout << "\n" << (registry().size() - failedTests) << "/"
            << registry().size() << " tests passed (" << g_checks
            << " checks, " << g_failures << " failed)\n";
  return g_failures == 0 ? 0 : 1;
}
