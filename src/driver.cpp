#include <fstream>
#include <iostream>
#include <string>
#include "codegen.h"
#include "parser.h"
#include "tokenizer.h"

int main(int argc, char **argv) {
  std::string llFilename = "output.ll";
  std::string llOptFilename = "output.opt.ll";
  std::string target = "output";

  if (argc < 2) { std::cerr << "usage: cbashc file.cb\n"; return 2; }

  if (argc > 2) {
    target = argv[2];
    llFilename = target + ".ll";
    llOptFilename = target + ".opt.ll";
  }

  std::ifstream in(argv[1]);

  if (!in) { std::cerr << "cannot open " << argv[1] << "\n"; return 2; }

  try {
    Parser parser(std::make_unique<Tokenizer>(in));
    auto program = parser.parse();
    CodeGen cg;
    cg.generate(*program);

    std::error_code ec;
    llvm::raw_fd_ostream os(llFilename, ec);
    cg.print(os);
    cg.optimize();
    llvm::raw_fd_ostream opt_os(llOptFilename, ec);
    cg.print(opt_os);
    cg.emitObject(target + ".o");
  } catch (const std::runtime_error &e) {
    std::cerr << e.what() << "\n";
    return 1;
  }

  std::string cmd = "clang " + target + ".o src/runtime.c -o " + target;
  system(cmd.c_str());
  return 0;
}
