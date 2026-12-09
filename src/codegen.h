#pragma once

#include <string>

#include "ast.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"

#include "llvm/Support/raw_ostream.h"

// Generates LLVM IR from the AST.
//
// Every cbash value is a double, so every function has type double(double...).
// Variables use dynamic scoping through shallow binding: each variable name is
// one global double, and a function saves and restores its parameters' globals
// around its body.
//
// Top-level statements are collected into a synthesized `i32 main()`.
class CodeGen : public Visitor {
public:
  CodeGen();

  // Generates the whole program and verifies the module.
  // Throws std::runtime_error on semantic errors or invalid IR.
  void generate(ASTProgram &program);

  // Prints the textual IR (what ends up in a .ll file).
  void print(llvm::raw_ostream &os) const;

  // Code optimization and .o file generation
  void optimize();
  void emitObject(const std::string &filename);

  void visit(ASTProgram &n) override;
  void visit(ASTFunction &n) override;
  void visit(ASTPrototype &n) override;
  void visit(ASTImport &n) override;
  void visit(ASTBlock &n) override;
  void visit(ASTIf &n) override;
  void visit(ASTWhile &n) override;
  void visit(ASTReturn &n) override;
  void visit(ASTBinaryOp &n) override;
  void visit(ASTUnaryOp &n) override;
  void visit(ASTNum &n) override;
  void visit(ASTVar &n) override;
  void visit(ASTCall &n) override;

private:
  llvm::LLVMContext ctx;
  llvm::Module mod;
  llvm::IRBuilder<> builder;
  llvm::Type *dbl;

  // Results of visits. Expression nodes set lastValue, prototypes set
  // lastFunction. Statement nodes leave both untouched.
  llvm::Value *lastValue = nullptr;
  llvm::Function *lastFunction = nullptr;

  // State of the function currently being generated (null while in main).
  llvm::AllocaInst *retSlot = nullptr;
  llvm::BasicBlock *exitBB = nullptr;

  // Create analysis managers
  llvm::LoopAnalysisManager loopAM;
  llvm::FunctionAnalysisManager funcAM;
  llvm::CGSCCAnalysisManager CGAM;
  llvm::ModuleAnalysisManager modAM;

  // Create PassBuilder
  llvm::PassBuilder passBuilder;

  // Helpers
  llvm::Value *gen(ASTNode &n);
  bool terminated() const;
  void startBlock(llvm::BasicBlock *bb, llvm::Function *fn);
  llvm::Value *toBool(llvm::Value *v);
  llvm::GlobalVariable *getVarGlobal(const std::string &name);
  llvm::AllocaInst *entryAlloca(llvm::Function *fn, const std::string &name);
};
