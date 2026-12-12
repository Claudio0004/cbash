// Parses a cbash source file and pretty-prints the resulting AST as a tree.
// Build (from the project root):
//   g++ tools/print_ast.cpp src/parser.cpp src/tokenizer.cpp -o exe/print_ast
//
// Usage:
//   ./print_ast examples/foo.cb
//   ./print_ast -              # read from standard input


#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#include "../src/ast.h"
#include "../src/parser.h"
#include "../src/tokenizer.h"

class TreePrinter : public Visitor {
public:
  explicit TreePrinter(std::ostream &os) : os(os) {}

  void print(ASTNode &root) {
    prefix.clear();
    root.accept(*this);
  }

  void visit(ASTProgram &n) override {
    head("Program");

    for (size_t i = 0; i < n.items.size(); ++i)
      child("", *n.items[i], i + 1 == n.items.size());
  }

  void visit(ASTFunction &n) override {
    head("Function");

    child("", *n.proto, false);
    child("body: ", *n.body, true);
  }

  void visit(ASTPrototype &n) override {
    std::string s = "Prototype ";
    s += std::string(typeToString(n.type)) + " ";
    s += n.name + "(";

    for (size_t i = 0; i < n.args.size(); ++i) {
      if (i > 0)
        s += ", ";

      s += typeToString(n.args[i].first);
      s += " ";
      s += n.args[i].second;
    }

    head(s + ")");
  }

  void visit(ASTImport &n) override {
    head("Import");
    child("", *n.proto, true);
  }

  void visit(ASTBlock &n) override {
    head("Block");

    for (size_t i = 0; i < n.statements.size(); ++i)
      child("", *n.statements[i], i + 1 == n.statements.size());
  }

  void visit(ASTIf &n) override {
    head("If");

    child("cond: ", *n.cond, false);
    child("then: ", *n.then, !n.elseBranch);

    if (n.elseBranch)
      child("else: ", *n.elseBranch, true);
  }

  void visit(ASTWhile &n) override {
    head("While");

    child("cond: ", *n.cond, false);
    child("body: ", *n.block, true);
  }

  void visit(ASTReturn &n) override {
    head("Return");
    child("", *n.val, true);
  }

  void visit(ASTBinaryOp &n) override {
    head(std::string("BinaryOp ") + opSymbol(n.op));

    child("", *n.lhs, false);
    child("", *n.rhs, true);
  }

  void visit(ASTUnaryOp &n) override {
    head(std::string("UnaryOp ") + unarySymbol(n.op));
    child("", *n.operand, true);
  }

  void visit(ASTNum &n) override {
    head("Num " + numToString(n.num));
  }

  void visit(ASTVar &n) override {
    head("Var " + n.name);
  }

  void visit(ASTCall &n) override {
    head("Call " + n.fname);

    for (size_t i = 0; i < n.args.size(); ++i)
      child("arg: ", *n.args[i], i + 1 == n.args.size());
  }

  void visit(ASTDeclaration &n) override {
    head(std::string("Declaration ") + typeToString(n.type) + " " + n.name);
  }

private:
  std::ostream &os;
  std::string prefix;

  // Type formatting
  static const char *typeToString(Type type) {
    switch (type) {
      case Type::Int:    return "int";
      case Type::Double: return "double";
    }

    return "?";
  }

  // Binary operators
  static const char *opSymbol(BinOp op) {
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

  // Unary operators
  static const char *unarySymbol(UnOp op) {
    switch (op) {
      case UnOp::Neg: return "-";
      case UnOp::Not: return "!";
    }

    return "?";
  }

  // Print current node
  void head(const std::string &text) {
    os << text << "\n";
  }

  // Print child node with tree connectors
  void child(const std::string &label, ASTNode &node, bool last) {
    os << prefix << (last ? "└─ " : "├─ ") << label;

    std::string saved = prefix;
    prefix += last ? "   " : "│  ";

    node.accept(*this);

    prefix = saved;
  }

  // Format numeric literals
  static std::string numToString(double v) {
    std::string s = std::to_string(v);

    if (s.find('.') != std::string::npos) {
      while (s.back() == '0')
        s.pop_back();

      if (s.back() == '.')
        s.pop_back();
    }

    return s;
  }
};

static int run(std::istream &in) {
  try {
    Parser parser(std::make_unique<Tokenizer>(in));

    auto program = parser.parse();

    TreePrinter(std::cout).print(*program);

    return 0;
  }
  catch (const std::runtime_error &e) {
    std::cerr << "parse error: " << e.what() << "\n";
    return 1;
  }
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::cerr << "usage: " << argv[0] << " <file.cb | ->\n";
    return 2;
  }

  std::string path = argv[1];

  if (path == "-")
    return run(std::cin);

  std::ifstream file(path);

  if (!file) {
    std::cerr << "error: cannot open '" << path << "'\n";
    return 2;
  }

  return run(file);
}
