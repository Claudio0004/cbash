// Standalone tests for CodeGen (no external test framework required).
//
// Layout:
//   root/src/{ast.h, tokenizer.*, parser.*, codegen.*}
//   root/tests/test_codegen.cpp   <- this file
//
// Build & run (from root/), LLVM 18+ required (tested with LLVM 20):
//
//   g++ -std=c++17 $(llvm-config --cxxflags) -fexceptions -frtti tests/test_codegen.cpp src/codegen.cpp
//   src/parser.cpp src/tokenizer.cpp -o tests/test_codegen $(llvm-config --ldflags --libs --system-libs)
//   ./exe/test_codegen
//
// (On some toolchains codegen.h needs `#include <map>` and codegen.cpp needs
//  `#include <cmath>` to compile.)
//
// How the tests work
//   * IR tests         : compile source -> textual IR, check for key fragments.
//   * Behavioural tests: the textual IR is re-parsed and run in-process with
//                        LLVM's ORC JIT. Functions are called directly from C++;
//                        top-level code (the synthesized `main`) reports values
//                        through two imported host functions, emit_i / emit_d.
//   * Error tests      : compile invalid programs, compare the error message.
//   * AST tests        : a few programs are built by hand (no parser involved).
//
// Exit code is 0 if all tests pass, 1 otherwise.

#include <map>      // codegen.h uses std::map without including it
#include <vector>

#include "../src/codegen.h"
#include "../src/parser.h"

#include "llvm/AsmParser/Parser.h"
#include "llvm/ExecutionEngine/Orc/Core.h"
#include "llvm/ExecutionEngine/Orc/LLJIT.h"
#include "llvm/ExecutionEngine/Orc/ThreadSafeModule.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/TargetSelect.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

// ---------------------------------------------------------------------------
// Minimal test harness
// ---------------------------------------------------------------------------
static int g_checks = 0;
static int g_failures = 0;
static const char *g_currentTest = "";

template <typename T>
static std::ostream &operator<<(std::ostream &os, const std::vector<T> &v) {
  os << "[";
  for (size_t i = 0; i < v.size(); ++i) os << (i ? ", " : "") << v[i];
  return os << "]";
}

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

#define CHECK_NEAR(actual, expected)                                           \
  do {                                                                         \
    ++g_checks;                                                                \
    double _a = (actual);                                                      \
    double _e = (expected);                                                    \
    if (!(std::fabs(_a - _e) <= 1e-9 * (1.0 + std::fabs(_e)))) {               \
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

// Passes if `str` does NOT contain `sub`.
#define CHECK_NOT_HAS(str, sub)                                                \
  do {                                                                         \
    ++g_checks;                                                                \
    std::string _s = (str);                                                    \
    std::string _sub = (sub);                                                  \
    if (_s.find(_sub) != std::string::npos) {                                  \
      ++g_failures;                                                            \
      std::cerr << "  FAIL [" << g_currentTest << "] line " << __LINE__       \
                << ": " << #str << "\n      should not have: " << _sub         \
                << "\n";                                                       \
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
// Host functions callable from compiled code
// ---------------------------------------------------------------------------
static std::vector<int> g_ints;
static std::vector<double> g_dbls;

static int emit_i(int v) { g_ints.push_back(v); return v; }
static double emit_d(double v) { g_dbls.push_back(v); return v; }

// Prepended to sources that want to report values from top-level code.
static const std::string PRELUDE =
    "import int emit_i(int v);\n"
    "import double emit_d(double v);\n";

// ---------------------------------------------------------------------------
// Compilation helpers
// ---------------------------------------------------------------------------
struct Compiled {
  bool ok = false;
  std::string ir;
  std::string error; // "PARSE: ..." for parse errors, else CodeGen's message
};

static std::string printIR(CodeGen &cg) {
  std::string s;
  llvm::raw_string_ostream os(s);
  cg.print(os);
  os.flush();
  return s;
}

static Compiled compile(const std::string &src, bool optimize = false) {
  Compiled c;
  std::istringstream ss(src);
  std::unique_ptr<ASTProgram> prog;
  try {
    Parser p(std::make_unique<Tokenizer>(ss));
    prog = p.parse();
  } catch (const std::exception &e) {
    c.error = std::string("PARSE: ") + e.what();
    return c;
  }
  CodeGen cg;
  try {
    cg.generate(*prog);
    if (optimize) cg.optimize();
  } catch (const std::runtime_error &e) {
    c.error = e.what();
    return c;
  }
  c.ir = printIR(cg);
  c.ok = true;
  return c;
}

// Compile PRELUDE + src; return the error text or "<no error>".
static std::string cerr_(const std::string &src) {
  Compiled c = compile(PRELUDE + src);
  return c.ok ? "<no error>" : c.error;
}

// ---------------------------------------------------------------------------
// In-process JIT
// ---------------------------------------------------------------------------
class Jit {
public:
  explicit Jit(const std::string &ir) {
    auto ctx = std::make_unique<llvm::LLVMContext>();
    llvm::SMDiagnostic diag;
    std::unique_ptr<llvm::Module> m = llvm::parseAssemblyString(ir, diag, *ctx);
    if (!m) throw std::runtime_error("cannot re-parse IR: " + diag.getMessage().str());

    jit_ = llvm::cantFail(llvm::orc::LLJITBuilder().create());

    llvm::orc::SymbolMap syms;
    auto add = [&](const char *name, auto *fn) {
      syms[jit_->mangleAndIntern(name)] = {llvm::orc::ExecutorAddr::fromPtr(fn),
                                           llvm::JITSymbolFlags::Exported};
    };
    add("emit_i", &emit_i);
    add("emit_d", &emit_d);
    llvm::cantFail(
        jit_->getMainJITDylib().define(llvm::orc::absoluteSymbols(std::move(syms))));
    llvm::cantFail(jit_->addIRModule(
        llvm::orc::ThreadSafeModule(std::move(m), std::move(ctx))));
  }

  template <typename R, typename... A>
  R call(const char *name, A... args) {
    auto addr = llvm::cantFail(jit_->lookup(name));
    return addr.template toPtr<R (*)(A...)>()(args...);
  }

private:
  std::unique_ptr<llvm::orc::LLJIT> jit_;
};

// Compile PRELUDE + src and load it into a JIT (throws if compilation fails).
static std::unique_ptr<Jit> load(const std::string &src, bool optimize = false) {
  Compiled c = compile(PRELUDE + src, optimize);
  if (!c.ok) throw std::runtime_error("compilation failed: " + c.error);
  return std::make_unique<Jit>(c.ir);
}

struct Run {
  int exitCode;
  std::vector<int> ints;
  std::vector<double> dbls;
};

// Compile and execute top-level code, collecting emit_i / emit_d calls.
static Run runMain(const std::string &src, bool optimize = false) {
  g_ints.clear();
  g_dbls.clear();
  auto j = load(src, optimize);
  Run r;
  r.exitCode = j->call<int>("main");
  r.ints = g_ints;
  r.dbls = g_dbls;
  return r;
}

// ---------------------------------------------------------------------------
// AST construction helpers (for tests that bypass the parser)
// ---------------------------------------------------------------------------
using Nodes = std::vector<std::unique_ptr<ASTNode>>;

static std::unique_ptr<ASTFunction> makeFunction(Type ret, const std::string &name,
                                                 std::vector<std::pair<Type, std::string>> args,
                                                 Nodes body) {
  return std::make_unique<ASTFunction>(
      std::make_unique<ASTPrototype>(ret, name, std::move(args)),
      std::make_unique<ASTBlock>(std::move(body)));
}

static std::unique_ptr<ASTNode> makeReturn(double v) {
  return std::make_unique<ASTReturn>(std::make_unique<ASTNum>(v));
}

static std::string generateError(ASTProgram &p) {
  CodeGen cg;
  try {
    cg.generate(p);
  } catch (const std::runtime_error &e) {
    return e.what();
  }
  return "<no error>";
}

// ===========================================================================
// IR shape
// ===========================================================================
TEST(test_empty_program_ir) {
  Compiled c = compile("");
  CHECK(c.ok);
  CHECK_HAS(c.ir, "ModuleID = 'cbash'");
  CHECK_HAS(c.ir, "define i32 @main()");
  CHECK_HAS(c.ir, "ret i32 0");
}

TEST(test_function_signature_ir) {
  Compiled c = compile("def int f(int x) { return x; }"
                       "def double g(double a, int b) { return a; }");
  CHECK(c.ok);
  CHECK_HAS(c.ir, "define i32 @f(i32 %x)");
  CHECK_HAS(c.ir, "define double @g(double %a, i32 %b)");
}

TEST(test_import_declares_function_ir) {
  Compiled c = compile("import double sqrt(double x);");
  CHECK(c.ok);
  CHECK_HAS(c.ir, "declare double @sqrt(double");
  CHECK_NOT_HAS(c.ir, "define double @sqrt");
}

TEST(test_function_uses_return_slot_and_exit_block_ir) {
  Compiled c = compile("def int f(int x) { return x; }");
  CHECK(c.ok);
  CHECK_HAS(c.ir, "alloca i32");
  CHECK_HAS(c.ir, "exit:");
  CHECK_HAS(c.ir, "br label %exit");
}

TEST(test_top_level_code_goes_to_main_ir) {
  Compiled c = compile("def int f(int x) { return x; } int a; a = 1;");
  CHECK(c.ok);
  CHECK_HAS(c.ir, "define i32 @main()");
  // the variable lives in main, not in f
  CHECK_HAS(c.ir, "%a = alloca i32");
}

// ===========================================================================
// Top-level code (synthesized main)
// ===========================================================================
TEST(test_main_returns_zero) {
  Run r = runMain("");
  CHECK_EQ(r.exitCode, 0);
  CHECK(r.ints.empty());
}

TEST(test_top_level_statements_run_in_order) {
  Run r = runMain("emit_i(1); emit_i(2); emit_i(3);");
  CHECK_EQ(r.exitCode, 0);
  CHECK_EQ(r.ints, (std::vector<int>{1, 2, 3}));
}

TEST(test_top_level_variables) {
  Run r = runMain("int a; int b; a = 4; b = a * 3; emit_i(b); emit_i(a + b);");
  CHECK_EQ(r.ints, (std::vector<int>{12, 16}));
}

TEST(test_top_level_double_variable) {
  Run r = runMain("double d; d = 3; emit_d(d); d = d / 2; emit_d(d);");
  CHECK_EQ(r.dbls, (std::vector<double>{3.0, 1.5}));
}

TEST(test_top_level_while) {
  Run r = runMain("int i; i = 0; while (i < 4) do emit_i(i); i = i + 1; done");
  CHECK_EQ(r.ints, (std::vector<int>{0, 1, 2, 3}));
}

TEST(test_top_level_if_elif_else) {
  Run r = runMain("int x;"
                  "x = 5;  if (x < 3) { emit_i(1); } elif (x < 10) { emit_i(2); } else { emit_i(3); }"
                  "x = 20; if (x < 3) { emit_i(1); } elif (x < 10) { emit_i(2); } else { emit_i(3); }"
                  "x = 0;  if (x < 3) { emit_i(1); } elif (x < 10) { emit_i(2); } else { emit_i(3); }");
  CHECK_EQ(r.ints, (std::vector<int>{2, 3, 1}));
}

TEST(test_top_level_code_may_call_functions_defined_later) {
  Run r = runMain("emit_i(sq(3)); def int sq(int x) { return x * x; }");
  CHECK_EQ(r.ints, (std::vector<int>{9}));
}

TEST(test_literal_types) {
  Run r = runMain("emit_d(1.5); emit_d(2); emit_i(7);");
  CHECK_EQ(r.dbls, (std::vector<double>{1.5, 2.0})); // int arg widened to double
  CHECK_EQ(r.ints, (std::vector<int>{7}));
}

TEST(test_integral_double_literal_is_an_int) {
  // ASTNum is typed by value: 2.0 is an int constant, 2.5 is a double.
  Run r = runMain("int x; x = 2.0; emit_i(x);");
  CHECK_EQ(r.ints, (std::vector<int>{2}));
  CHECK_EQ(cerr_("int x; x = 2.5;"),
           std::string("codegen error: cannot assign double to int variable: x"));
}

// ===========================================================================
// Arithmetic
// ===========================================================================
TEST(test_integer_arithmetic) {
  auto j = load("def int calc(int a, int b, int c) { return a + b * c; }"
                "def int sub3(int a, int b, int c) { return a - b - c; }"
                "def int paren(int a, int b, int c) { return (a + b) * c; }");
  CHECK_EQ(j->call<int>("calc", 2, 3, 4), 14);
  CHECK_EQ(j->call<int>("calc", -2, 3, 4), 10);
  CHECK_EQ(j->call<int>("sub3", 10, 4, 3), 3); // left associative
  CHECK_EQ(j->call<int>("paren", 2, 3, 4), 20);
}

TEST(test_division_always_yields_double) {
  auto j = load("def double dv(int a, int b) { return a / b; }"
                "def double dvd(double a, double b) { return a / b; }"
                "def double dvm(int a, double b) { return a / b; }");
  CHECK_NEAR(j->call<double>("dv", 7, 2), 3.5);
  CHECK_NEAR(j->call<double>("dv", 1, 4), 0.25);
  CHECK_NEAR(j->call<double>("dvd", 1.0, 8.0), 0.125);
  CHECK_NEAR(j->call<double>("dvm", 3, 2.0), 1.5);
}

TEST(test_division_result_cannot_be_int) {
  CHECK_EQ(cerr_("def int f(int a, int b) { int r; r = a / b; return r; }"),
           std::string("codegen error: cannot assign double to int variable: r"));
  CHECK_EQ(cerr_("def int f(int a, int b) { return a / b; }"),
           std::string("codegen error: cannot return double, expected int"));
}

TEST(test_double_arithmetic) {
  auto j = load("def double avg(double a, double b) { return (a + b) / 2; }"
                "def double lin(double a, double b) { return a * 2 - b; }");
  CHECK_NEAR(j->call<double>("avg", 3.0, 4.0), 3.5);
  CHECK_NEAR(j->call<double>("lin", 1.5, 0.5), 2.5);
}

TEST(test_mixed_int_double_arithmetic) {
  auto j = load("def double mix(int a, double b) { return a * b + a; }"
                "def double mix2(double a, int b) { return a - b; }");
  CHECK_NEAR(j->call<double>("mix", 2, 1.5), 5.0);
  CHECK_NEAR(j->call<double>("mix2", 5.5, 2), 3.5);
}

TEST(test_unary_negation) {
  auto j = load("def int neg(int x) { return -x; }"
                "def int dneg(int x) { return - -x; }"
                "def double negd(double x) { return -x; }");
  CHECK_EQ(j->call<int>("neg", 5), -5);
  CHECK_EQ(j->call<int>("neg", -3), 3);
  CHECK_EQ(j->call<int>("dneg", 8), 8);
  CHECK_NEAR(j->call<double>("negd", 2.5), -2.5);
}

TEST(test_unary_not_in_conditions) {
  Run r = runMain("int x; x = 0;"
                  "if (!x) { emit_i(1); } else { emit_i(0); }"
                  "x = 7;"
                  "if (!x) { emit_i(1); } else { emit_i(0); }"
                  "double d; d = 0;"
                  "if (!d) { emit_i(1); } else { emit_i(0); }"
                  "d = 0.5;"
                  "if (!d) { emit_i(1); } else { emit_i(0); }");
  CHECK_EQ(r.ints, (std::vector<int>{1, 0, 1, 0}));
}

TEST(test_assignment_is_an_expression) {
  Run r = runMain("int a; int b; a = b = 3; emit_i(a); emit_i(b);"
                  "emit_i(a = 9); emit_i(a);"
                  "double d; d = a = 4; emit_d(d);");
  CHECK_EQ(r.ints, (std::vector<int>{3, 3, 9, 9}));
  CHECK_EQ(r.dbls, (std::vector<double>{4.0}));
}

TEST(test_assignment_as_condition) {
  Run r = runMain("int x; if (x = 0) { emit_i(1); } else { emit_i(2); }"
                  "if (x = 5) { emit_i(3); } else { emit_i(4); }"
                  "emit_i(x);");
  CHECK_EQ(r.ints, (std::vector<int>{2, 3, 5}));
}

// ===========================================================================
// Comparisons and conditions
// ===========================================================================
TEST(test_int_comparison) {
  auto j = load("def int lt(int a, int b) { if (a < b) { return 1; } return 0; }");
  CHECK_EQ(j->call<int>("lt", 1, 2), 1);
  CHECK_EQ(j->call<int>("lt", 2, 1), 0);
  CHECK_EQ(j->call<int>("lt", 2, 2), 0);
  CHECK_EQ(j->call<int>("lt", -1, 0), 1); // signed
}

TEST(test_double_and_mixed_comparison) {
  auto j = load("def int ltd(double a, double b) { if (a < b) { return 1; } return 0; }"
                "def int ltm(int a, double b) { if (a < b) { return 1; } return 0; }");
  CHECK_EQ(j->call<int>("ltd", 1.5, 2.5), 1);
  CHECK_EQ(j->call<int>("ltd", 2.5, 1.5), 0);
  CHECK_EQ(j->call<int>("ltd", 1.5, 1.5), 0);
  CHECK_EQ(j->call<int>("ltm", 1, 1.5), 1);
  CHECK_EQ(j->call<int>("ltm", 2, 1.5), 0);
}

TEST(test_truthiness_of_int_and_double) {
  auto j = load("def int ti(int x) { if (x) { return 1; } return 0; }"
                "def int td(double x) { if (x) { return 1; } return 0; }");
  CHECK_EQ(j->call<int>("ti", 0), 0);
  CHECK_EQ(j->call<int>("ti", 5), 1);
  CHECK_EQ(j->call<int>("ti", -2), 1);
  CHECK_EQ(j->call<int>("td", 0.0), 0);
  CHECK_EQ(j->call<int>("td", 0.5), 1);
  CHECK_EQ(j->call<int>("td", -1.5), 1);
}

// ===========================================================================
// Control flow
// ===========================================================================
TEST(test_if_elif_else_chain) {
  auto j = load("def int cls(int x) {"
                "  if (x < 0) { return -1; } elif (x < 10) { return 1; } else { return 2; }"
                "}");
  CHECK_EQ(j->call<int>("cls", -5), -1);
  CHECK_EQ(j->call<int>("cls", 5), 1);
  CHECK_EQ(j->call<int>("cls", 50), 2);
  CHECK_EQ(j->call<int>("cls", 10), 2);
}

TEST(test_if_without_else_falls_through) {
  auto j = load("def int f(int x) { int r; r = 0; if (x) { r = 10; } return r; }");
  CHECK_EQ(j->call<int>("f", 1), 10);
  CHECK_EQ(j->call<int>("f", 0), 0);
}

TEST(test_both_branches_return) {
  auto j = load("def int sign(int x) { if (x < 0) { return -1; } else { return 1; } }");
  CHECK_EQ(j->call<int>("sign", -3), -1);
  CHECK_EQ(j->call<int>("sign", 3), 1);
}

TEST(test_nested_if_with_returns) {
  auto j = load("def int g(int a, int b) {"
                "  if (a) { if (b) { return 3; } else { return 2; } }"
                "  return 1;"
                "}");
  CHECK_EQ(j->call<int>("g", 1, 1), 3);
  CHECK_EQ(j->call<int>("g", 1, 0), 2);
  CHECK_EQ(j->call<int>("g", 0, 1), 1);
}

TEST(test_while_sum) {
  auto j = load("def int sum(int n) {"
                "  int i; int s; i = 1; s = 0;"
                "  while (i < n + 1) do s = s + i; i = i + 1; done"
                "  return s;"
                "}");
  CHECK_EQ(j->call<int>("sum", 10), 55);
  CHECK_EQ(j->call<int>("sum", 1), 1);
  CHECK_EQ(j->call<int>("sum", 0), 0); // body never runs
}

TEST(test_while_on_int_truthiness) {
  auto j = load("def int cd(int n) { int c; c = 0; while (n) do n = n - 1; c = c + 1; done return c; }");
  CHECK_EQ(j->call<int>("cd", 5), 5);
  CHECK_EQ(j->call<int>("cd", 0), 0);
}

TEST(test_nested_while) {
  auto j = load("def int pairs(int n) {"
                "  int i; int j; int c; i = 0; c = 0;"
                "  while (i < n) do"
                "    j = 0;"
                "    while (j < n) do c = c + 1; j = j + 1; done"
                "    i = i + 1;"
                "  done"
                "  return c;"
                "}");
  CHECK_EQ(j->call<int>("pairs", 4), 16);
  CHECK_EQ(j->call<int>("pairs", 0), 0);
}

TEST(test_return_from_inside_loop) {
  auto j = load("def int firstOver(int limit) {"
                "  int i; i = 0;"
                "  while (1) do"
                "    i = i + 1;"
                "    if (limit < i * i) { return i; }"
                "  done"
                "  return -1;"
                "}");
  CHECK_EQ(j->call<int>("firstOver", 10), 4);
  CHECK_EQ(j->call<int>("firstOver", 15), 4);
  CHECK_EQ(j->call<int>("firstOver", 16), 5);
  CHECK_EQ(j->call<int>("firstOver", 0), 1);
}

TEST(test_statements_after_return_are_skipped) {
  auto j = load("def int f(int x) { return 1; return 2; }");
  CHECK_EQ(j->call<int>("f", 0), 1);
}

// ===========================================================================
// Functions
// ===========================================================================
TEST(test_parameters_are_passed_by_value) {
  Run r = runMain("def int inc(int x) { x = x + 1; return x; }"
                  "int a; a = 5; emit_i(inc(a)); emit_i(a);");
  CHECK_EQ(r.ints, (std::vector<int>{6, 5}));
}

TEST(test_recursion) {
  auto j = load("def int fact(int n) { if (n < 2) { return 1; } return n * fact(n - 1); }"
                "def int fib(int n) { if (n < 2) { return n; } return fib(n - 1) + fib(n - 2); }");
  CHECK_EQ(j->call<int>("fact", 0), 1);
  CHECK_EQ(j->call<int>("fact", 1), 1);
  CHECK_EQ(j->call<int>("fact", 5), 120);
  CHECK_EQ(j->call<int>("fact", 10), 3628800);
  CHECK_EQ(j->call<int>("fib", 0), 0);
  CHECK_EQ(j->call<int>("fib", 1), 1);
  CHECK_EQ(j->call<int>("fib", 10), 55);
}

TEST(test_call_before_definition) {
  auto j = load("def int a(int x) { return b(x) + 1; }"
                "def int b(int x) { return x * 2; }");
  CHECK_EQ(j->call<int>("a", 5), 11);
}

TEST(test_mutual_recursion) {
  auto j = load("def int isEven(int n) { if (n) { return isOdd(n - 1); } return 1; }"
                "def int isOdd(int n)  { if (n) { return isEven(n - 1); } return 0; }");
  CHECK_EQ(j->call<int>("isEven", 10), 1);
  CHECK_EQ(j->call<int>("isEven", 7), 0);
  CHECK_EQ(j->call<int>("isOdd", 7), 1);
}

TEST(test_nested_calls_as_arguments) {
  auto j = load("def int add(int a, int b) { return a + b; }"
                "def int mul(int a, int b) { return a * b; }"
                "def int f(int x) { return add(mul(x, 3), mul(2, 4)); }");
  CHECK_EQ(j->call<int>("f", 5), 23);
}

TEST(test_int_widened_to_double_on_return_and_call) {
  auto j = load("def double widen(int x) { return x; }"
                "def double sq(double x) { return x * x; }"
                "def double viaInt(int n) { return sq(n); }"
                "def double half(int x) { return x / 2; }");
  CHECK_NEAR(j->call<double>("widen", 3), 3.0);
  CHECK_NEAR(j->call<double>("viaInt", 3), 9.0);
  CHECK_NEAR(j->call<double>("half", 5), 2.5);
}

TEST(test_int_arg_widened_for_imported_double_function) {
  Run r = runMain("def double addd(double a, double b) { return a + b; }"
                  "emit_d(addd(1, 2));");
  CHECK_EQ(r.dbls, (std::vector<double>{3.0}));
}

TEST(test_same_local_names_in_different_functions) {
  auto j = load("def int f(int x) { int t; t = x + 1; return t; }"
                "def int g(int x) { int t; t = x * 10; return t; }");
  CHECK_EQ(j->call<int>("f", 1), 2);
  CHECK_EQ(j->call<int>("g", 1), 10);
  CHECK_EQ(j->call<int>("f", 5), 6);
}

TEST(test_import_then_define_with_same_signature) {
  auto j = load("import int f(int x); def int f(int x) { return x + 1; }");
  CHECK_EQ(j->call<int>("f", 1), 2);
}

TEST(test_identical_redeclaration_is_allowed) {
  CHECK_EQ(cerr_("import int g(int x); import int g(int x);"), std::string("<no error>"));
}

TEST(test_function_with_no_parameters_hand_built_ast) {
  // Built by hand: the parser currently cannot parse "()" prototypes.
  Nodes items;
  Nodes body;
  body.push_back(makeReturn(7));
  items.push_back(makeFunction(Type::Int, "seven", {}, std::move(body)));
  ASTProgram prog(std::move(items));

  CodeGen cg;
  cg.generate(prog);
  std::string ir = printIR(cg);
  CHECK_HAS(ir, "define i32 @seven()");

  Jit j(ir);
  CHECK_EQ(j.call<int>("seven"), 7);
}

// ===========================================================================
// Scoping
// ===========================================================================
TEST(test_inner_block_shadows_outer_variable) {
  auto j = load("def int f(int a) { int x; x = 1; if (a) { int x; x = 2; } return x; }");
  CHECK_EQ(j->call<int>("f", 1), 1);
  CHECK_EQ(j->call<int>("f", 0), 1);
}

TEST(test_inner_block_assigns_outer_variable) {
  auto j = load("def int h(int a) { int x; x = 1; if (a) { x = 2; } return x; }");
  CHECK_EQ(j->call<int>("h", 1), 2);
  CHECK_EQ(j->call<int>("h", 0), 1);
}

TEST(test_loop_body_can_see_outer_variables) {
  Run r = runMain("int total; int i; total = 0; i = 0;"
                  "while (i < 3) do total = total + 10; i = i + 1; done "
                  "emit_i(total);");
  CHECK_EQ(r.ints, (std::vector<int>{30}));
}

TEST(test_block_variable_not_visible_after_block) {
  CHECK_EQ(cerr_("if (1) { int t; t = 1; } emit_i(t);"),
           std::string("codegen error: undefined variable: t"));
  CHECK_EQ(cerr_("while (0) do int t; done emit_i(t);"),
           std::string("codegen error: undefined variable: t"));
}

TEST(test_functions_cannot_see_top_level_variables) {
  CHECK_EQ(cerr_("int g; g = 1; def int f(int x) { return g; }"),
           std::string("codegen error: undefined variable: g"));
}

TEST(test_top_level_cannot_see_function_locals) {
  CHECK_EQ(cerr_("def int f(int x) { int loc; loc = 1; return loc; } emit_i(loc);"),
           std::string("codegen error: undefined variable: loc"));
}

TEST(test_use_before_declaration) {
  CHECK_EQ(cerr_("x = 1; int x;"), std::string("codegen error: undefined variable: x"));
}

// ===========================================================================
// Semantic errors
// ===========================================================================
TEST(test_undefined_variable) {
  CHECK_EQ(cerr_("emit_i(zz);"), std::string("codegen error: undefined variable: zz"));
  CHECK_EQ(cerr_("zz = 1;"), std::string("codegen error: undefined variable: zz"));
}

TEST(test_undefined_function) {
  CHECK_EQ(cerr_("emit_i(nope(1));"),
           std::string("codegen error: call to undefined function 'nope'"));
}

TEST(test_wrong_argument_count) {
  const std::string def = "def int f(int x) { return x; } ";
  CHECK_EQ(cerr_(def + "emit_i(f(1, 2));"),
           std::string("codegen error: function 'f' expects 1 argument(s) but got 2"));
  CHECK_EQ(cerr_(def + "emit_i(f());"),
           std::string("codegen error: function 'f' expects 1 argument(s) but got 0"));
}

TEST(test_argument_type_mismatch) {
  CHECK_EQ(cerr_("def int f(int x) { return x; } emit_i(f(1.5));"),
           std::string("codegen error: argument type mismatch in call to 'f'"));
}

TEST(test_assigning_double_to_int_variable) {
  CHECK_EQ(cerr_("int i; i = 1.5;"),
           std::string("codegen error: cannot assign double to int variable: i"));
}

TEST(test_returning_double_from_int_function) {
  CHECK_EQ(cerr_("def int f(int x) { return 1.5; }"),
           std::string("codegen error: cannot return double, expected int"));
}

TEST(test_redefinition) {
  CHECK_EQ(cerr_("def int f(int x) { return 1; } def int f(int x) { return 2; }"),
           std::string("codegen error: redefinition of function 'f'"));
}

TEST(test_conflicting_declarations) {
  CHECK_EQ(cerr_("import int f(int x); def int f(int x, int y) { return x; }"),
           std::string("codegen error: conflicting declarations of 'f' with different "
                       "parameter counts"));
  CHECK_EQ(cerr_("import int f(int x); import int f(double x);"),
           std::string("codegen error: conflicting declarations of 'f' with different "
                       "parameters"));
  CHECK_EQ(cerr_("import int f(int x); import double f(int x);"),
           std::string("codegen error: conflicting declaration of 'f' with different "
                       "return type"));
}

TEST(test_duplicate_parameters) {
  CHECK_EQ(cerr_("def int f(int a, int a) { return a; }"),
           std::string("codegen error: duplicate parameter 'a' in function 'f'"));
  // same name, different types: caught when the body is generated
  CHECK_EQ(cerr_("def int f(int a, double a) { return 1; }"),
           std::string("codegen error: duplicate parameter 'a'"));
}

TEST(test_main_is_reserved) {
  CHECK_HAS(cerr_("def int main(int x) { return 1; }"),
            "'main' is reserved for top-level code and cannot be a function name");
  CHECK_HAS(cerr_("import int main(int x);"),
            "'main' is reserved for top-level code and cannot be a function name");
}

TEST(test_errors_are_runtime_errors_with_prefix) {
  std::istringstream ss("emit_i(undefined_name);");
  Parser p(std::make_unique<Tokenizer>(ss));
  auto prog = p.parse();
  CodeGen cg;
  bool threw = false;
  try {
    cg.generate(*prog);
  } catch (const std::runtime_error &e) {
    threw = true;
    CHECK(std::string(e.what()).rfind("codegen error: ", 0) == 0);
  }
  CHECK(threw);
}

TEST(test_return_outside_function_hand_built_ast) {
  Nodes items;
  items.push_back(makeReturn(1));
  ASTProgram prog(std::move(items));
  CHECK_EQ(generateError(prog),
           std::string("codegen error: 'return' outside of a function"));
}

// ===========================================================================
// Optimisation and object output
// ===========================================================================
TEST(test_optimize_preserves_behaviour) {
  auto j = load("def int sum(int n) {"
                "  int i; int s; i = 1; s = 0;"
                "  while (i < n + 1) do s = s + i; i = i + 1; done"
                "  return s;"
                "}"
                "def int fact(int n) { if (n < 2) { return 1; } return n * fact(n - 1); }"
                "def double half(int x) { return x / 2; }",
                /*optimize=*/true);
  CHECK_EQ(j->call<int>("sum", 10), 55);
  CHECK_EQ(j->call<int>("sum", 0), 0);
  CHECK_EQ(j->call<int>("fact", 6), 720);
  CHECK_NEAR(j->call<double>("half", 5), 2.5);
}

TEST(test_optimize_preserves_top_level_behaviour) {
  Run r = runMain("int i; i = 0; while (i < 3) do emit_i(i * i); i = i + 1; done", true);
  CHECK_EQ(r.exitCode, 0);
  CHECK_EQ(r.ints, (std::vector<int>{0, 1, 4}));
}

TEST(test_optimize_removes_stack_slots) {
  const std::string src = "def int f(int x) { return x + 1; }";
  Compiled plain = compile(src, false);
  Compiled opt = compile(src, true);
  CHECK(plain.ok && opt.ok);
  CHECK_HAS(plain.ir, "alloca");
  CHECK_NOT_HAS(opt.ir, "alloca");
}

TEST(test_emit_object_writes_object_file) {
  std::istringstream ss("def int f(int x) { return x + 1; } int a; a = f(1);");
  Parser p(std::make_unique<Tokenizer>(ss));
  auto prog = p.parse();
  CodeGen cg;
  cg.generate(*prog);
  cg.optimize();

  std::filesystem::path path = std::filesystem::temp_directory_path() / "test_codegen_out.o";
  std::filesystem::remove(path);
  cg.emitObject(path.string());

  CHECK(std::filesystem::exists(path));
  std::error_code ec;
  CHECK(std::filesystem::file_size(path, ec) > 0);
#ifdef __linux__
  std::ifstream in(path, std::ios::binary);
  char magic[4] = {0, 0, 0, 0};
  in.read(magic, 4);
  CHECK(magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F');
#endif
  std::filesystem::remove(path);
}

// ===========================================================================
// Known issues in codegen.cpp
//
// Each test below asserts the behaviour one would expect and currently FAILS.
// See the notes above each test.
// ===========================================================================

// Comparisons on ints produce an i1, which is never widened, so mixing it
// with int arithmetic builds an ill-typed `add i1, i32` and the verifier
// rejects the function.
TEST(test_known_bug_comparison_result_in_arithmetic) {
  auto j = load("def int f(int a, int b) { return (a < b) + 1; }");
  CHECK_EQ(j->call<int>("f", 1, 2), 2);
  CHECK_EQ(j->call<int>("f", 2, 1), 1);
}

// `exitBB` is never reset after a function is generated, so a stale block
// from the previous function makes a top-level `return` look legal. (Not
// reachable through the parser, which rejects it first.)
TEST(test_known_bug_top_level_return_after_function) {
  Nodes body;
  body.push_back(makeReturn(1));
  Nodes items;
  items.push_back(makeFunction(Type::Int, "f", {{Type::Int, "x"}}, std::move(body)));
  items.push_back(makeReturn(2));
  ASTProgram prog(std::move(items));
  CHECK_EQ(generateError(prog),
           std::string("codegen error: 'return' outside of a function"));
}

// ASTDeclaration ignores whether the name was already declared in the same
// scope (the `inserted` flag is unused), so `int x; int x;` compiles and the
// second declaration is silently unreachable. (Assumes this should be an error.)
TEST(test_known_bug_duplicate_declaration_in_same_scope) {
  Compiled c = compile("int x; int x;");
  CHECK(!c.ok);
}

// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
int main() {
  llvm::InitializeNativeTarget();
  llvm::InitializeNativeTargetAsmPrinter();

  int failedTests = 0;
  for (const TestCase &t : registry()) {
    g_currentTest = t.name;
    int before = g_failures;
    try {
      t.fn();
    } catch (const std::exception &e) {
      ++g_failures;
      std::cerr << "  FAIL [" << t.name << "] unexpected exception: " << e.what() << "\n";
    }
    bool ok = (g_failures == before);
    if (!ok) ++failedTests;
    std::cout << (ok ? "[ PASS ] " : "[ FAIL ] ") << t.name << std::endl;
  }
  std::cout << "\n" << (registry().size() - failedTests) << "/"
            << registry().size() << " tests passed (" << g_checks
            << " checks, " << g_failures << " failed)\n";
  return g_failures == 0 ? 0 : 1;
}
