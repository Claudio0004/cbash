# cbash

cbash is a language that combines bash syntax with C syntax. bash-style elements include:
 - bash-style while loops (while do done)
 - Dynamic scoping of variables
 - "#" for comments
   
C-style elements include:
 - C-style curly braces for code blocks
 - C-style function declaration (with an added 'def' keyword for simplicity)

cbash supports function definitions, function calls, imports, assignments, arithmetic expressions, selection and iteration as well as addition, subtraction, multiplication, division, less-than comparison, arithmetic negation and logical not (!). Floating point numbers are the only supported type, and logical not is defined as follows: if the operand is 0, then the expression resolves to 1, otherwise the expression resolves to 0.

The `main` function name is reserved. Note that "main" isn't a keyword, cbash allows you to create a variable called "main", but not a function called "main".

## Usage
Compile with `g++ -std=c++17 $(llvm-config --cxxflags) -fexceptions -frtti     src/*.cpp -o cbashc     $(llvm-config --ldflags --libs core --system-libs)` from root, then run `./cbashc <script.cb> [target]` to produce `target.ll` and the executable `target`.

## How It Works
`src/tokenizer.cpp` contains the `Tokenizer` class, which produces a stream of tokens. Those tokens are parsed by a `Parser` object, defined in `src/parser.cpp`, producing the AST. `src/ast.h` defines the AST node classes and implements the *visitor pattern*: a visitor of the AST must extend the `Visitor` class, and therefore implement a `visit(AST[NodeClass])` method for each node class. Every node class has an `accept(Visitor)` method which forwards to the matching `visit`. The `CodeGen` class is a `Visitor` that generates code from the AST using llvm. The advantage of this architecture is that one can add multiple passes (e.g. `TreePrinter` in [tools/print_ast.cpp](https://github.com/Claudio0004/cbash/blob/main/tools/print_ast.cpp)) without having to change the AST nodes' definition. The [driver](https://github.com/Claudio0004/cbash/blob/main/src/driver.cpp) puts it all together and calls `CodeGen::optimize()` to optimize the IR, outputs the pre-optimization IR to a `.ll` file and the optimized IR to a `.opt.ll` file. Finally, the driver calls `CodeGen::emitObject()` to produce the `.o` file and uses clang to link it with `runtime.c`.

## Examples

Script examples can be found in [/examples](https://github.com/Claudio0004/cbash/tree/main/examples). You can print the syntax tree of a cbash script using [tools/print_ast.cpp](https://github.com/Claudio0004/cbash/blob/main/tools/print_ast.cpp). The following code from `examples/03_while_counting.cb`:
```
# Count from 0 to 9 and accumulate the values
import print(s);

counter = 0;
sum = 0;

while (counter < 10) do
    sum = sum + counter;
    counter = counter + 1;
done

print(sum);
```
produces the following syntax tree:
```
Program
├─ Import
│  └─ Prototype print(s)
├─ BinaryOp =
│  ├─ Var counter
│  └─ Num 0
├─ BinaryOp =
│  ├─ Var sum
│  └─ Num 0
├─ While
│  ├─ cond: BinaryOp <
│  │  ├─ Var counter
│  │  └─ Num 10
│  └─ body: Block
│     ├─ BinaryOp =
│     │  ├─ Var sum
│     │  └─ BinaryOp +
│     │     ├─ Var sum
│     │     └─ Var counter
│     └─ BinaryOp =
│        ├─ Var counter
│        └─ BinaryOp +
│           ├─ Var counter
│           └─ Num 1
└─ Call print
   └─ arg: Var sum
```
the pre-optimization IR is:
```
; ModuleID = 'cbash'
source_filename = "cbash"

@var.counter = internal global double 0.000000e+00
@var.sum = internal global double 0.000000e+00

declare double @print(double)

define i32 @main() {
entry:
  store double 0.000000e+00, ptr @var.counter, align 8
  store double 0.000000e+00, ptr @var.sum, align 8
  br label %while.cond

while.cond:                                       ; preds = %while.body, %entry
  %counter = load double, ptr @var.counter, align 8
  %0 = fcmp olt double %counter, 1.000000e+01
  %lttmp = uitofp i1 %0 to double
  %cond = fcmp one double %lttmp, 0.000000e+00
  br i1 %cond, label %while.body, label %while.end

while.body:                                       ; preds = %while.cond
  %sum = load double, ptr @var.sum, align 8
  %counter1 = load double, ptr @var.counter, align 8
  %addtmp = fadd double %sum, %counter1
  store double %addtmp, ptr @var.sum, align 8
  %counter2 = load double, ptr @var.counter, align 8
  %addtmp3 = fadd double %counter2, 1.000000e+00
  store double %addtmp3, ptr @var.counter, align 8
  br label %while.cond

while.end:                                        ; preds = %while.cond
  %sum4 = load double, ptr @var.sum, align 8
  %calltmp = call double @print(double %sum4)
  ret i32 0
}
```
and the final IR is:
```
; ModuleID = 'cbash'
source_filename = "cbash"

declare double @print(double) local_unnamed_addr

define noundef i32 @main() local_unnamed_addr {
entry:
  %calltmp = tail call double @print(double 4.500000e+01)
  ret i32 0
}
```
