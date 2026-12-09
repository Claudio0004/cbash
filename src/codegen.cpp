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
// Setup and helpers
// ---------------------------------------------------------------------------

CodeGen::CodeGen()
    : mod("cbash", ctx), builder(ctx), dbl(llvm::Type::getDoubleTy(ctx)) {}

void CodeGen::generate(ASTProgram &program) {
  program.accept(*this);

  std::string errors;
  llvm::raw_string_ostream os(errors); // llvm's output stream to string
  if (llvm::verifyModule(mod, &os)) // checks the validity of the module
    error("invalid module:\n" + os.str());
}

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

// Prints the textual IR
void CodeGen::print(llvm::raw_ostream &os) const { mod.print(os, nullptr); }

// Generates an expression and returns its value.
llvm::Value *CodeGen::gen(ASTNode &n) {
  lastValue = nullptr;
  n.accept(*this);
  if (!lastValue)
    error("internal: expression produced no value");
  return lastValue;
}

bool CodeGen::terminated() const {
  // Builder.GetInsertBlock() returns the current insertion bb
  // BasicBlock->getTerminato() returns the terminator instruction,
  // nullptr if it doesn't exist, so if it's != nullptr that means there
  // is no terminator instruction and the block hasn't terminated
  return builder.GetInsertBlock()->getTerminator() != nullptr;
}

// Appends bb to fn and makes it the current insertion block.
void CodeGen::startBlock(llvm::BasicBlock *bb, llvm::Function *fn) {
  bb->insertInto(fn); // a Function contains basic blocks
  builder.SetInsertPoint(bb); // insert the next LLVM instruction here
}

// double -> i1 (true when the value is non-zero), for branch conditions.
llvm::Value *CodeGen::toBool(llvm::Value *v) {
  // %cond = fcmp one double %v 0.0
  return builder.CreateFCmpONE(v, llvm::ConstantFP::get(dbl, 0.0), "cond");
}

// One global double per variable name. The "var." prefix keeps variables from
// colliding with functions, which share the module's symbol table.
llvm::GlobalVariable *CodeGen::getVarGlobal(const std::string &name) {
  std::string gname = "var." + name;
  if (llvm::GlobalVariable *g = mod.getNamedGlobal(gname))
    return g;
  return new llvm::GlobalVariable(mod, dbl, /*isConstant=*/false,
                                  llvm::GlobalValue::InternalLinkage, // linkage specifices from which module the variable is accessible
                                  llvm::ConstantFP::get(dbl, 0.0), gname);
}

// Creates an alloca at the top of fn's entry block, whatever the builder's
// current position is.
llvm::AllocaInst *CodeGen::entryAlloca(llvm::Function *fn, const std::string &name) {
  llvm::IRBuilder<> tmp(&fn->getEntryBlock(), fn->getEntryBlock().begin()); // creates a builder configured to insert instructions at the top of the entry block
  return tmp.CreateAlloca(dbl, nullptr, name); // %name = alloca double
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
  llvm::FunctionType *mainTy = llvm::FunctionType::get(builder.getInt32Ty(), false); // why i32?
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
    item->accept(*this);  // expression values are discarded ??
  }
  builder.CreateRet(builder.getInt32(0));

  if (llvm::verifyFunction(*mainFn, &llvm::errs()))
    error("invalid IR for top-level code");
}

// ---------------------------------------------------------------------------
// Functions
// ---------------------------------------------------------------------------

// Declaration only. Reuses an existing declaration with the same arity, so an
// import followed by a def (or a repeated import) is fine.
void CodeGen::visit(ASTPrototype &n) {
  std::set<std::string> seen;
  for (const std::string &a : n.args)
    if (!seen.insert(a).second) // insert returns an std::pair - second is 1 if the insertion succeded, 0 otherwise
      error("duplicate parameter '" + a + "' in function '" + n.name + "'");

  if (llvm::Function *existing = mod.getFunction(n.name)) {
    if (existing->arg_size() != n.args.size())
      error("conflicting declarations of '" + n.name + "' with different parameter counts");
    lastFunction = existing;
    return;
  }

  std::vector<llvm::Type *> params(n.args.size(), dbl);
  llvm::FunctionType *ft = llvm::FunctionType::get(dbl, params, /*isVarArg=*/false); // doesn't accept a variable number of arguments
  llvm::Function *f =
      llvm::Function::Create(ft, llvm::Function::ExternalLinkage, n.name, &mod);

  size_t i = 0;
  for (auto &arg : f->args())
    arg.setName(n.args[i++]);

  lastFunction = f;
}

void CodeGen::visit(ASTImport &n) { n.proto->accept(*this); }

void CodeGen::visit(ASTFunction &n) {
  llvm::Function *fn = mod.getFunction(n.proto->name);  // declared in pass 0
  if (!fn)
    error("internal: function '" + n.proto->name + "' was not declared");
  if (!fn->isDeclaration())
    error("redefinition of function '" + n.proto->name + "'");

  llvm::BasicBlock *entry = llvm::BasicBlock::Create(ctx, "entry", fn);
  llvm::BasicBlock *exitBlock = llvm::BasicBlock::Create(ctx, "exit");  // attached later
  builder.SetInsertPoint(entry);

  exitBB = exitBlock;
  retSlot = entryAlloca(fn, "retval");
  builder.CreateStore(llvm::ConstantFP::get(dbl, 0.0), retSlot);  // assigns 0.0 to retSlot

  // Dynamic Scoping: save the caller's value of each parameter's global, then
  // bind the argument. The exit block restores them.
  std::vector<std::pair<llvm::GlobalVariable *, llvm::AllocaInst *>> saves;
  size_t i = 0;
  for (auto &arg : fn->args()) {
    const std::string &pname = n.proto->args[i++];
    llvm::GlobalVariable *g = getVarGlobal(pname);
    llvm::AllocaInst *slot = entryAlloca(fn, pname + ".saved"); // %var.saved = alloca double, will be used to store the global
    builder.CreateStore(builder.CreateLoad(dbl, g), slot);  // assignes the value of the global to %var.saved before we overwrite global
    builder.CreateStore(&arg, g);                           // bind the argument to global
    saves.emplace_back(g, slot);
  }

  n.body->accept(*this);
  if (!terminated())
    builder.CreateBr(exitBlock);

  // The single exit: restore parameters, then return the stored result.
  startBlock(exitBlock, fn);
  for (auto &[g, slot] : saves)
    builder.CreateStore(builder.CreateLoad(dbl, slot), g);
  builder.CreateRet(builder.CreateLoad(dbl, retSlot));

  exitBB = nullptr;
  retSlot = nullptr;

  if (llvm::verifyFunction(*fn, &llvm::errs()))
    error("invalid IR for function '" + n.proto->name + "'");
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

void CodeGen::visit(ASTBlock &n) {
  for (auto &stmt : n.statements) {
    if (terminated())
      break;  // dead code after a return
    stmt->accept(*this);
  }
}

// A return never emits `ret` directly: it stores the value and jumps to the
// exit block, where the parameter restores run.
void CodeGen::visit(ASTReturn &n) {
  if (!exitBB)
    error("'return' outside of a function");
  llvm::Value *v = gen(*n.val);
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
  n.then->accept(*this);
  if (!terminated())
    builder.CreateBr(mergeBB);

  if (hasElse) {
    startBlock(elseBB, fn);
    n.elseBranch->accept(*this);  // an ASTBlock, or a nested ASTIf for elif
    if (!terminated())
      builder.CreateBr(mergeBB);
  }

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
  n.block->accept(*this);
  if (!terminated())
    builder.CreateBr(condBB);

  startBlock(endBB, fn);
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

void CodeGen::visit(ASTNum &n) { lastValue = llvm::ConstantFP::get(dbl, n.num); }

void CodeGen::visit(ASTVar &n) {
  lastValue = builder.CreateLoad(dbl, getVarGlobal(n.name), n.name);
}

void CodeGen::visit(ASTUnaryOp &n) {
  llvm::Value *v = gen(*n.operand);
  switch (n.op) {
    case UnOp::Neg: // arithmetical minus sign
      lastValue = builder.CreateFNeg(v, "negtmp"); // %negtmp = fneg double %v
      break;
    case UnOp::Not:  // 1.0 if the operand is 0, else 0.0
      lastValue = builder.CreateUIToFP(
          builder.CreateFCmpOEQ(v, llvm::ConstantFP::get(dbl, 0.0)), dbl, "nottmp");
      break;
  }
}

void CodeGen::visit(ASTBinaryOp &n) {
  if (n.op == BinOp::Assign) {
    // The left side is a target, not a value: do not generate it.
    auto *target = dynamic_cast<ASTVar *>(n.lhs.get());
    if (!target)
      error("invalid assignment target");
    llvm::Value *v = gen(*n.rhs);
    builder.CreateStore(v, getVarGlobal(target->name));
    lastValue = v;  // so a = b = 1 works
    return;
  }

  llvm::Value *L = gen(*n.lhs);
  llvm::Value *R = gen(*n.rhs);  // L is a local, so visiting rhs cannot clobber it

  switch (n.op) {
    case BinOp::Add:
      lastValue = builder.CreateFAdd(L, R, "addtmp");
      break;
    case BinOp::Sub:
      lastValue = builder.CreateFSub(L, R, "subtmp");
      break;
    case BinOp::Mul:
      lastValue = builder.CreateFMul(L, R, "multmp");
      break;
    case BinOp::Div:
      lastValue = builder.CreateFDiv(L, R, "divtmp");
      break;
    case BinOp::Less:
      lastValue = builder.CreateUIToFP(builder.CreateFCmpOLT(L, R), dbl, "lttmp");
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
  for (auto &a : n.args)
    args.push_back(gen(*a));  // evaluated left to right, before the call

  lastValue = builder.CreateCall(callee, args, "calltmp");
}
