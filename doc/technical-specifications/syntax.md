# Buzz Syntax Specification

For an example-driven explanation of the Buzz syntax, see the [Buzz API](../api.md). This page gives the exact rules.

## Characters and words

* **Comments** start with `#` and end with the line.
* **Names** match `[A-Za-z_][A-Za-z0-9_]*`. These words are reserved and can't be names: `var`, `nil`, `if`,
  `else`, `function`, `return`, `for`, `while`, `and`, `or`, `not`, `include`, `true`, `false`, `break`, `continue`,
  `import`. After a `.` and as table keys, they can be used: `t.if` and `{ .while = 1 }` are fine. `bzzc --std=1`
  compiles Buzz 1 scripts, where `true`, `false`, `break`, `continue` and `import` are names.
* **`true` and `false`** are the integers 1 and 0.
* **Numbers** are integers or floats:
  * Integers are written in decimal, such as `42`, or in hexadecimal, such as `0xFF` or `0X1f`. They have 32 bits: from
    -2147483648 to 2147483647 in decimal, and up to `0xFFFFFFFF` in hexadecimal (`0xFFFFFFFF` is -1). A number that
    does not fit is an error.
  * Floats have a decimal point, an exponent, or both: `4.2`, `4.`, `1e3`, `2.5e-1`, `1E+2`. They have single
    precision; a float larger than about 3.4e38 is an error.
  * `1.2.3`, `0x`, `1e` and `12abc` are errors.
* **Strings** are written in `'single'` or `"double"` quotes and can span several lines. In a string, `\n` is a new line,
  `\t` a tab, `\xNN` the byte with the hexadecimal value `NN` (two digits, such as `\x41` for `A`), and a backslash
  before any other character stands for that character: `\\`, `\"`, `\'`. A string can't hold the zero byte, so `\x00`
  is an error.
* **Operators and punctuation:** `+ - * / % ^ << >> & | ! == != < <= > >= ? : ?? = += -= *= /= %= . , ; ( ) [ ] { }`.
  `...` is used only in [robot descriptions](#robot-descriptions).

## Statements and new lines

A statement ends where the next one can start: new lines and `;` separate statements, but a new line is not needed. A
statement can span several lines, and `x = 1 y = 2` is two statements. There is one exception: `return` followed by a new
line returns nothing, and the next line is the next statement.

A `(` or a `[` at the start of a line continues the expression of the line before, as a call or an index: in
```
x = y
(a).f()
```
the second line calls `y`. The compiler warns about it; end the first line with `;` to make two statements.

## Grammar

`{ x }` means any number of `x`, `[ x ]` means an optional `x`.

```
script     ::= [ "strict" ] { statement }
statement  ::= ";"
             | "var" NAME [ "=" expr ]
             | "var" "{" NAME { "," NAME } "}" "=" expr
             | "var" "[" NAME { "," NAME } "]" "=" expr
             | "function" NAME "(" [ params ] ")" [ STRING ] block
             | "if" "(" expr ")" body [ "else" body ]
             | "while" "(" expr ")" body
             | "for" "(" init "," expr "," simple ")" body
             | "break" | "continue"
             | "return" [ expr ]
             | "include" STRING
             | simple
init       ::= "var" NAME "=" expr | simple
simple     ::= target assign-op expr | call
assign-op  ::= "=" | "+=" | "-=" | "*=" | "/=" | "%="
target     ::= NAME | postfix "." key | postfix "[" expr "]"
call       ::= postfix "(" [ args ] ")"
body       ::= block | statement
block      ::= "{" { statement } "}"
params     ::= param { "," param }
param      ::= NAME [ "=" expr ]
args       ::= expr { "," expr }

expr       ::= expr "?" expr ":" expr | prefix-op expr | expr binary-op expr | postfix
postfix    ::= primary { "." key | "[" expr "]" | "(" [ args ] ")" }
primary    ::= NAME | NUMBER | STRING | "nil" | "true" | "false" | "(" expr ")" | table | array | lambda
table      ::= "{" [ field { "," field } [ "," ] ] "}"
field      ::= "." ( key | NUMBER ) "=" expr | "[" expr "]" "=" expr
array      ::= "[" [ expr { "," expr } [ "," ] ] "]"
key        ::= NAME | reserved word
lambda     ::= "function" "(" [ params ] ")" block
```

The string after the parameters of a named function is its documentation; it does nothing.

### Assignments

`x += e` is `x = x + e`, and so are `-=`, `*=`, `/=` and `%=`. On `t.k` and `t[k]`, the table and the key are computed
once: in `next()[key()] += 1`, `next()` and `key()` are called once each.

### Tables and arrays

* `{ .x = 1, .y = 2 }` sets the keys `"x"` and `"y"`; `{ .1 = "a" }` the key 1; `{ [k] = v }` the key that the
  expression `k` gives. A comma after the last field is allowed.
* `[10, 20, 30]` is the table `{ .0 = 10, .1 = 20, .2 = 30 }`. A `nil` element leaves its key out.

### Destructuring

`var {x, y} = t` declares `x` and `y` and sets them to `t.x` and `t.y`. `var [q, r] = t` declares `q` and `r` and sets
them to `t[0]` and `t[1]`. The value is computed once; a missing key gives `nil`. A name can't appear twice. In the global
code, the names are global variables, as with `var`.

### Loops

`break` leaves the innermost `while` or `for` loop. `continue` goes to its next iteration; in a `for` loop, it runs the
step first. Both can only be used in a loop of the same function: not in a function created inside the loop.

`for(var i = 0, i < n, i += 1)` declares `i` for the loop only, and each iteration has its own `i`, which starts with
the value the previous one had at the end of the body: a function created in the body sees the `i` of its iteration.
`for(i = 0, i < n, i += 1)` uses the variable `i` that exists outside the loop, or the global variable `i`.

### Default parameters

A parameter can have a default value: `function f(x, gain = 1.0)`. The default is used when the argument is missing or
`nil`, and it is computed at each call, so it can use the parameters before it: `function box(w, h = w)`. Once a
parameter has a default, the parameters after it need one too.

A missing argument without a default is `nil`; an extra argument is ignored. (With `bzzc --target=classic`, as in
Buzz 1, the extra arguments shift the parameters of the lambdas that the function creates.)

## Operators

From the loosest to the tightest:

| Operators                      | Kind                  | Notes                                             |
| ------------------------------ | --------------------- | ------------------------------------------------- |
| `? :`                          | ternary, right to left | `c ? a : b` computes only `a` or `b`             |
| `or`                           | binary, left to right | stops as soon as the result is known              |
| `and`                          | binary, left to right | stops as soon as the result is known              |
| `not`                          | prefix                | `not a == b` is `not (a == b)`                    |
| `==` `!=` `<` `<=` `>` `>=`    | binary                | can't be chained: `a < b < c` is an error         |
| `??`                           | binary, right to left | `a ?? b` is `a`, or `b` if `a` is `nil`           |
| `+` `-`                        | binary, left to right |                                                   |
| `*` `/`                        | binary, left to right |                                                   |
| `%`                            | binary, left to right |                                                   |
| `-` `+`                        | prefix                | `-2^2` is `-(2^2)`                                |
| `^`                            | binary, right to left | `2^3^2` is `2^(3^2)`                              |
| `<<` `>>`                      | binary, left to right |                                                   |
| `&` `\|`                       | binary, left to right | same level                                        |
| `!`                            | prefix                | bitwise not                                       |
| `.` `[]` `()`                  | postfix               | member, index, call                               |

Comparisons, `and`, `or` and `not` give the integer 1 for true and 0 for false. A value is false if it is `nil`, the
integer 0 or the float 0.0. A comparison is a value like any other: `x = a == b` is fine.

Integers have 32 bits and wrap around on overflow: `2147483647 + 1` is -2147483648. `/` and `%` of two integers give
integers, and dividing an integer by zero is an error; with a float, the result follows the float rules (infinity or
NaN). The result of `%` has the sign of the divisor: `-5 % 3` is 1. `<<` and `>>` use the low 5 bits of the count, and
`>>` keeps the sign. A comparison with NaN is false, except `!=`.

`==` and `!=` work on any two values; two functions are equal when they are the same function with the same captured
values. `<` and the other orderings work on numbers and strings, and on two tables, which are ordered by creation.
Ordering two functions is an error.

`a ?? b` keeps every value of `a` that is not `nil`, 0 included, and computes `b` only when it needs it. `t.n ?? 1 + 2` is
`t.n ?? (1 + 2)`, and `t.n ?? 0 > 1` is `(t.n ?? 0) > 1`.

The bitwise and shift operators bind tighter than arithmetic, as in Buzz 1: `-2 & 3` is `-(2 & 3)`, and `1 + 2 << 1` is
`1 + (2 << 1)`. `!` is the bitwise not: `!1` is -2, which is true. To negate a condition, use `not`.

## Names and scopes

* In the global code of a script, outside functions, `var x` and `x = ...` set global variables, also inside `if`,
  `while` and `for`.
* In a function, the parameters and the variables declared with `var` are local. A `var` lasts until the end of the
  block that declares it. A function can't declare the same name twice.
* A name that is not a local variable is global: assigning it sets a global variable.
* Each function has the local variable `self` (see the [API](../api.md)).
* A lambda uses the local variables of the functions around it as variables, not as values copied when it is created:
  when the lambda or the function changes one, both see the change, also after the function has returned.

  ```
  function counter() {
    var n = 0
    return { .up = function() { n = n + 1  return n } }
  }
  ```

  A `var` in a loop is a new variable at each iteration, and so is the variable of `for(var ...)`. A `while` loop that
  changes a variable of the function changes the same variable for all the lambdas it created:
  `while(i < 3) { fs[i] = function() { return i }  i = i + 1 }` gives three lambdas that all return 3. The parameters
  and the `var` of a lambda can have the names of the variables around it, and hide them.
* `function name() {}` in a function declares the local variable `name`, as `var name = function() {}` does, so the
  function can call itself. In a block of the global code, such as the body of an `if`, `function name() {}` is an
  error.
* In Buzz 1, and with `bzzc --target=classic`, a lambda gets a copy of the local variables of the function that creates
  it, as they are when it is created. `--target=classic` refuses a script where a lambda would need to see a later
  change, and `bzzc --migrate` lists the variables concerned.
* `return` is allowed only in a function.

## Included files

`include "file.bzz"` runs the statements of the file at that point. The file is looked for next to the file that
includes it, then as given (relative to the current directory), then in each directory of the environment variable
`BUZZ_INCLUDE_PATH` (separated by `:`), then in the directories given to `bzzc -I`. A file is included only once, even if
several files include it.

## Warnings

The compiler warns about code that is legal but probably wrong. A warning does not stop the compilation.

* A global variable that only functions assign, which usually means a missing `var`. If the first word of a file is
  `strict`, alone on its line, this is an error in that file.
* A local variable that is never used; names that start with `_` are exempt.
* A parameter or a `var` that hides a variable of the enclosing function.
* Code after `return`, `break` or `continue`, which never runs.
* `!` on a condition: it is the bitwise not.
* A call with the wrong number of arguments, for the functions of the script that are defined once with
  `function name()`, and for the functions of the robot.
* A `(` or `[` at the start of a line (see [above](#statements-and-new-lines)).
* A function that uses a variable of the enclosing function that only gets its value later: it is `nil` in the
  function.
* Names that the script uses but never assigns. Without a robot description, the compiler lists them in a single note;
  with robot descriptions, it checks them (see the next section).

`bzzc -w` turns the warnings off.

## Robot descriptions

A robot description, a file with the extension `.bzi`, lists the names that a robot gives to scripts. `bzzc --robot
footbot` checks a script against it: a name that the script reads but never assigns must be one of the built-in names
(those of the VM, and `log`, which every host gives; `bzzc --builtins` lists them) or one of the robot. With several
`--robot` options, a name that only some robots have must be tested before it is used:

```
if(set_wheels != nil) set_wheels(1, 1)
if(battery and battery.level < 10) log("low")
```

The tests that count are `x`, `x != nil`, `not x` and `x == nil` (for the `else` branch), and the left side of `and`,
`or` and `? :`. A description is written with the syntax of scripts, without bodies:

```
description ::= { "var" dotted | "function" dotted "(" [ dparams ] ")" | "include" STRING | ";" }
dotted      ::= NAME { "." NAME }
dparams     ::= dparam { "," dparam }
dparam      ::= NAME [ "=" expr ] | NAME "..."
```

`var pose` says that the robot sets the global variable `pose`; `function set_wheels(left, right)` that it gives a
function with two arguments; `function debug.print(values...)` a function in the table `debug` that takes any number of
arguments; a parameter with a default is optional. The robot is named after the file, without directory and extension.
`bzzc` looks for the file as given, then, with and without `.bzi`, in the include path and in the directory where Buzz
installs the descriptions of the ARGoS robots (`footbot`, `eyebot`, `spiri`) and of ROSBuzz (`rosbuzz`).

The comment right above a declaration, or at the end of its line, documents it: editors show it with the name. A blank
line separates the title of a group of declarations from the comment of the first one:

```
# Wheels

# Speeds of the wheels, in cm/s
function set_wheels(left, right)
function goto(x, y)                 # moves along the vector (x, y)
```

## Limits

* The script can't be nested more than 1000 levels deep: parentheses, blocks, or a chain of more than 1000 operators.
* A script, with its included files, can use at most 65535 different strings and global names.
* At most 32 robot descriptions can be given.
