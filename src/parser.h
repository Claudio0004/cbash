#pragma once

#include <memory>
#include "ast.h"
#include "tokenizer.h"

class Parser {
  private:
    int curTok = 0;
    std::unique_ptr<Tokenizer> tokenizer;
    bool inFunction = false;

    void advance();
    void expect(int t);
    [[noreturn]] void fail(const std::string &msg);

    std::unique_ptr<ASTFunction> parseFunction();
    std::unique_ptr<ASTImport> parseImport();
    std::unique_ptr<ASTPrototype> parsePrototype();
    std::unique_ptr<ASTBlock> parseBlock();
    std::unique_ptr<ASTNode> parseStatement();
    std::unique_ptr<ASTIf> parseIf();
    std::unique_ptr<ASTWhile> parseWhile();
    std::unique_ptr<ASTReturn> parseReturn();
    std::unique_ptr<ASTNode> parseExpression();
    std::unique_ptr<ASTNode> parsePrimary();
    std::unique_ptr<ASTNode> parseBinOpRhs(int minPrec, std::unique_ptr<ASTNode> lhs);
    std::unique_ptr<ASTNode> parseParenExpr();
    std::unique_ptr<ASTDeclaration> parseDeclaration();

  public:
    Parser(std::unique_ptr<Tokenizer> tokenizer)
    : tokenizer(std::move(tokenizer)){}
    std::unique_ptr<ASTProgram> parse();

};
