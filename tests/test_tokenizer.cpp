#include<string>
#include "../src/tokenizer.h"

int main(){
  std::string input;
  Tokenizer tokenizer(std::cin);
  int token = 0;

  while(token != TOK_EOF){
    token = tokenizer.gettok();
    printf("READ: %d\n", token);
  }
}
