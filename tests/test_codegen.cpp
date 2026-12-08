// tests/test_codegen.cpp
//
// Checks the LLVM IR produced by CodeGen. No runtime and no print function are
// needed: every check works on the IR itself.
//
// Build (from the project root; see the notes at the bottom for the flags):
//   g++ -std=c++17 $(llvm-config --cxxflags) -fexceptions -frtti tests/test_codegen.cpp src/codegen.cpp src/parser.cpp src/tokenizer.cpp -o test_codegen $(llvm-config --ldflags --libs core asmparser --system-libs)
//
// Every valid program goes through four checks:
//   1. generate() succeeds. It already runs llvm::verifyModule internally.
//   2. The printed IR is parsed again by LLVM's own IR parser.
//   3. The re-parsed module passes the verifier too.
//   4. Structural expectations hold (see Expect below).
// Invalid programs must be rejected with a "codegen error" message.

#include <cstdio>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "llvm/AsmParser/Parser.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"

#include "../src/ast.h"
#include "../src/codegen.h"
#include "../src/parser.h"
#include "../src/tokenizer.h"

// ---------------------------------------------------------------------------
// Compiling and validating
// ---------------------------------------------------------------------------

// Source text -> printed IR. Throws std::runtime_error on any parse or codegen error.
static std::string compile(const std::string &src) {
  std::istringstream in(src);  // must outlive the tokenizer
  Parser parser(std::make_unique<Tokenizer>(in));
  std::unique_ptr<ASTProgram> program = parser.parse();

  CodeGen cg;
  cg.generate(*program);

  std::string ir;
  llvm::raw_string_ostream os(ir);
  cg.print(os);
  os.flush();
  return ir;
}

// Parses the printed IR with a fresh context and verifies it again.
// Returns "" if everything is fine, otherwise a description of the problem.
static std::string roundTrip(const std::string &ir) {
  llvm::LLVMContext context;
  llvm::SMDiagnostic diag;
  std::unique_ptr<llvm::Module> m = llvm::parseAssemblyString(ir, diag, context);
  if (!m)
    return "printed IR does not parse: " + diag.getMessage().str();

  std::string errors;
  llvm::raw_string_ostream os(errors);
  if (llvm::verifyModule(*m, &os))
    return "re-parsed IR fails verification:\n" + os.str();
  return "";
}

// ---------------------------------------------------------------------------
// Structural expectations
// ---------------------------------------------------------------------------

// "Exactly `count` lines of the scope contain all of `parts`."
//   scope: "" for the whole module, "main" for top-level code, or a function name
//   count: -1 means "at least one line"; 0 means "no such line"
struct Expect {
  std::string scope;
  std::vector<std::string> parts;
  int count;
};

static Expect E(std::string scope, std::vector<std::string> parts, int count = -1) {
  return Expect{std::move(scope), std::move(parts), count};
}

// The text of one function (from its "define" line to its closing brace).
static std::string scopeText(const std::string &ir, const std::string &scope) {
  if (scope.empty())
    return ir;
  std::string key = scope == "main" ? "define i32 @main(" : "define double @" + scope + "(";
  size_t begin = ir.find(key);
  if (begin == std::string::npos)
    return "";
  size_t end = ir.find("\n}", begin);
  return end == std::string::npos ? ir.substr(begin) : ir.substr(begin, end - begin);
}

static int countLines(const std::string &text, const std::vector<std::string> &parts) {
  std::istringstream lines(text);
  std::string line;
  int n = 0;
  while (std::getline(lines, line)) {
    bool all = true;
    for (const std::string &p : parts) {
      if (line.find(p) == std::string::npos) {
        all = false;
        break;
      }
    }
    if (all) ++n;
  }
  return n;
}

// Returns "" if the expectation holds, otherwise a description of the failure.
static std::string checkExpect(const std::string &ir, const Expect &e) {
  std::string where = e.scope.empty() ? "module" : "function '" + e.scope + "'";
  std::string text = scopeText(ir, e.scope);
  if (text.empty())
    return where + " not found in the IR";

  int n = countLines(text, e.parts);
  bool ok = e.count < 0 ? n >= 1 : n == e.count;
  if (ok)
    return "";

  std::string what;
  for (size_t i = 0; i < e.parts.size(); ++i)
    what += (i ? "  +  " : "") + std::string("\"") + e.parts[i] + "\"";
  std::string wanted = e.count < 0 ? "at least one" : std::to_string(e.count);
  return "in " + where + ": expected " + wanted + " line(s) containing " + what +
         ", found " + std::to_string(n);
}

// LLVM prints doubles like 7.000000e+00 (for values that are exact in decimal).
static std::string D(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.6e", v);
  return buf;
}

struct IRCase {
  const char *name;
  std::string src;
  std::vector<Expect> expects;
};

// IRBuilder folds constant arithmetic while building, so "x = <const expr>;"
// must store the final value directly. This checks precedence, associativity,
// unary operators and comparisons without needing to run anything.
static IRCase folded(const char *name, const std::string &expr, double value) {
  return IRCase{name, "x = " + expr + ";",
                {E("main", {"store double " + D(value), "ptr @var.x,"}, 1)}};
}

struct ErrCase {
  const char *name;
  std::string src;
  std::string fragment;  // must appear in the error message
};

// ---------------------------------------------------------------------------
// Test cases
// ---------------------------------------------------------------------------

int main() {
  std::vector<IRCase> cases = {
    // --- the module itself -------------------------------------------------
    {"empty program", "",
      {E("", {"define i32 @main()"}, 1), E("main", {"ret i32 0"}, 1)}},
    {"globals are created once", "a = 1; a = 2; b = a;",
      {E("", {"@var.a = internal global double"}, 1),
       E("", {"@var.b = internal global double"}, 1)}},
    {"variable named like a function", "def f() { return 1; } f = 2;",
      {E("", {"@var.f = internal global double"}, 1), E("", {"define double @f("}, 1)}},
    {"variable named main", "main = 1;",
      {E("", {"@var.main = internal global double"}, 1), E("", {"define i32 @main()"}, 1)}},

    // --- constant folding: precedence, associativity, unary, comparison ----
    folded("mul before add",          "1 + 2 * 3",         7),
    folded("parentheses",             "(1 + 2) * 3",       9),
    folded("add after mul",           "2 * 3 + 4 * 5",     26),
    folded("sub after mul",           "10 - 2 * 3",        4),
    folded("sub is left associative", "10 - 4 - 3",        3),
    folded("div is left associative", "8 / 2 / 2",         2),
    folded("decimal literal",         "2.5 * 2",           5),
    folded("unary minus",             "-2 + 5",            3),
    folded("double unary minus",      "- -4",              4),
    folded("binary then unary minus", "1 - -1",            2),
    folded("not zero",                "!0",                1),
    folded("not non-zero",            "!5",                0),
    folded("less true",               "1 < 2",             1),
    folded("less false",              "2 < 1",             0),
    folded("add binds tighter than <", "1 + 2 < 4",        1),
    folded("add on the right of <",   "3 < 1 + 1",         0),
    folded("not of comparison",       "!(1 < 2)",          0),

    // --- assignment and variables ------------------------------------------
    {"chained assignment", "a = b = 3;",
      {E("main", {"store double " + D(3), "ptr @var.b,"}, 1),
       E("main", {"store double " + D(3), "ptr @var.a,"}, 1)}},
    {"read after write", "a = 1; b = a + 2;",
      {E("main", {"load double", "ptr @var.a,"}),
       E("main", {"fadd double"}, 1)}},
    {"unary on a variable", "x = 1; y = -x; z = !x;",
      {E("main", {"fneg double"}, 1), E("main", {"fcmp oeq double"}, 1),
       E("main", {"uitofp i1"}, 1)}},
    {"comparison on variables", "a = 1; b = 2; c = a < b;",
      {E("main", {"fcmp olt double"}, 1), E("main", {"uitofp i1"}, 1)}},

    // --- functions ----------------------------------------------------------
    {"simple function", "def add(a, b) { return a + b; }",
      {E("", {"define double @add(double %a, double %b)"}, 1),
       E("add", {"%retval = alloca double"}, 1),
       E("add", {"%a.saved = alloca double"}, 1),
       E("add", {"%b.saved = alloca double"}, 1),
       E("add", {"exit:"}, 1),
       E("add", {"ret double"}, 1),
       E("add", {"fadd double"}, 1),
       E("add", {"br label %exit"}, 1),
       // a parameter global is written twice: bound on entry, restored on exit
       E("add", {"store double", "ptr @var.a,"}, 2),
       E("add", {"store double", "ptr @var.b,"}, 2),
       // retval: the default 0.0 plus the returned value
       E("add", {"store double", "ptr %retval"}, 2)}},
    {"function without return", "def f() { }",
      {E("f", {"store double " + D(0), "ptr %retval"}, 1),
       E("f", {"ret double"}, 1), E("f", {"br label %exit"}, 1)}},
    {"three parameters", "def f(a, b, c) { return a + b + c; }",
      {E("", {"define double @f(double %a, double %b, double %c)"}, 1),
       E("f", {".saved = alloca double"}, 3), E("f", {" = alloca double"}, 4)}},
    {"assignment to a parameter", "def f(a) { a = a + 1; return a; }",
      // bind + assignment + restore
      {E("f", {"store double", "ptr @var.a,"}, 3)}},
    {"local variable is not saved", "def f() { x = 1; return x; }",
      {E("f", {".saved"}, 0), E("f", {" = alloca double"}, 1)}},
    {"dead code after return", "def f() { return 1; return 2; }",
      {E("f", {"store double " + D(1), "ptr %retval"}, 1),
       E("f", {"store double " + D(2), "ptr %retval"}, 0),
       E("f", {"ret double"}, 1)}},

    // --- calls and declarations ---------------------------------------------
    {"nested calls", "def add(a, b) { return a + b; } x = add(add(1, 2), 3);",
      {E("main", {"call double @add("}, 2)}},
    {"call before definition", "def a() { return b(); } def b() { return 1; }",
      {E("a", {"call double @b()"}, 1)}},
    {"recursion", "def fact(n) { if (n < 2) { return 1; } return n * fact(n - 1); }",
      {E("fact", {"call double @fact(double"}, 1), E("fact", {"ret double"}, 1)}},
    {"import", "import print(x);",
      {E("", {"declare double @print(double"}, 1)}},
    {"call before import", "g(1); import g(a);",
      {E("", {"declare double @g(double"}, 1), E("main", {"call double @g("}, 1)}},
    {"repeated import", "import f(a); import f(a);",
      {E("", {"declare double @f(double"}, 1)}},
    {"import then definition", "import f(a); def f(a) { return a; }",
      {E("", {"define double @f(double"}, 1), E("", {"declare double @f"}, 0)}},

    // --- dynamic scoping ----------------------------------------------------
    {"callee reads the caller's binding",
      "a = 1; def show() { return a; } def f(a) { return show(); } f(2);",
      {E("show", {"load double", "ptr @var.a,"}),
       E("show", {"store double", "ptr @var.a,"}, 0),     // show never writes a
       E("f", {"store double", "ptr @var.a,"}, 2),        // bind and restore
       E("main", {"call double @f("}, 1)}},

    // --- control flow -------------------------------------------------------
    {"return inside if", "def sign(a) { if (a < 0) { return 0 - 1; } return 1; }",
      {E("sign", {"ret double"}, 1),                       // a single exit
       E("sign", {"br i1", "label %then", "label %ifcont"}, 1),
       E("sign", {"then:"}, 1), E("sign", {"ifcont:"}, 1),
       E("sign", {"br label %exit"}, 2),
       E("sign", {"store double " + D(-1), "ptr %retval"}, 1)}},
    {"both branches return", "def f(a) { if (a) { return 1; } else { return 2; } return 3; }",
      {E("f", {"ret double"}, 1), E("f", {"else:"}, 1), E("f", {"ifcont:"}, 1)}},
    {"elif chain",
      "def f(a) { if (a < 1) { return 1; } elif (a < 2) { return 2; } else { return 3; } }",
      {E("f", {"br i1"}, 2), E("f", {"ret double"}, 1)}},
    {"if without else", "def f(a) { if (a) { a = 1; } return a; }",
      {E("f", {"else:"}, 0), E("f", {"br i1", "label %then", "label %ifcont"}, 1)}},
    {"while loop", "def f(n) { while (n < 10) do n = n + 1; done return n; }",
      {E("f", {"while.cond:"}, 1), E("f", {"while.body:"}, 1), E("f", {"while.end:"}, 1),
       E("f", {"br label %while.cond"}, 2),               // entry and back edge
       E("f", {"br i1", "label %while.body", "label %while.end"}, 1),
       E("f", {"ret double"}, 1)}},
    {"return inside while", "def f(n) { while (1) do return n; done return 0; }",
      {E("f", {"ret double"}, 1), E("f", {"br label %while.cond"}, 1)}},
    {"while with nested if",
      "def f(n) { s = 0; while (n < 10) do if (n < 5) { s = s + 1; } n = n + 1; done return s; }",
      {E("f", {"ret double"}, 1), E("f", {"then:"}, 1), E("f", {"while.cond:"}, 1)}},
    {"top-level control flow",
      "a = 3; if (a < 5) { a = 1; } while (a < 3) do a = a + 1; done",
      {E("main", {"then:"}, 1), E("main", {"ifcont:"}, 1),
       E("main", {"while.cond:"}, 1), E("main", {"ret i32 0"}, 1)}},
  };

  std::vector<ErrCase> errCases = {
    {"undefined function",        "f(1);",                                   "undefined function 'f'"},
    {"undefined inside function", "def f() { return g(); }",                 "undefined function 'g'"},
    {"too many arguments",        "def f(a) { return a; } f(1, 2);",         "expects 1 argument(s) but got 2"},
    {"too few arguments",         "def f(a) { return a; } f();",             "expects 1 argument(s) but got 0"},
    {"wrong arity in recursion",  "def f(a) { return f(a, a); }",            "expects 1 argument(s) but got 2"},
    {"function redefinition",     "def f() { return 1; } def f() { return 2; }", "redefinition of function 'f'"},
    {"def conflicts with import", "import f(a); def f(a, b) { return a; }",  "conflicting declarations of 'f'"},
    {"conflicting imports",       "import f(a); import f(a, b);",            "conflicting declarations of 'f'"},
    {"duplicate parameter",       "def f(a, a) { return a; }",               "duplicate parameter 'a' in function 'f'"},
    {"main as a function",        "def main() { return 1; }",                "'main' is reserved"},
    {"main as an import",         "import main(a);",                         "'main' is reserved"},
  };

  int failed = 0;
  int total = 0;

  // --- valid programs -------------------------------------------------------
  for (const IRCase &c : cases) {
    ++total;
    std::string problem;
    std::string ir;

    try {
      ir = compile(c.src);
    } catch (const std::runtime_error &e) {
      problem = std::string("unexpected error: ") + e.what();
    }

    if (problem.empty())
      problem = roundTrip(ir);

    if (problem.empty()) {
      for (const Expect &e : c.expects) {
        problem = checkExpect(ir, e);
        if (!problem.empty()) break;
      }
    }

    if (problem.empty()) {
      std::cout << "PASS  " << c.name << "\n";
    } else {
      ++failed;
      std::cout << "FAIL  " << c.name << "\n"
                << "      source:  " << c.src << "\n"
                << "      problem: " << problem << "\n";
      if (!ir.empty())
        std::cout << "      --- IR ---\n" << ir << "      ----------\n";
    }
  }

  // --- invalid programs -----------------------------------------------------
  for (const ErrCase &c : errCases) {
    ++total;
    std::string got = "<no error>";
    try {
      compile(c.src);
    } catch (const std::runtime_error &e) {
      got = e.what();
    }

    bool ok = got.find("codegen error") != std::string::npos &&
              got.find(c.fragment) != std::string::npos;
    if (ok) {
      std::cout << "PASS  error: " << c.name << "\n";
    } else {
      ++failed;
      std::cout << "FAIL  error: " << c.name << "\n"
                << "      source:   " << c.src << "\n"
                << "      expected: codegen error ... " << c.fragment << "\n"
                << "      got:      " << got << "\n";
    }
  }

  std::cout << "\n" << (total - failed) << "/" << total << " passed\n";
  return failed == 0 ? 0 : 1;
}

// Notes
//  - llvm-config --cxxflags often contains -fno-exceptions and -fno-rtti, but
//    the parser throws and uses dynamic_cast, and so does codegen.cpp. The
//    -fexceptions -frtti that follow override them (the last flag wins).
//  - The constant-folding cases rely on IRBuilder's default folder. If you
//    ever switch the builder to NoFolder, those expectations must change.
//  - The structural checks match lines of text, so they depend on LLVM's
//    printing (block labels like "then:", names like %retval). They were
//    written for LLVM 17-19 with opaque pointers ("ptr").
