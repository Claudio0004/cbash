#include "tokenizer.h"
#include<string>
#include<cctype>
#include<cstdio>
#include<cstdlib>

int Tokenizer::gettok(){
  while (true) {
    while (isspace(LastChar))
      LastChar = in.get();

    if (LastChar == '#') {
      while (LastChar != '\n' && LastChar != EOF)
        LastChar = in.get();
      continue;                 // there may be more whitespace or another comment
    }
    break;
  }

  if(LastChar == EOF){
    return TOK_EOF;
  }

  // TOK_NUM
  if(isdigit(LastChar)){
    std::string NumStr;
    NumStr = LastChar;
    bool PointFlag = false; // true if we've already encountered a '.'

    LastChar = in.get();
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
      LastChar = in.get();
    }

    NumVal = strtod(NumStr.c_str(), nullptr);
    return TOK_NUM;
  }

  // TOK_ID
  if(isalpha(LastChar) || LastChar == '_'){
    IdStr = LastChar;

    LastChar = in.get();
    while(isalnum(LastChar) || LastChar == '_'){
      IdStr += LastChar;
      LastChar = in.get();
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

    return TOK_ID;
  }

  // Returns the value itself if no match
  int tmp = LastChar;
  LastChar = in.get();
  return tmp;
}
