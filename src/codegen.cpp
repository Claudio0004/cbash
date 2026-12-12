#include "codegen.h"

#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Verifier.h"

#include "llvm/IR/LegacyPassManager.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Target/TargetOptions.h"
#include "llvm/TargetParser/Host.h"

namespace {

[[noreturn]] void error(const std::string &msg) {
  throw std::runtime_error("codegen error: " + msg);
}

}  // namespace

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

CodeGen::CodeGen()
    : mod("cbash", ctx),
      builder(ctx),
      dbl(llvm::Type::getDoubleTy(ctx)),
      integer(llvm::Type::getInt32Ty(ctx)) {}

void CodeGen::generate(ASTProgram &program) {
  program.accept(*this);

  std::string errors;
  llvm::raw_string_ostream os(errors); // llvm's output stream to string
  if (llvm::verifyModule(mod, &os)) // checks the validity of the module
    error("invalid module:\n" + os.str());
}

// Prints the textual IR
void CodeGen::print(llvm::raw_ostream &os) const { mod.print(os, nullptr); }

// Optimize
void CodeGen::optimize(){
  passBuilder.registerModuleAnalyses(modAM);
  passBuilder.registerCGSCCAnalyses(CGAM);
  passBuilder.registerFunctionAnalyses(funcAM);
  passBuilder.registerLoopAnalyses(loopAM);

  // Connect analysis managers
  passBuilder.crossRegisterProxies(loopAM, funcAM, CGAM, modAM);

  // Create an O2 optimization pipeline
  llvm::ModulePassManager modPM = passBuilder.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O2);

  // Run optimizations
  modPM.run(mod, modAM);
}

void CodeGen::emitObject(const std::string &filename){
  llvm::InitializeNativeTarget();
  llvm::InitializeNativeTargetAsmPrinter();

  std::string triple = llvm::sys::getDefaultTargetTriple();
  std::string err;
  const llvm::Target *target = llvm::TargetRegistry::lookupTarget(triple, err);
  if (!target) error(err);

  llvm::TargetMachine *tm = target->createTargetMachine(triple, "generic", "", llvm::TargetOptions(), llvm::Reloc::PIC_);

  mod.setTargetTriple(triple);
  mod.setDataLayout(tm->createDataLayout());

  std::error_code ec;
  llvm::raw_fd_ostream out(filename, ec, llvm::sys::fs::OF_None);

  llvm::legacy::PassManager pm;
  tm->addPassesToEmitFile(pm, out, nullptr, llvm::CodeGenFileType::ObjectFile);
  pm.run(mod);
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Generates an expression and returns its value.
llvm::Value *CodeGen::gen(ASTNode &n) {
  lastValue = nullptr;
  n.accept(*this);
  if (!lastValue)
    error("internal: expression produced no value");
  return lastValue;
}

void CodeGen::makeScope(){
  Scope *scope = new Scope{};
  scope->parent = currScope;
  currScope->children.push_back(scope);

  currScope = scope;
}

void CodeGen::exitScope(){
  if (!currScope->parent) error("internal: scoping error");
  currScope = currScope->parent;
}

llvm::Value* CodeGen::lookup(const std::string &name) {
    Scope *scope = currScope;

    while (scope) {
        auto it = scope->symTable.find(name);

        if (it != scope->symTable.end()) {
            return it->second;
        }

        scope = scope->parent;
    }

    return nullptr;
}

llvm::Type *CodeGen::getLLVMType(Type type) {
    switch (type) {
        case Type::Int:
            return llvm::Type::getInt32Ty(ctx);

        case Type::Double:
            return llvm::Type::getDoubleTy(ctx);
    }

    error("unknown type");
}

bool CodeGen::terminated() const {
  return builder.GetInsertBlock()->getTerminator() != nullptr;
}

// Appends bb to fn and makes it the current insertion block.
void CodeGen::startBlock(llvm::BasicBlock *bb, llvm::Function *fn) {
  bb->insertInto(fn);
  builder.SetInsertPoint(bb);
}

// double/int -> i1 (true when the value is non-zero), for branch conditions.
llvm::Value *CodeGen::toBool(llvm::Value *v) {
  if (v->getType()->isIntegerTy(1))
    return v;

  if (v->getType()->isDoubleTy())
    return builder.CreateFCmpONE(v, llvm::ConstantFP::get(dbl, 0.0), "cond");

  if (v->getType()->isIntegerTy())
    return builder.CreateICmpNE(v, llvm::ConstantInt::get(integer, 0), "cond");

  error("unknown type for variable");
}

// ---------------------------------------------------------------------------
// Program
// ---------------------------------------------------------------------------

void CodeGen::visit(ASTProgram &n) {
  // Pass 0: declare every function and import, so calls can precede definitions.
  for (auto &item : n.items) {
    if (auto *f = dynamic_cast<ASTFunction *>(item.get())) // item.get() is used to obtain the pointer without transfering ownership
      f->proto->accept(*this);
    else if (auto *im = dynamic_cast<ASTImport *>(item.get()))
      im->accept(*this);
  }

  // The synthesized entry point owns the top-level statements.
  if (mod.getFunction("main"))
    error("'main' is reserved for top-level code and cannot be a function name");
  llvm::FunctionType *mainTy = llvm::FunctionType::get(builder.getInt32Ty(), false);
  llvm::Function *mainFn =
      llvm::Function::Create(mainTy, llvm::Function::ExternalLinkage, "main", &mod);

  // Pass 1: function bodies.
  for (auto &item : n.items)
    if (auto *f = dynamic_cast<ASTFunction *>(item.get()))
      f->accept(*this);

  // Pass 2: everything else goes into main, in source order.
  llvm::BasicBlock *entry = llvm::BasicBlock::Create(ctx, "entry", mainFn);
  builder.SetInsertPoint(entry);
  for (auto &item : n.items) {
    if (dynamic_cast<ASTFunction *>(item.get()) || dynamic_cast<ASTImport *>(item.get()))
      continue;
    item->accept(*this);
  }
  builder.CreateRet(builder.getInt32(0));

  if (llvm::verifyFunction(*mainFn, &llvm::errs()))
    error("invalid IR for top-level code");
}

// ---------------------------------------------------------------------------
// Functions
// ---------------------------------------------------------------------------

// Declaration only. Checks for conflicting declarations.
void CodeGen::visit(ASTPrototype &n) {
  std::set<std::pair<Type, std::string>> seen;
  for (std::pair<Type, std::string> &a : n.args)
    if (!seen.insert(a).second) // insert returns an std::pair - second is 1 if the insertion succeded, 0 otherwise
      error("duplicate parameter '" + a.second + "' in function '" + n.name + "'");

  llvm::Type *returnType = getLLVMType(n.type);

  if (llvm::Function *existing = mod.getFunction(n.name)) {
    // Check number of parameters
    if (existing->arg_size() != n.args.size())
      error("conflicting declarations of '" + n.name + "' with different parameter counts");

    llvm::Type *existingType = existing->getFunctionType();
    // Check parameter types
    for (size_t i = 0; i < n.args.size(); i++){
      llvm::Type *existingParamType = existing->getFunctionType()->getParamType(i);
      llvm::Type *newParamType = getLLVMType(n.args[i].first);

      if(existingParamType != newParamType){
        error("conflicting declarations of '" + n.name + "' with different parameters");
      }
    }

    // Check return type
    llvm::Type *existingReturnType = existing->getReturnType();

    if (existingReturnType != returnType) {
        error("conflicting declaration of '" + n.name + "' with different return type");
    }

    lastFunction = existing;
    return;
  }

  std::vector<llvm::Type *> params;
  for (size_t i=0; i < n.args.size(); i++){
    params.push_back(getLLVMType(n.args[i].first));
  }
  llvm::FunctionType *ft = llvm::FunctionType::get(returnType, params, /*isVarArg=*/false); // doesn't accept a variable number of arguments
  llvm::Function *f =
      llvm::Function::Create(ft, llvm::Function::ExternalLinkage, n.name, &mod);

  size_t i = 0;
  for (auto &arg : f->args())
    arg.setName(n.args[i++].second);

  lastFunction = f;
}

void CodeGen::visit(ASTImport &n) { n.proto->accept(*this); }

void CodeGen::visit(ASTFunction &n) {
  llvm::Function *fn = mod.getFunction(n.proto->name);  // declared in pass 0

  if (!fn)
    error("internal: function '" + n.proto->name + "' was not declared");
  if (!fn->isDeclaration())
    error("redefinition of function '" + n.proto->name + "'");

  llvm::Type *returnType = fn->getFunctionType()->getReturnType();

  // Create the entry and exit blocks
  llvm::BasicBlock *entryBB =
        llvm::BasicBlock::Create(ctx, "entry", fn);
  exitBB = llvm::BasicBlock::Create(ctx, "exit", fn);
  builder.SetInsertPoint(entryBB);

  makeScope();

  retSlot = builder.CreateAlloca(returnType, nullptr, "retval");
  int i=0;
  for(auto &arg : fn->args()){
    const std::string &argName = n.proto->args[i].second;

    llvm::AllocaInst *storage = builder.CreateAlloca(arg.getType(), nullptr, argName);
    builder.CreateStore(&arg, storage);

    auto [it, inserted] = currScope->symTable.emplace(argName, storage);
    if (!inserted) error("duplicate parameter '" + argName + "'");
    ++i;
  }

  n.body->accept(*this);
  if (!terminated())
    builder.CreateBr(exitBB);

  builder.SetInsertPoint(exitBB);
  llvm::Value *returnValue = builder.CreateLoad(returnType, retSlot, "retval");
  builder.CreateRet(returnValue);

  exitScope();
  exitBB = nullptr;
  retSlot = nullptr;

  if (llvm::verifyFunction(*fn, &llvm::errs()))
    error("invalid IR for function '" + n.proto->name + "'");
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

void CodeGen::visit(ASTBlock &n) {
  makeScope();
  for (auto &stmt : n.statements) {
    if (terminated())
      break;  // dead code after a return
    stmt->accept(*this);
  }
  exitScope();
}

// A return never emits `ret` directly: it stores the value and jumps to the
// exit block, where the parameter restores run.
void CodeGen::visit(ASTReturn &n) {
  if (!exitBB)
    error("'return' outside of a function");
  llvm::Value *v = gen(*n.val);

  llvm::Type *retType = llvm::cast<llvm::AllocaInst>(retSlot)->getAllocatedType();
  if (retType->isIntegerTy() &&  v->getType()->isDoubleTy())
    error("cannot return double, expected int");

  // If value is integer and return type is double
  if (retType->isDoubleTy() &&  v->getType()->isIntegerTy())
    v = builder.CreateSIToFP(v, dbl, "intofloat");

  builder.CreateStore(v, retSlot);
  builder.CreateBr(exitBB); // unconditional branch instruction, continue execution to exitBB
}

void CodeGen::visit(ASTIf &n) {
  llvm::Function *fn = builder.GetInsertBlock()->getParent();
  llvm::Value *cond = toBool(gen(*n.cond));

  bool hasElse = (n.elseBranch != nullptr);
  llvm::BasicBlock *thenBB = llvm::BasicBlock::Create(ctx, "then");
  llvm::BasicBlock *elseBB = hasElse ? llvm::BasicBlock::Create(ctx, "else") : nullptr;
  llvm::BasicBlock *mergeBB = llvm::BasicBlock::Create(ctx, "ifcont");

  builder.CreateCondBr(cond, thenBB, hasElse ? elseBB : mergeBB);

  startBlock(thenBB, fn);
  makeScope();

  n.then->accept(*this);
  if (!terminated())
    builder.CreateBr(mergeBB);

  if (hasElse) {
    startBlock(elseBB, fn);
    n.elseBranch->accept(*this);  // an ASTBlock, or a nested ASTIf for elif
    if (!terminated())
      builder.CreateBr(mergeBB);
  }

  exitScope(),
  startBlock(mergeBB, fn);  // code after the if continues here
}

void CodeGen::visit(ASTWhile &n){
  llvm::Function *fn = builder.GetInsertBlock()->getParent();
  llvm::BasicBlock *condBB = llvm::BasicBlock::Create(ctx, "while.cond");
  llvm::BasicBlock *bodyBB = llvm::BasicBlock::Create(ctx, "while.body");
  llvm::BasicBlock *endBB = llvm::BasicBlock::Create(ctx, "while.end");

  builder.CreateBr(condBB);

  startBlock(condBB, fn);
  llvm::Value *cond = toBool(gen(*n.cond));
  builder.CreateCondBr(cond, bodyBB, endBB);

  startBlock(bodyBB, fn);
  makeScope();

  n.block->accept(*this);
  if (!terminated())
    builder.CreateBr(condBB);

  exitScope();
  startBlock(endBB, fn);
}

void CodeGen::visit(ASTDeclaration &n){
  llvm::Type *type = getLLVMType(n.type);
  llvm::AllocaInst *storage = builder.CreateAlloca(type, nullptr, n.name);
  auto [it, inserted] = currScope->symTable.emplace(n.name, storage);
  if (!inserted) error("redeclaration of '" + n.name + "'");
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

void CodeGen::visit(ASTNum &n) {
  // Check if it's an integer
  if (floor(n.num) == n.num){
    lastValue = llvm::ConstantInt::get(integer, n.num);
    return;
  }
  lastValue = llvm::ConstantFP::get(dbl, n.num);
}

void CodeGen::visit(ASTVar &n) {
  llvm::Value *variable = lookup(n.name);
  if(!variable){
    error("undefined variable: " + n.name);
  }

  lastValue = builder.CreateLoad(llvm::cast<llvm::AllocaInst>(variable)->getAllocatedType(), variable, n.name);
}

void CodeGen::visit(ASTUnaryOp &n) {
  llvm::Value *v = gen(*n.operand);
  switch (n.op) {
    case UnOp::Neg: // arithmetical minus sign
      if (v->getType()->isIntegerTy())
        lastValue = builder.CreateNeg(v, "negtmp");
      else
        lastValue = builder.CreateFNeg(v, "negtmp");
      break;
    case UnOp::Not:  // 1 if the operand is 0, else 0
      if (v->getType()->isIntegerTy())
        lastValue = builder.CreateICmpEQ(v, llvm::ConstantInt::get(integer, 0), "nottmp");
      else
        lastValue = builder.CreateFCmpOEQ(v, llvm::ConstantFP::get(dbl, 0.0), "nottmp");
      break;
  }
}

void CodeGen::visit(ASTBinaryOp &n) {
  if (n.op == BinOp::Assign) {
    // The left side is a target, not a value: do not generate it.
    auto *target = dynamic_cast<ASTVar *>(n.lhs.get());
    if (!target)
      error("invalid assignment target");
    llvm::Value *value = gen(*n.rhs);
    llvm::Value *variable = lookup(target->name);
    if (!variable)
      error("undefined variable: " + target->name);

    llvm::Type *variableType = llvm::cast<llvm::AllocaInst>(variable)->getAllocatedType();
    if (variableType->isIntegerTy() &&  value->getType()->isDoubleTy())
      error("cannot assign double to int variable: " + target->name);

    // If assigning integer to double
    if (variableType->isDoubleTy() &&  value->getType()->isIntegerTy())
          value = builder.CreateSIToFP(value, dbl, "intofloat");

    builder.CreateStore(value, variable);
    return;
  }

  llvm::Value *L = gen(*n.lhs);
  llvm::Value *R = gen(*n.rhs);  // L is a local, so visiting rhs cannot clobber it

  bool integerOp = (L->getType()->isIntegerTy() && R->getType()->isIntegerTy());

  if (L->getType()->isIntegerTy() && !R->getType()->isIntegerTy())
    L = builder.CreateSIToFP(L, dbl, "intofloat");

  if (!L->getType()->isIntegerTy() && R->getType()->isIntegerTy())
    R = builder.CreateSIToFP(R, dbl, "intofloat");

  if (L->getType()->isIntegerTy(1) || R->getType()->isIntegerTy(1))
    error("boolean values cannot be used in arithmetic expressions");

  switch (n.op) {
    case BinOp::Add:
      lastValue = integerOp ? builder.CreateAdd(L, R, "addtmp") : builder.CreateFAdd(L, R, "addtmp");
      break;
    case BinOp::Sub:
      lastValue = integerOp ? builder.CreateSub(L, R, "subtmp") : builder.CreateFSub(L, R, "subtmp");
      break;
    case BinOp::Mul:
      lastValue = integerOp ? builder.CreateMul(L, R, "multmp") : builder.CreateFMul(L, R, "multmp");
      break;
    case BinOp::Div:
      L = builder.CreateSIToFP(L, dbl, "intofloat");
      R = builder.CreateSIToFP(R, dbl, "intofloat");
      lastValue = integerOp ? builder.CreateFDiv(L, R, "divtmp") : builder.CreateFDiv(L, R, "divtmp");
      break;
    case BinOp::Less:
      lastValue = integerOp ? builder.CreateICmpSLT(L, R, "lttmp") : builder.CreateUIToFP(builder.CreateFCmpOLT(L, R), dbl, "lttmp");
      break;
    case BinOp::Assign:
      break;  // handled above
  }
}

void CodeGen::visit(ASTCall &n) {
  llvm::Function *callee = mod.getFunction(n.fname);
  if (!callee)
    error("call to undefined function '" + n.fname + "'");
  if (callee->arg_size() != n.args.size())
    error("function '" + n.fname + "' expects " + std::to_string(callee->arg_size()) +
          " argument(s) but got " + std::to_string(n.args.size()));

  std::vector<llvm::Value *> args;

  for (size_t i = 0; i < n.args.size(); ++i) {
    llvm::Value *arg = gen(*n.args[i]);
    llvm::Type *expectedType = callee->getFunctionType()->getParamType(i);

    if (arg->getType() != expectedType) {
      if (arg->getType()->isIntegerTy() && expectedType->isDoubleTy())
          arg = builder.CreateSIToFP(arg, dbl, "intofloat");
      else
        error("argument type mismatch in call to '" + n.fname + "'");
    }
    args.push_back(arg);
  }

  lastValue = builder.CreateCall(callee, args, "calltmp");
}
