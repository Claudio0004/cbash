#include<string>
#include "../src/tokenizer.cpp"

int main(){
  std::string input;
  Tokenizer tokenizer;
  int token = 0;

  while(token != TOK_EOF){
    token = tokenizer.gettok();
    printf("READ: %d\n", token);
  }
}
