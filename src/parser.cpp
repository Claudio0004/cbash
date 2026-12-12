#include "parser.h"
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

//tmp
#include <iostream>

namespace {

struct OpInfo {
  int prec;
  bool rightAssoc;
  bool nonAssoc;
  BinOp op;
};

const std::unordered_map<int, OpInfo> BinOpTable = {
  { '=', { 10, true,  false, BinOp::Assign } },
  { '<', { 20, false, true,  BinOp::Less   } },
  { '+', { 30, false, false, BinOp::Add    } },
  { '-', { 30, false, false, BinOp::Sub    } },
  { '*', { 40, false, false, BinOp::Mul    } },
  { '/', { 40, false, false, BinOp::Div    } },
};

const OpInfo *lookupOp(int tok) {
  auto it = BinOpTable.find(tok);
  return it == BinOpTable.end() ? nullptr : &it->second;
}

// -1 for anything that is not a binary operator
int precOf(int tok) {
  const OpInfo *info = lookupOp(tok);
  return info ? info->prec : -1;
}
}  // namespace

// ---------------------------------------------------------------------------
// Token helpers
// ---------------------------------------------------------------------------

void Parser::advance() { curTok = tokenizer->gettok(); }

void Parser::expect(int t) {
  if (curTok != t)
    fail("expected token '" + tokenizer->resolveTok(t) + "', got " + tokenizer->resolveTok(curTok));
  advance();
}

[[noreturn]] void Parser::fail(const std::string &msg) {
  throw std::runtime_error(std::to_string(tokenizer->tokRow) + ":" +
                           std::to_string(tokenizer->tokCol) + ": " + msg);
}

// ---------------------------------------------------------------------------
// Top level
// ---------------------------------------------------------------------------

std::unique_ptr<ASTProgram> Parser::parse() {
  std::vector<std::unique_ptr<ASTNode>> items;
  advance();
  while (curTok != TOK_EOF) {
    if (curTok == TOK_DEF)
      items.push_back(parseFunction());
    else if (curTok == TOK_IMPORT)
      items.push_back(parseImport());
    else
      items.push_back(parseStatement());
  }
  return std::make_unique<ASTProgram>(std::move(items));
}

// import ::= IMPORT prototype ';'
std::unique_ptr<ASTImport> Parser::parseImport() {
  advance();  // import
  auto proto = parsePrototype();
  expect(';');
  return std::make_unique<ASTImport>(std::move(proto));
}

// definition ::= DEF prototype block
std::unique_ptr<ASTFunction> Parser::parseFunction() {
  advance();  // def
  auto proto = parsePrototype();
  inFunction = true;
  auto body = parseBlock();
  inFunction = false;
  return std::make_unique<ASTFunction>(std::move(proto), std::move(body));
}

// prototype ::= TYPE ID '(' (TYPE ID (',' TYPE ID)*)? ')'
std::unique_ptr<ASTPrototype> Parser::parsePrototype() {
  if (curTok != TOK_INT && curTok != TOK_DOUBLE) fail("expected return type in prototype");
  Type type = (curTok == TOK_INT) ? Type::Int : Type::Double;
  advance(); // int/double
  if (curTok != TOK_ID)
    fail("expected function name in prototype");
  std::string fname = tokenizer->IdStr;
  advance();
  expect('(');

  std::vector<std::pair<Type, std::string>> args;
  if (curTok == TOK_INT || curTok == TOK_DOUBLE) {
    Type argType = (curTok == TOK_INT) ? Type::Int : Type::Double;
    advance(); // int/double
    if (curTok != TOK_ID) fail("expected parameter name");
    args.push_back(make_pair(argType, tokenizer->IdStr));
    advance();
    while (curTok == ',') {
      advance();
      if (curTok != TOK_INT && curTok != TOK_DOUBLE)
        fail("expected parameter declaration after ','");
      argType = (curTok == TOK_INT) ? Type::Int : Type::Double;
      advance();
      if (curTok != TOK_ID) fail("expected parameter name");
      args.push_back(make_pair(argType, tokenizer->IdStr));
      advance();
    }
  }
  expect(')');
  return std::make_unique<ASTPrototype>(type, fname, std::move(args));
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

// block ::= '{' statement* '}'
std::unique_ptr<ASTBlock> Parser::parseBlock() {
  expect('{');
  std::vector<std::unique_ptr<ASTNode>> stmts;
  while (curTok != '}') {
    if (curTok == TOK_EOF)
      fail("unexpected end of input: missing '}'");
    stmts.push_back(parseStatement());
  }
  expect('}');
  return std::make_unique<ASTBlock>(std::move(stmts));
}

// statement ::= ifstmnt | whilestmnt | returnstmnt | expression ';'
std::unique_ptr<ASTNode> Parser::parseStatement() {
  if (curTok == TOK_IF)     return parseIf();
  if (curTok == TOK_WHILE)  return parseWhile();
  if (curTok == TOK_RETURN) return parseReturn();
  if (curTok == TOK_INT || curTok == TOK_DOUBLE) return parseDeclaration();

  auto expr = parseExpression();
  expect(';');
  return expr;
}

// ifstmnt ::= IF parenexpr block (ELIF ... )* (ELSE block)?
// 'elif' is folded into a nested ASTIf in the else branch.
std::unique_ptr<ASTIf> Parser::parseIf() {
  advance();  // if or elif
  auto cond = parseParenExpr();
  auto thenBlock = parseBlock();

  std::unique_ptr<ASTNode> elseBranch = nullptr;
  if (curTok == TOK_ELIF) {
    elseBranch = parseIf();
  } else if (curTok == TOK_ELSE) {
    advance();  // else
    elseBranch = parseBlock();
  }
  return std::make_unique<ASTIf>(std::move(cond), std::move(thenBlock),
                                 std::move(elseBranch));
}

// whilestmnt ::= WHILE parenexpr DO statement* DONE
std::unique_ptr<ASTWhile> Parser::parseWhile() {
  advance();  // while
  auto cond = parseParenExpr();
  expect(TOK_DO);

  std::vector<std::unique_ptr<ASTNode>> stmts;
  while (curTok != TOK_DONE) {
    if (curTok == TOK_EOF)
      fail("unexpected end of input: missing 'done'");
    stmts.push_back(parseStatement());
  }
  expect(TOK_DONE);
  return std::make_unique<ASTWhile>(std::move(cond),
                                    std::make_unique<ASTBlock>(std::move(stmts)));
}

// returnstmnt ::= RETURN expression ';'
std::unique_ptr<ASTReturn> Parser::parseReturn() {
  if (!inFunction)
    fail("'return' outside of a function");
  advance();  // return
  auto val = parseExpression();
  expect(';');
  return std::make_unique<ASTReturn>(std::move(val));
}

// declaration ::= TYPE ID ';'
std::unique_ptr<ASTDeclaration> Parser::parseDeclaration(){
  Type type = (curTok == TOK_INT) ? Type::Int : Type::Double;
  advance(); // int/double
  if (curTok != TOK_ID) fail("expected id in variable declaration");
  std::string name = tokenizer->IdStr;
  advance();
  expect(';');

  return std::make_unique<ASTDeclaration>(type, name);
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

// parenexpr ::= '(' expression ')'   (parentheses leave no node in the tree)
std::unique_ptr<ASTNode> Parser::parseParenExpr() {
  expect('(');
  auto e = parseExpression();
  expect(')');
  return e;
}

// expression ::= primary binoprh
std::unique_ptr<ASTNode> Parser::parseExpression() {
  auto lhs = parsePrimary();
  return parseBinOpRhs(0, std::move(lhs));
}

// primary ::= numexpr | idexpr | parenexpr | unop primary
std::unique_ptr<ASTNode> Parser::parsePrimary() {
  if (curTok == TOK_NUM) {
    double v = tokenizer->NumVal;
    advance();
    return std::make_unique<ASTNum>(v);
  }

  if (curTok == TOK_ID) {
    std::string name = tokenizer->IdStr;
    advance();
    if (curTok != '(')
      return std::make_unique<ASTVar>(name);

    advance();  // '('
    std::vector<std::unique_ptr<ASTNode>> args;
    if (curTok != ')') {
      args.push_back(parseExpression());
      while (curTok == ',') {
        advance();
        args.push_back(parseExpression());
      }
    }
    expect(')');
    return std::make_unique<ASTCall>(name, std::move(args));
  }

  if (curTok == '(')
    return parseParenExpr();

  if (curTok == '-' || curTok == '!') {
    UnOp op = (curTok == '-') ? UnOp::Neg : UnOp::Not;
    advance();
    // operand is a primary, so unary operators bind tighter than any binary one
    return std::make_unique<ASTUnaryOp>(op, parsePrimary());
  }

  fail("expected expression, got token " + tokenizer->resolveTok(curTok));
}

// binoprh ::= (op primary)*   -- precedence climbing
std::unique_ptr<ASTNode> Parser::parseBinOpRhs(int minPrec, std::unique_ptr<ASTNode> lhs) {
  while (precOf(curTok) >= minPrec) {
    const OpInfo &op = *lookupOp(curTok);
    advance();
    auto rhs = parsePrimary();

    // Let a tighter operator (or a same-level right-assoc one) take rhs first.
    while (true) {
      const OpInfo *next = lookupOp(curTok);
      if (!next) break;
      if (next->prec > op.prec || (next->prec == op.prec && next->rightAssoc))
        rhs = parseBinOpRhs(next->rightAssoc ? op.prec : op.prec + 1, std::move(rhs));
      else
        break;
    }

    const OpInfo *after = lookupOp(curTok);
    if (op.nonAssoc && after && after->prec == op.prec)
      fail("comparison operators cannot be chained");
    if (op.op == BinOp::Assign && !dynamic_cast<ASTVar *>(lhs.get()))
      fail("invalid assignment target");

    lhs = std::make_unique<ASTBinaryOp>(op.op, std::move(lhs), std::move(rhs));
  }
  return lhs;
}
