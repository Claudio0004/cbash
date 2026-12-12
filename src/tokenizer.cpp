#include "tokenizer.h"
#include<string>
#include<cctype>
#include<cstdio>
#include<cstdlib>

// Pretty print token for error messages
std::string Tokenizer::resolveTok(int t){
  switch(t){
    case -1:
      return "EOF";
    case -2:
      return "identifier";
    case -3:
      return "number";
    case -4:
      return "if";
    case -5:
      return "else";
    case -6:
      return "elif";
    case -7:
      return "while";
    case -8:
      return "do";
    case -9:
      return "done";
    case -10:
      return "return";
    case -11:
      return "import";
    case -12:
      return "def";
    case -13:
      return "int";
    case -14:
      return "double";
    default:
      return std::string(1, char(t));
  }
}

// Helper method to consume char and count rows and cols
void Tokenizer::consume(){
  if(LastChar == '\n'){
    col = 1;
    row++;
  }
  else col++;
  LastChar = in.get();
}

int Tokenizer::gettok(){
  while (true) {
    while (isspace(LastChar)){
      consume();
    }

    if (LastChar == '#') {
      while (LastChar != '\n' && LastChar != EOF)
        consume();
      continue; // there may be more whitespace or another comment
    }
    break;
  }

  tokRow = row;
  tokCol = col;

  if(LastChar == EOF){
    return TOK_EOF;
  }

  // TOK_NUM
  if(isdigit(LastChar)){
    std::string NumStr;
    NumStr = LastChar;
    bool PointFlag = false; // true if we've already encountered a '.'

    consume();
    while(isdigit(LastChar) || LastChar == '.'){
      if(LastChar == '.'){
        if(!PointFlag){
          PointFlag = true;
          int next = in.get();
          in.unget();
          if(!isdigit(next)) break; // this way 1.x outputs "1", "." and "x" rather than "1." and "x"
        }
        else{
          break;
        }
      }
      NumStr += LastChar;
      consume();
    }

    NumVal = strtod(NumStr.c_str(), nullptr);
    return TOK_NUM;
  }

  // TOK_ID
  if(isalpha(LastChar) || LastChar == '_'){
    IdStr = LastChar;

    consume();
    while(isalnum(LastChar) || LastChar == '_'){
      IdStr += LastChar;
      consume();
    }

    if (IdStr == "if")
      return TOK_IF;
    if (IdStr == "else")
      return TOK_ELSE;
    if (IdStr == "elif")
      return TOK_ELIF;
    if (IdStr == "while")
      return TOK_WHILE;
    if (IdStr == "do")
      return TOK_DO;
    if (IdStr == "done")
      return TOK_DONE;
    if (IdStr == "return")
      return TOK_RETURN;
    if (IdStr == "def")
      return TOK_DEF;
    if (IdStr == "import")
      return TOK_IMPORT;
    if (IdStr == "int")
      return TOK_INT;
    if (IdStr == "double")
      return TOK_DOUBLE;

    return TOK_ID;
  }

  // Returns the value itself if no match
  int tmp = LastChar;
  consume();
  return tmp;
}
