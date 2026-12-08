#include <fstream>
#include <iostream>
#include "codegen.h"
#include "parser.h"
#include "tokenizer.h"

int main(int argc, char **argv) {
  if (argc != 2) { std::cerr << "usage: cbashc file.cb\n"; return 2; }

  std::ifstream in(argv[1]);

  if (!in) { std::cerr << "cannot open " << argv[1] << "\n"; return 2; }
  try {
    Parser parser(std::make_unique<Tokenizer>(in));
    auto program = parser.parse();
    CodeGen cg;
    cg.generate(*program);
    cg.print(llvm::outs());
  } catch (const std::runtime_error &e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
