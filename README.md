# cbash

cbash is a language that combines bash syntax with C syntax. bash-style elements include:
 - bash-style while loops (while do done)
 - Dynamic scoping of variables
 - "#" for comments
   
C-style elements include:
 - C-style curly braces for code blocks
 - C-style function declaration (with an added 'def' keyword for simplicity)

cbash supports function definitions, function calls, imports, assignments, arithmetic expressions, selection and iteration as well as addition, subtraction, multiplication, division, less-than comparison, arithmetic negation and logical not (!). Floating point numbers are the only supported type, and logical not is defined as follows: if the operand is 0, then the expression resolves to 1, otherwise the expression resolves to 0.

## How It Works
`src/tokenizer.cpp` contains the `Tokenizer` class, which produces a stream of tokens. Those tokens are parsed by a `Parser` object, defined in `src/parser.cpp`, producing the AST. `src/ast.h` defines the AST node classes and implements the *visitor pattern*: a visitor of the AST must extend the `Visitor` class, and therefore implement a `visit(AST[NodeClass])` method for each node class. Every node class has an `accept(Visitor)` method which forwards to the matching `visit`. The `CodeGen` class is a `Visitor` that generates code from the AST using llvm. The advantage of this architecture is that one can add multiple passes (e.g. `TreePrinter` in [tools/print_ast.cpp](https://github.com/Claudio0004/cbash/blob/main/tools/print_ast.cpp)) without having to change the AST nodes' definition.

## Examples

Script examples can be found in [/examples](https://github.com/Claudio0004/cbash/tree/main/examples). You can print the syntax tree of a cbash script using [tools/print_ast.cpp](https://github.com/Claudio0004/cbash/blob/main/tools/print_ast.cpp). The following code from `examples/03_while_counting.cb`:
```
# Count from 0 to 9 and accumulate the values
counter = 0;
sum = 0;

while (counter < 10) do
    sum = sum + counter;
    counter = counter + 1;
done
```
produces the syntax tree:
```
Program
├─ BinaryOp =
│  ├─ Var counter
│  └─ Num 0
├─ BinaryOp =
│  ├─ Var sum
│  └─ Num 0
└─ While
   ├─ cond: BinaryOp <
   │  ├─ Var counter
   │  └─ Num 10
   └─ body: Block
      ├─ BinaryOp =
      │  ├─ Var sum
      │  └─ BinaryOp +
      │     ├─ Var sum
      │     └─ Var counter
      └─ BinaryOp =
         ├─ Var counter
         └─ BinaryOp +
            ├─ Var counter
            └─ Num 1
```
