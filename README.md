# cbash

cbash is a language that combines bash syntax with C syntax. bash-style elements include:
 - bash-style while loops (while do done)
 - "#" for comments
   
C-style elements include:
 - C-style curly braces for code blocks
 - C-style function declaration (with an added 'def' keyword for simplicity)

cbash supports function definitions, function calls, imports, assignments, arithmetic expressions, selection and iteration as well as addition, subtraction, multiplication, division, less-than comparison, arithmetic negation and logical not (!). cbash supports the type int and double and logical not is defined as follows: if the operand is 0, then the expression resolves to 1, otherwise the expression resolves to 0.

The `main` function name is reserved. Note that "main" isn't a keyword, cbash allows you to create a variable called "main", but not a function called "main".

## Scoping
cbash uses static scoping implemented with nested scopes, each with it's own symbol table. Every variable has to be declared before use, and the lookup is as follows: firstthe compiler looks for the variable in the current scope, then it checks the parent scope and so on. If a variable was not declared in the current scope or in any of its ancestors, then the usage is invalid.

The following constructs open a new scope:
- while statement
- if statement
- function definitions

Every variable declared in toplevel belongs to the root scope.

## Usage
Compile with `g++ -std=c++17 $(llvm-config --cxxflags) -fexceptions -frtti     src/*.cpp -o cbashc     $(llvm-config --ldflags --libs core --system-libs)` from root, then run `./cbashc <script.cb> [target]` to produce `target.ll` and the executable `target`.

## How It Works
`src/tokenizer.cpp` contains the `Tokenizer` class, which produces a stream of tokens. Those tokens are parsed by a `Parser` object, defined in `src/parser.cpp`, producing the AST. `src/ast.h` defines the AST node classes and implements the *visitor pattern*: a visitor of the AST must extend the `Visitor` class, and therefore implement a `visit(AST[NodeClass])` method for each node class. Every node class has an `accept(Visitor)` method which forwards to the matching `visit`. The `CodeGen` class is a `Visitor` that generates code from the AST using llvm. The advantage of this architecture is that one can add multiple passes (e.g. `TreePrinter` in [tools/print_ast.cpp](https://github.com/Claudio0004/cbash/blob/main/tools/print_ast.cpp)) without having to change the AST nodes' definition. The [driver](https://github.com/Claudio0004/cbash/blob/main/src/driver.cpp) puts it all together and calls `CodeGen::optimize()` to optimize the IR, outputs the pre-optimization IR to a `.ll` file and the optimized IR to a `.opt.ll` file. Finally, the driver calls `CodeGen::emitObject()` to produce the `.o` file and uses clang to link it with `runtime.c`.

## Examples

Script examples can be found in [/examples](https://github.com/Claudio0004/cbash/tree/main/examples). You can print the syntax tree of a cbash script using [tools/print_ast.cpp](https://github.com/Claudio0004/cbash/blob/main/tools/print_ast.cpp). The following code from `examples/01_arithmetic.cb`:
```
# Arithmetic operators, precedence, unary minus, and assignment
import int printdbl(double s);

def double calculate(double a, double b) {
    double result;
    result = -a + b * 3.0 / 2.0;
    result = result - (a + b);
    return result;
}

double answer;
answer = calculate(4, 6);
printdbl(answer);
```
produces the following syntax tree:
```
Program
├─ Import
│  └─ Prototype int printdbl(double s)
├─ Function
│  ├─ Prototype double calculate(double a, double b)
│  └─ body: Block
│     ├─ Declaration double result
│     ├─ BinaryOp =
│     │  ├─ Var result
│     │  └─ BinaryOp +
│     │     ├─ UnaryOp -
│     │     │  └─ Var a
│     │     └─ BinaryOp /
│     │        ├─ BinaryOp *
│     │        │  ├─ Var b
│     │        │  └─ Num 3
│     │        └─ Num 2
│     ├─ BinaryOp =
│     │  ├─ Var result
│     │  └─ BinaryOp -
│     │     ├─ Var result
│     │     └─ BinaryOp +
│     │        ├─ Var a
│     │        └─ Var b
│     └─ Return
│        └─ Var result
├─ Declaration double answer
├─ BinaryOp =
│  ├─ Var answer
│  └─ Call calculate
│     ├─ arg: Num 4
│     └─ arg: Num 6
└─ Call printdbl
   └─ arg: Var answer
```
the pre-optimization IR is:
```
; ModuleID = 'cbash'
source_filename = "cbash"

declare i32 @printdbl(double)

define double @calculate(double %a, double %b) {
entry:
  %retval = alloca double, align 8
  %a1 = alloca double, align 8
  store double %a, ptr %a1, align 8
  %b2 = alloca double, align 8
  store double %b, ptr %b2, align 8
  %result = alloca double, align 8
  %a3 = load double, ptr %a1, align 8
  %negtmp = fneg double %a3
  %b4 = load double, ptr %b2, align 8
  %multmp = fmul double %b4, 3.000000e+00
  %divtmp = fdiv double %multmp, 2.000000e+00
  %addtmp = fadd double %negtmp, %divtmp
  store double %addtmp, ptr %result, align 8
  %result5 = load double, ptr %result, align 8
  %a6 = load double, ptr %a1, align 8
  %b7 = load double, ptr %b2, align 8
  %addtmp8 = fadd double %a6, %b7
  %subtmp = fsub double %result5, %addtmp8
  store double %subtmp, ptr %result, align 8
  %result9 = load double, ptr %result, align 8
  store double %result9, ptr %retval, align 8
  br label %exit

exit:                                             ; preds = %entry
  %retval10 = load double, ptr %retval, align 8
  ret double %retval10
}

define i32 @main() {
entry:
  %answer = alloca double, align 8
  %calltmp = call double @calculate(double 4.000000e+00, double 6.000000e+00)
  store double %calltmp, ptr %answer, align 8
  %answer1 = load double, ptr %answer, align 8
  %calltmp2 = call i32 @printdbl(double %answer1)
  ret i32 0
}
```
and the final IR is:
```
; ModuleID = 'cbash'
source_filename = "cbash"

declare i32 @printdbl(double) local_unnamed_addr

; Function Attrs: mustprogress nofree norecurse nosync nounwind willreturn memory(none)
define double @calculate(double %a, double %b) local_unnamed_addr #0 {
entry:
  %multmp = fmul double %b, 3.000000e+00
  %divtmp = fmul double %multmp, 5.000000e-01
  %addtmp = fsub double %divtmp, %a
  %addtmp8 = fadd double %a, %b
  %subtmp = fsub double %addtmp, %addtmp8
  ret double %subtmp
}

define noundef i32 @main() local_unnamed_addr {
entry:
  %calltmp2 = tail call i32 @printdbl(double -5.000000e+00)
  ret i32 0
}

attributes #0 = { mustprogress nofree norecurse nosync nounwind willreturn memory(none) }
```
