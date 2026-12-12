#pragma once

#include<istream>
#include<string>

enum Token{
  TOK_EOF = -1,
  TOK_ID = -2,
  TOK_NUM = -3,
  TOK_IF = -4,
  TOK_ELSE = -5,
  TOK_ELIF = -6,
  TOK_WHILE = -7,
  TOK_DO = -8,
  TOK_DONE = -9,
  TOK_RETURN = -10,
  TOK_IMPORT = -11,
  TOK_DEF = -12,
  TOK_INT = -13,
  TOK_DOUBLE = -14
};

class Tokenizer {
  public:
    std::string IdStr;
    double NumVal = 0;

    int tokRow = 1;
    int tokCol = 1;

    explicit Tokenizer(std::istream &input) : in(input) {}
    int gettok();
    std::string resolveTok(int t);

  private:
    std::istream &in;
    int LastChar = ' ';

    // For error messages
    int row = 1;
    int col = 0;

    // Helper method
    void consume();
};
