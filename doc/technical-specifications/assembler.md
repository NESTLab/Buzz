# Buzz Assembly Language Specification

## Assembly Commands

The Buzz Virtual Machine (BVM) is a [stack machine](https://en.wikipedia.org/wiki/Stack_machine) that works with a custom assembly language. The instruction set is composed of 49 elements: the 47 of Buzz 1, and `lcell` and `closure`, which only bytecode of version 2 can hold (see [The Bytecode](#the-bytecode)). Each command can be used either by writing Buzz Assembly code directly (in a `.basm` file); most of them, have a corresponding C-function that can be used when integrating Buzz with other software.

The table below reports both the plain assembly command and the corresponding C function, along with a brief description of the effect of a command. In the description, `stack(N)` stands for the `N`-th element on the stack. The stack-top element is `stack(1)`; the element beneath it is `stack(2)`, and so on. If the stack contains `K` elements, the bottom element is `stack(K)`.

| Command       | C function                | Description |
| ------------- | ------------------------- | ----------- |
| `nop`         |                           | No operation |
| `done`        | `buzzvm_done(VM)`         | Ends the execution |
| `pushnil`     | `buzzvm_pushnil(VM)`      | Pushes `nil` on the current stack |
| `dup`         | `buzzvm_dup(VM)`          | Pushes `stack(1)` on the current stack |
| `pop`         | `buzzvm_pop(VM)`          | Removes `stack(1)` from the current stack |
| `ret0`        | `buzzvm_ret0(VM)`         | Returns from a closure call without returning a value to the caller |
| `ret1`        | `buzzvm_ret0(VM)`         | Returns from a closure call and returns the current `stack(1)` to the caller |
| `add`         | `buzzvm_add(VM)`          | Pushes the result of `stack(1) + stack(2)`, pops operands |
| `sub`         | `buzzvm_sub(VM)`          | Pushes the result of `stack(1) - stack(2)`, pops operands |
| `mul`         | `buzzvm_mul(VM)`          | Pushes the result of `stack(1) * stack(2)`, pops operands |
| `div`         | `buzzvm_div(VM)`          | Pushes the result of `stack(1) / stack(2)`, pops operands |
| `mod`         | `buzzvm_mod(VM)`          | Pushes the result of `stack(1) % stack(2)`, pops operands |
| `pow`         | `buzzvm_pow(VM)`          | Pushes the result of `stack(1) ^ stack(2)`, pops operands |
| `unm`         | `buzzvm_unm(VM)`          | Pushes `-stack(1)`, pops operand |
| `and`         | `buzzvm_and(VM)`          | Pushes the result of logical `stack(1) AND stack(2)`, pops operands |
| `or`          | `buzzvm_or(VM)`           | Pushes the result of logical `stack(1) OR stack(2)`, pops operands |
| `not`         | `buzzvm_not(VM)`          | Pushes the result of logical `NOT stack(1)`, pops operand |
| `eq`          | `buzzvm_eq(VM)`           | Pushes the result of `stack(1) == stack(2)`, pops operands |
| `neq`         | `buzzvm_neq(VM)`          | Pushes the result of `stack(1) != stack(2)`, pops operands |
| `gt`          | `buzzvm_gt(VM)`           | Pushes the result of `stack(1) > stack(2)`, pops operands |
| `gte`         | `buzzvm_gte(VM)`          | Pushes the result of `stack(1) >= stack(2)`, pops operands |
| `lt`          | `buzzvm_lt(VM)`           | Pushes the result of `stack(1) < stack(2)`, pops operands |
| `lte`         | `buzzvm_lte(VM)`          | Pushes the result of `stack(1) <= stack(2)`, pops operands |
| `gload`       | `buzzvm_gload(VM)`        | Pushes the global variable corresponding to string at `stack(1)`, pops operand |
| `gstore`      | `buzzvm_gstore(VM)`       | Stores `stack(1)` into global variable whose name is at `stack(2)`, pop operands |
| `pusht`       | `buzzvm_pusht(VM)`        | Pushes an empty table on the current stack |
| `tput`        | `buzzvm_tput(VM)`         | Performs `t[k] = v`; `v` is `stack(1)`, `k` is `stack(2)`), `t` is `stack(3)`; pops operands |
| `tget`        | `buzzvm_tget(VM)`         | Pushes `t[k]` on the current stack; `k` is `stack(1)`), `t` is `stack(2)`; pops operands     |
| `callc`       | `buzzvm_callc(VM)`        | Calls the closure at `stack(1)` as a normal closure |
| `calls`       | `buzzvm_callc(VM)`        | Calls the closure at `stack(1)` as a swarm closure |
| `pushf CONST` | `buzzvm_pushf(VM, CONST)` | Pushes a floating-point constant on the current stack |
| `pushi CONST` | `buzzvm_pushi(VM, CONST)` | Pushes a 32-bit signed integer constant on the current stack |
| `pushs SID`   | `buzzvm_pushs(VM, SID)`   | Pushes a string (identified by the string id `SID`) on the current stack |
| `pushcn ADDR` | `buzzvm_pushcn(VM, ADDR)` | Pushes the native closure at address `ADDR` on the current stack |
| `pushcc CID`  | `buzzvm_pushcc(VM, CID)`  | Pushes the C closure identified by the id `CID` on the current stack |
| `pushl ADDR`  | `buzzvm_pushl(VM, ADDR)`  | Pushes the lambda at address `ADDR` on the current stack; it gets a copy of all the local variables of the function that runs |
| `lload IDX`   | `buzzvm_lload(VM, IDX)`   | Pushes the local variable at index `IDX` on the current stack (index 0 is `self`); for a cell, its value |
| `lstore IDX`  | `buzzvm_lstore(VM, IDX)`  | Stores `stack(1)` into the local variable at index `IDX`, pops operand; a cell keeps the value |
| `lremove N`   | `buzzvm_lremove(VM, N)`   | Removes the last `N` local variables |
| `jump POS`    |                             | Sets the program counter to `POS` |
| `jumpz POS`   |                             | If `stack(1)` is false (`nil`, `0` or `0.0`), sets the program counter to `POS`; pops operand |
| `jumpnz POS`  |                             | If `stack(1)` is true, sets the program counter to `POS`; pops operand |
| `lcell IDX`   |                             | The local variable at index `IDX` becomes a new cell that holds `stack(1)`; pops operand |
| `closure FUN` |                             | Pushes a closure of function `FUN` of the function table, with its captures |

A cell holds a local variable that closures share (captures by reference, D1 in the rewrite plan): the function that
declares the variable and the closures that capture it all see the same value. Scripts never see cells: `lload` gives
their value.

## Layout of an Assembly File

An assembly file has these parts:

1. Optionally, the line `.version 2`. Without it, `bzzasm` writes bytecode of Buzz 1 (version 1), which has no function
   table and can't hold `lcell` and `closure`.
2. The strings. A line `!N` gives their number, then each string has its own line. Strings are written in double
   quotes, with the escapes `\n`, `\t`, `\r`, `\\`, `\"` and `\xNN` (any other character below 32), so a string can
   hold any character but the zero byte. The first string has id 0, the next one id 1, and so on. A line that starts
   with `'` instead of `"` holds the rest of the line, unchanged; older versions of `bzzparse` wrote strings this way,
   and `bzzasm` still reads them.
3. The code. A line `@name` defines a label, which stands for the address of the next instruction. Instructions start
   with a tab; their argument can be a number or a label. Lines that start with `#` are comments, and empty lines are
   ignored.
4. Directives, in any order after the strings:
   * `.fun @entry PARAMS SLOTS CAPTURE...`: a function of the function table (version 2 only). The first `.fun` is
     function 0 for `closure`, the next one function 1, and so on. `PARAMS` is the number of parameters, `SLOTS` the
     number of local slots (`self`, the captures, the parameters and the variables), and each `CAPTURE` is the index of
     the local variable of the function that runs `closure`, which the closure gets. `bzzasm` computes the stack size.
   * `.function NAME @start @end`: the function `NAME` has its instructions between the two labels. The global code of
     the script is the function `<script>`, and a lambda takes the name of the variable or key it is assigned to, or
     `<lambda>`. For the debugger.
   * `.local NAME SLOT @from @to`: between the two labels, the local variable `NAME` is at index `SLOT` of the current
     function. For the debugger. A lambda lists the variables it captures; with version 1, it lists all the variables it
     can see from the function around it. When two variables visible at the same address have the same name, the one
     with the higher index hides the other.

For example, for `function f(a) { var b = a * 2  return function() { return a + b } }`:

```
.version 2

!1
"f"

	pushs 0	|1,10,/home/me/f.bzz
	closure 0	|1,10,/home/me/f.bzz
	gstore	|1,10,/home/me/f.bzz
	nop

# <script>
@L3
	done	|2,1,/home/me/f.bzz
@L4

# f
@L1
	pushnil	|1,21,/home/me/f.bzz
	lstore 2	|1,21,/home/me/f.bzz
@L5
	lload 1	|1,25,/home/me/f.bzz
	pushi 2	|1,29,/home/me/f.bzz
	mul	|1,27,/home/me/f.bzz
	lstore 2	|1,21,/home/me/f.bzz
	closure 1	|1,39,/home/me/f.bzz
	ret1	|1,32,/home/me/f.bzz
	ret0	|1,67,/home/me/f.bzz
@L2

# <lambda>
@L6
	lload 1	|1,59,/home/me/f.bzz
	lload 2	|1,63,/home/me/f.bzz
	add	|1,61,/home/me/f.bzz
	ret1	|1,52,/home/me/f.bzz
	ret0	|1,65,/home/me/f.bzz
@L7

.function <script> @L3 @L4
.function f @L1 @L2
.function <lambda> @L6 @L7
.local self 0 @L1 @L2
.local a 1 @L1 @L2
.local b 2 @L5 @L2
.local a 1 @L6 @L7
.local b 2 @L6 @L7
.local self 0 @L6 @L7

.fun @L1 1 3
.fun @L6 0 3 1 2
```

The lambda captures `a` and `b` (slots 1 and 2 of `f`), which become its slots 1 and 2. Neither changes after the
lambda is made, so the lambda gets copies; a variable that changes would be declared with `lcell`, and the lambda would
share its cell.

When the VM loads a script, it runs the code up to the first `nop`: there the compiler puts the definitions of the
functions.

## The Bytecode

Bytecode of version 2 starts with a header, then holds the code part. Numbers are little endian.

| Bytes | Content |
|-------|---------|
| 4     | magic number: two zero bytes, then `BZ` |
| 2     | version: 2 |
| 2     | 0 |
| 8     | fingerprint: 64-bit FNV-1a hash of all the bytes after it |
| 4     | number of functions |
|       | for each function: entry (4), parameters (2), local slots (2), stack size (2), number of captures (2), then the index of each capture (2 each) |
|       | the code part |

The code part has the layout of Buzz 1: the number of strings (2 bytes), the strings (each one ends with a zero byte),
then the instructions, one byte each, followed by a 4-byte argument for `pushf` and those after it in the table above.
Addresses (jumps, function entries, positions in the debugging information) count from the start of the code part.
Bytecode of Buzz 1 (version 1) is the code part alone. `bzzc --target=classic` writes it, for the VM of Buzz 1 and
BittyBuzz.

A call with more arguments than the function has parameters drops the extra ones (version 2), and a missing argument is
`nil`.

The VM reads both versions. Before it runs anything, it checks the bytecode and refuses it with the error
`BUZZVM_ERROR_BCODE` and a message if:

* the fingerprint does not match, or the header, the function table or a string is cut;
* an instruction is unknown, cut, or `lcell` and `closure` appear in bytecode of version 1;
* a jump, a function entry or the address of `pushcn` or `pushl` is not the start of an instruction;
* the code that can run reaches the end of the bytecode without `done`, `ret0`, `ret1` or `jump`;
* an instruction takes more values than the stack of its function holds, or the stack does not have the same depth on
  all paths to an instruction;
* `callc` or `calls` does not come right after the `pushi` that gives the number of arguments;
* a string id, a function of `closure`, or the index of a local variable in a function of the table is out of range.

Code that no path reaches is not checked, and can't run. The checks are in `buzzbcode.h`.

## Debugging Information

To make human-readable error reporting possible, assembly code can be annotated with extra information. Debugging annotations are added to each assembly code line. To mark the beginning of the information, the character `|` is used; after this character, the line number, column number, and file name are reported, separated by commas. No spaces are allowed before or after the commas. The file name is the rest of the line, so it can hold commas. Line and column counts start from 1. The position is that of the part of the script the instruction comes from: the operator of an operation, the name of a called function, the key of a table access. For example:

```
@__label_0
	pushs 0	|7,18,/Users/myuser/test.bzz
	pushi 2	|7,20,/Users/myuser/test.bzz
	gstore	|7,21,/Users/myuser/test.bzz
```

Debugging information is not mandatory for each line. In fact, the preamble of any Buzz assembly file (the part in which strings are recorded and global symbols are registered) has no associated debugging information.

### Tool support

* Debugging information is automatically generated by [bzzparse](../toolset.md#bzzparse) upon compiling a Buzz script.
* [bzzasm](../toolset.md#bzzasm) takes each assembly line and uses the assembly command to produce bytecode, and the associated debugging information to produce a debugging information file.
* The debugging information file (`.bdb`) holds the positions, the functions, the local variables and the fingerprint of the bytecode: the one in the header of bytecode of version 2, or the 64-bit FNV-1a hash of all the bytes of bytecode of Buzz 1. A debugger compares it with `buzzvm_fingerprint()`, to notice a `.bdb` that belongs to another version of the script. All numbers are little endian:

  ```
  "BZDB"  u16 version (2)  u16 0  u64 fingerprint
  u32 count, then for each source file:     u16 length, name
  u32 count, then for each position:        u32 offset, u32 line, u32 column, u32 file index
  u32 count, then for each function:        i32 start, i32 end, u16 length, name
  u32 count, then for each local variable:  i32 from, i32 to, u32 slot, u16 length, name
  ```

  Older `.bdb` files have no header, only positions: u32 offset, u64 line, u64 column, u16 length and file name, in the
  byte order of the machine that wrote them. `buzzdebug_fromfile()` reads both.
* [bzzdeasm](../toolset.md#bzzdeasm) performs the opposite process: it takes as input a bytecode file and a debugging information file, and produces an annotated assembly code file.
