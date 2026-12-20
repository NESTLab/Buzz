# Buzz Syntax Specification

For an example-driven explanation of the Buzz syntax, see the [Buzz API](../api.md). This page gives the exact rules.

## Characters and words

* **Comments** start with `#` and end with the line.
* **Names** match `[A-Za-z_][A-Za-z0-9_]*`. These words are reserved and can't be names: `var`, `nil`, `if`,
  `else`, `function`, `return`, `for`, `while`, `and`, `or`, `not`, `include`. After a `.` and as table keys, they can be
  used: `t.if` and `{ .while = 1 }` are fine.
* **Numbers** are integers, such as `42`, or numbers with a decimal point, such as `4.2` or `4.`. Integers have 32 bits
  and numbers with a point are single-precision floats. `1.2.3` is an error.
* **Strings** are written in `'single'` or `"double"` quotes and can span several lines. In a string, `\n` is a new line,
  `\t` a tab, and a backslash before any other character stands for that character: `\\`, `\"`, `\'`. A string can't
  hold the zero byte.
* **Operators and punctuation:** `+ - * / % ^ << >> & | ! == != < <= > >= = . , ; ( ) [ ] { }`.

## Statements and new lines

A statement ends where the next one can start: new lines and `;` separate statements, but a new line is not needed. A
statement can span several lines, and `x = 1 y = 2` is two statements. There is one exception: `return` followed by a new
line returns nothing, and the next line is the next statement.

## Grammar

`{ x }` means any number of `x`, `[ x ]` means an optional `x`.

```
script     ::= { statement }
statement  ::= ";"
             | "var" NAME [ "=" expr ]
             | "function" NAME "(" [ params ] ")" [ STRING ] block
             | "if" "(" expr ")" body [ "else" body ]
             | "while" "(" expr ")" body
             | "for" "(" simple "," expr "," simple ")" body
             | "return" [ expr ]
             | "include" STRING
             | simple
simple     ::= target "=" expr | call
target     ::= NAME | postfix "." key | postfix "[" expr "]"
call       ::= postfix "(" [ args ] ")"
body       ::= block | statement
block      ::= "{" { statement } "}"
params     ::= NAME { "," NAME }
args       ::= expr { "," expr }

expr       ::= prefix-op expr | expr binary-op expr | postfix
postfix    ::= primary { "." key | "[" expr "]" | "(" [ args ] ")" }
primary    ::= NAME | NUMBER | STRING | "nil" | "(" expr ")" | table | lambda
table      ::= "{" [ field { "," field } ] "}"
field      ::= "." ( key | NUMBER ) "=" expr
key        ::= NAME | reserved word
lambda     ::= "function" "(" [ params ] ")" block
```

The string after the parameters of a named function is its documentation; it does nothing.

## Operators

From the loosest to the tightest:

| Operators                      | Kind                  | Notes                                             |
| ------------------------------ | --------------------- | ------------------------------------------------- |
| `or`                           | binary, left to right | stops as soon as the result is known              |
| `and`                          | binary, left to right | stops as soon as the result is known              |
| `not`                          | prefix                | `not a == b` is `not (a == b)`                    |
| `==` `!=` `<` `<=` `>` `>=`    | binary                | can't be chained: `a < b < c` is an error         |
| `+` `-`                        | binary, left to right |                                                   |
| `*` `/`                        | binary, left to right |                                                   |
| `%`                            | binary, left to right |                                                   |
| `-` `+`                        | prefix                | `-2^2` is `-(2^2)`                                |
| `^`                            | binary, right to left | `2^3^2` is `2^(3^2)`                              |
| `<<` `>>`                      | binary, left to right |                                                   |
| `&` `\|`                       | binary, left to right | same level                                        |
| `!`                            | prefix                | bitwise not                                       |
| `.` `[]` `()`                  | postfix               | member, index, call                               |

Comparisons, `and`, `or` and `not` give the integer 1 for true and 0 for false. A value is false if it is `nil` or the
integer 0. A comparison is a value like any other: `x = a == b` is fine.

The bitwise and shift operators bind tighter than arithmetic, as in Buzz 1: `-2 & 3` is `-(2 & 3)`, and `1 + 2 << 1` is
`1 + (2 << 1)`.

## Names and scopes

* In the global code of a script, outside functions, `var x` and `x = ...` set global variables, also inside `if`,
  `while` and `for`.
* In a function, the parameters and the variables declared with `var` are local. A `var` lasts until the end of the
  block that declares it. A function can't declare the same name twice.
* A name that is not a local variable is global: assigning it sets a global variable.
* Each function has the local variable `self` (see the [API](../api.md)).
* A lambda gets a copy of the local variables of the function that creates it, as they are when it is created. Its
  parameters and its `var` can have the names of these variables, and hide them.
* `function name() {}` is allowed only in the global code, outside blocks. Inside a function, write
  `var name = function() {}`.
* `return` is allowed only in a function.

## Included files

`include "file.bzz"` runs the statements of the file at that point. The file is looked for as given (relative to the
current directory), then in each directory of the environment variable `BUZZ_INCLUDE_PATH` (separated by `:`), then in
the directories given to `bzzc -I`. A file is included only once, even if several files include it.

## Limits

* The script can't be nested more than 1000 levels deep: parentheses, blocks, or a chain of more than 1000 operators.
* A script, with its included files, can use at most 65535 different strings and global names.
