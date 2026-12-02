#include<string>
#include<cctype>
#include<cstdio>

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
  TOK_DEF = -12
};

class Tokenizer {
  std::string IdStr;
  double NumVal;
  int LastChar = ' ';

  public:
  int gettok(){
    // Ignore ' ', '\f', '\n', '\r', '\t', '\v'
    while(isspace(LastChar)){
      LastChar = getchar();
    }

    // Ignore comments
    if(LastChar == '#'){
      while(LastChar != '\n'){
        LastChar = getchar();
      }
      while(isspace(LastChar)){
        LastChar = getchar();
      }
    }

    if(LastChar == EOF){
	return TOK_EOF;
    }

    // TOK_NUM
    if(isdigit(LastChar)){
      std::string NumStr;
      NumStr = LastChar;
      bool PointFlag = false; // true if we've already encountered a '.'

      LastChar = getchar();
      while(isdigit(LastChar) || LastChar == '.'){
        if(LastChar == '.'){
          if(!PointFlag){
            PointFlag = true;
          }
          else{
            break;
          }
        }
        NumStr += LastChar;
        LastChar = getchar();
      }

      return TOK_NUM;
    }

    // TOK_ID
    if(isalpha(LastChar) || LastChar == '_'){
      IdStr = LastChar;

      LastChar = getchar();
      while(isalnum(LastChar) || LastChar == '_'){
        IdStr += LastChar;
        LastChar = getchar();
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
    LastChar = getchar();
    return tmp;
  }
};
