#pragma once

#include<string>
#include<memory>
#include<vector>

class ASTProgram; class ASTFunction; class ASTPrototype;
class ASTImport; class ASTBlock; class ASTIf; class ASTWhile;
class ASTReturn; class ASTBinaryOp; class ASTUnaryOp;
class ASTNum; class ASTVar; class ASTCall; class ASTDeclaration;

enum class BinOp { Assign, Less, Add, Sub, Mul, Div };
enum class UnOp  { Neg, Not };
enum class Type {Int, Double};

class Visitor {
public:
  virtual void visit(ASTProgram &n) = 0;
  virtual void visit(ASTFunction &n) = 0;
  virtual void visit(ASTPrototype &n) = 0;
  virtual void visit(ASTImport &n) = 0;
  virtual void visit(ASTBlock &n) = 0;
  virtual void visit(ASTIf &n) = 0;
  virtual void visit(ASTWhile &n) = 0;
  virtual void visit(ASTReturn &n) = 0;
  virtual void visit(ASTBinaryOp &n) = 0;
  virtual void visit(ASTUnaryOp &n) = 0;
  virtual void visit(ASTNum &n) = 0;
  virtual void visit(ASTVar &n) = 0;
  virtual void visit(ASTCall &n) = 0;
  virtual void visit(ASTDeclaration &n) = 0;

  virtual ~Visitor() = default;
};

class ASTNode {
public:
  virtual void accept(Visitor &v) = 0;
  virtual ~ASTNode() = default;
};

class ASTProgram : public ASTNode{
public:
  std::vector<std::unique_ptr<ASTNode>> items;

  ASTProgram(std::vector<std::unique_ptr<ASTNode>> items)
    : items(std::move(items)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTFunction : public ASTNode{
public:
  std::unique_ptr<ASTPrototype> proto;
  std::unique_ptr<ASTBlock> body;

  ASTFunction(std::unique_ptr<ASTPrototype> proto, std::unique_ptr<ASTBlock> body)
    : proto(std::move(proto)), body(std::move(body)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTPrototype : public ASTNode{
public:
  Type type;
  std::string name;
  std::vector<std::pair<Type, std::string>> args;

  ASTPrototype(Type type, const std::string name, std::vector<std::pair<Type, std::string>> args)
    : type(type), name(name), args(std::move(args)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTImport : public ASTNode{
public:
  std::unique_ptr<ASTPrototype> proto;

  ASTImport(std::unique_ptr<ASTPrototype> proto)
    : proto(std::move(proto)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTBlock : public ASTNode{
public:
  std::vector<std::unique_ptr<ASTNode>> statements;

  ASTBlock(std::vector<std::unique_ptr<ASTNode>> stmnts)
    : statements(std::move(stmnts)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTIf : public ASTNode{
public:
  std::unique_ptr<ASTNode> cond;
  std::unique_ptr<ASTBlock> then;
  std::unique_ptr<ASTNode> elseBranch; //nullptr, ASTBlock or ASTIf

  ASTIf(std::unique_ptr<ASTNode> cond, std::unique_ptr<ASTBlock> then, std::unique_ptr<ASTNode> elseBranch)
    : cond(std::move(cond)), then(std::move(then)), elseBranch(std::move(elseBranch)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTWhile : public ASTNode{
public:
  std::unique_ptr<ASTNode> cond;
  std::unique_ptr<ASTBlock> block;

  ASTWhile(std::unique_ptr<ASTNode> cond, std::unique_ptr<ASTBlock> block)
    : cond(std::move(cond)), block(std::move(block)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTReturn : public ASTNode{
public:
  std::unique_ptr<ASTNode> val;

  ASTReturn(std::unique_ptr<ASTNode> val) : val(std::move(val)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTBinaryOp : public ASTNode{
public:
  BinOp op;
  std::unique_ptr<ASTNode> lhs;
  std::unique_ptr<ASTNode> rhs;

  ASTBinaryOp(BinOp op, std::unique_ptr<ASTNode> lhs, std::unique_ptr<ASTNode> rhs)
    : op(op), lhs(std::move(lhs)), rhs(std::move(rhs)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTUnaryOp : public ASTNode{
public:
  UnOp op;
  std::unique_ptr<ASTNode> operand;

  ASTUnaryOp(UnOp op, std::unique_ptr<ASTNode> operand)
    : op(op), operand(std::move(operand)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTNum : public ASTNode{
public:
  double num;

  ASTNum(double num) : num(num){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTVar : public ASTNode{
public:
  std::string name;

  ASTVar(const std::string name)
  : name(name){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTCall : public ASTNode{
public:
  std::string fname;
  std::vector<std::unique_ptr<ASTNode>> args;

  ASTCall(const std::string fname, std::vector<std::unique_ptr<ASTNode>> args)
    : fname(fname), args(std::move(args)){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};

class ASTDeclaration : public ASTNode{
public:
  Type type;
  std::string name;

  ASTDeclaration(Type type, const std::string name) : type(type), name(name){}

  void accept(Visitor &v) override {
    v.visit(*this);
  }
};
