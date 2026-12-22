# Buzz rewrite plan

Status: decisions D1-D14 and D18-D26 accepted as written, D15-D17 in principle (2026-12-12 and 13). Open points: 10.5,
11.5, 12.6, 13.6.
M0 is done. M1 is done and pushed to `buzz2` (2026-12-20): it waits for your review. M2 is done on `buzz2`
(2026-12-20), not committed yet: it waits for your review.
Base: `claude/eager-fermat` (6f2f38e), tagged `buzz-classic`. Working branch: `buzz2`.

## 1. Goals and rules

1. Fix every bug found in the review.
2. Make Buzz easier to write, for swarm behaviors in particular.
3. Make the language easy to extend: a new operator or statement should touch one grammar entry, one
   code generation function and, rarely, one opcode.
4. Keep the existing C API and syntax. Anything that breaks them is listed in section 3 and needs your yes.

## 2. Facts the plan is built on

**Who depends on us** (read from their GitHub default branches, not compiled):

| Project | What it uses |
|---|---|
| ROSBuzz | Stack API, neighbors, message queues, debug info. Fields: `state robot pc errormsg swarmmembers strings lsyms->syms` |
| BuzzKH4 | Same, plus the field `swarms` |
| BittyBuzz | No C API. `bo2bbo` reads our `.bo` layout and hard-codes our 47 opcode numbers |
| ARGoS plugin (ours) | Same as ROSBuzz, plus `stacks oldpc error outmsgs->queues`. We can update it |

All of them read objects as `o->i.value`, `o->f.value`, `o->s.value.str`, `o->t.value`, `o->u.value`, and they keep
using the pointer after `buzzvm_pop()`. That lifetime is part of the API even though it is not written down.

**Speed.** Release build, same machine:

| Workload | Buzz today | Python 3 | Lua |
|---|---|---|---|
| Loop, 1M iterations | 1.09 s | 0.048 s | 0.026 s |
| `fib(24)` | 0.28 s | 0.006 s | 0.003 s |
| Table, 20k integer keys | 0.26 s | 0.003 s | 0.001 s |

The profile is mostly `malloc`, `realloc`, `free` and `memmove`: each push allocates an object and each call allocates
several arrays. Tables have 10 fixed buckets, so they are quadratic.

**Spike.** A throwaway VM with unboxed values and one contiguous stack ran today's unmodified `loop.bo` and `fib.bo`
to completion at about 2.4 ns per instruction (73 ns today). It has no type checks, GC or bounds checks, and I did not
compare its results, so the target below is 10x, not 30x.

**Your earlier work, and where it lands**

| Source | Idea | Milestone |
|---|---|---|
| `tinkering/parser`, `pratt_parsing.org` | Pratt parser producing an AST | M1 |
| `tinkering/vm` | One contiguous stack | M3 |
| `tinkering/queue` | Outgoing queue ordered by size, urgency and age | M5 |
| `repl` branch | REPL, live swarm programming | M6 (choosing and querying robots, D15), M7 (REPL) |
| `reactive` branch | Arithmetic on reactive variables | M6 (operator overloading makes it a library) |
| `reactive` branch | `buzzrun` with a server that passes messages between robots | M8 (the mesh view, without a server) |
| `ideas.org` | Compact data in messages | M5 (wire format), later (bit fields) |
| `TypedBuzz` sketch | Static types | Not planned; the AST makes it possible later |

## 3. Decisions for you

D1-D10 are here, D11-D14 in section 10, D15-D17 in section 11, D18-D21 in section 12, D22-D26 in section 13. All were
accepted as recommended, D15-D17 in principle.

### D1. Closures capture variables by reference (changes behavior)

```ruby
function f() {
  var n = 0
  foreach(t, function(k, v) { n = n + 1 })
  log(n)   # today: 0. After: size(t)
}
```

Today a lambda copies every local of its parent. Accumulators have to be globals, and a local recursive lambda fails
because it captures itself as `nil`.

- **Breaks:** scripts that reassign a variable after capturing it and rely on the old value, such as
  `while(i < 3) { fs[i] = function() { return i } i = i + 1 }` (today 0 1 2, after 3 3 3).
- **Mitigation:** `for(var i = ...)` gets a fresh `i` on each iteration. The compiler can detect every affected capture
  exactly, so `bzzc --migrate` will list them. ~~`bzzc --std=1` keeps the old copying.~~ `--std=1` only gives back
  the five words (M2 decision, 2026-12-20); `--target=classic` copies, and refuses the captures that need sharing (M3).
- **Recommendation: yes.** This is the most surprising part of the language today.

### D2. `0.0` is false (changes behavior)

Today `0` and `nil` are false but `0.0` is true, although `0 == 0.0`.
**Recommendation: yes**, with a note in the migration guide.

### D3. New reserved words: `true`, `false`, `break`, `continue`

`true` and `false` are 1 and 0, so there is no new type. Today they are undeclared globals equal to `nil`, so
`while(true)` never runs. No shipped library uses these names as variables. Reserved words stay legal after a dot, and
`in` is special only inside `for(...)`, so `s.in()` still works.
**Recommendation: yes.**

### D4. Bytecode format

- New `.bo` layout: magic number, version, fingerprint, function table (parameters, locals, stack size), checked at
  load time.
- The fingerprint is the 64-bit FNV-1a hash of the bytes after it, the same value as in the `.bdb` (5.1). The VM
  checks it at load time and refuses damaged bytecode. Today's `.bo` files have no header: their fingerprint is the
  hash of the whole file, computed at load time, so the `.bdb` files of M1 stay valid.
- Opcodes 0-46 keep their numbers and meaning. New ones go after 46.
- The new VM also loads today's `.bo` files.
- `bzzc --target=classic` writes today's exact layout for BittyBuzz, and gives a clear error if the script uses a
  feature that needs a new opcode.

**Recommendation: yes.** Without the classic target, BittyBuzz would be stuck on the old compiler.

### D5. Wire format (old and new robots cannot share a swarm)

Needed to fix tables over 255 entries, 16-bit timestamps and deleted stigmergy keys. It also halves the size of floats
(8 bytes to 4) and adds a version number, so foreign packets are dropped and counted instead of crashing the robot.
**Recommendation: yes, with no support for the old format.** If you have robots in the field that you cannot update
together, tell me and I will add a compatibility mode.

### D6. Hide most of `struct buzzvm_s`

- **Stays public:** `state error errormsg pc oldpc robot swarms swarmmembers strings`, plus `lsyms->syms` for counting
  arguments.
- **Becomes private:** `stack stacks lsymts heap gsyms flist inmsgs outmsgs vstigs listeners rngstate` and similar.
  Each gets an accessor where one is missing.
- **Also breaks:** calling `buzzdict_foreach()` on a table's `t.value`. It will be a compile error, and the existing
  `buzztable_foreach()` replaces it. `buzzdict_size(o->t.value)` keeps working.

**Recommendation: yes.** Neither ROSBuzz nor BuzzKH4 touches the private ones.

### D7. Float width

Today: 32-bit. Your VM prototype used doubles, and GSL uses doubles internally.
**Recommendation: keep 32-bit by default,** and write the code against a `buzz_float_t` type so that 64-bit is a build
option. The wire format says which width was sent.

### D8. Tasks: behaviors that span several steps

```ruby
function patrol() {
  while(true) {
    set_wheels(10.0, 10.0)
    wait(50)                       # 50 control steps
    set_wheels(5.0, -5.0)
    wait_until(function() { return blobs_visible() })
  }
}
function init() { task.start(patrol) }     # runs at every step, see D12
```

Coroutines in the VM (`create`, `resume`, `yield`, `status`), with `task` as a small library on top. This replaces most
hand-written state machines and covers the purpose of `arrows.bzz`.

- **Limit:** a task cannot `yield` inside a function that host code calls with `buzzvm_closure_call()`. It gets a clear
  error. The built-in functions, such as `neighbors.foreach`, have no such limit (D19).
- **Recommendation: yes.** I expect this to be the biggest gain for robot code.

### D9. Prototypes and operator overloading

```ruby
var accum = vec2(0.0, 0.0)
for(rid, n in neighbors) accum += vec2.polar(force(n.distance), n.azimuth)

x = A * x + B * u                  # matrices
```

- `setproto(t, p)`: keys missing in `t` are looked up in `p`. Objects stop copying every method.
- Operators look for `__add`, `__mul`, `__eq`, `__iter`, `__index` and so on in the prototype, or in a C-side
  descriptor for user data.
- Prototypes are not sent over the network: the receiver gets a plain table.
- **Recommendation: yes.** It makes `vec2`, `mat` and reactives readable without special cases in the VM.

### D10. Returning several values

- Option A, destructuring: `var {distance, azimuth} = data` and `var [q, r] = divmod(7, 2)`. Functions still return
  one value.
- Option B, true multiple returns: `q, r = divmod(7, 2)`, as in your VM prototype. This changes the calling convention,
  and `buzzvm_ret1()` would need a sibling.

**Recommendation: A.** Buzz already returns tables everywhere, and A also helps with sensor data. B can be added later.

### Defaults unless you object

- The core stays in C (C11), not C++, for embedded targets and a stable ABI.
- `-x^2` means `-(x^2)`. Today `-2^2` is 4 and `-x^2` is -4; `api.md` and `syntax.md` also disagree.
- `and`/`or` short-circuit and still return 0 or 1, as documented.
- `%` still binds tighter than `*`, and bitwise operators tighter than `^`, as documented.
- Missing arguments are `nil` instead of an error when read.
- GSL becomes optional. Without it, `mat` does not exist.
- `foreach` visits tables in insertion order.

## 4. Language changes

### 4.1 Fixes that change what some scripts do today

Operator precedence and short-circuiting; `return` alone on a line; lambda parameters that hide parent names; a stray
`}` is an error; negative and mixed `%`; integer division by zero is an error; NaN comparisons; messages from one robot
are handled in order; `gaussian(s, m)` uses `m`; a file is included once; `clone()` rebinds methods; deleted stigmergy
keys no longer count in `size()`.

The other compiler bugs of M1 also change what some scripts do: a `var` in a block of the global code is global (it
crashed the VM); `return` outside a function is an error (it crashed the VM); `1.2.3` is an error (it was read as `1.2`);
a name that starts with `include` is a name; string escapes work; an empty script runs; a function created in a block
of the global code reads its first parameter (it read `self`).

### 4.2 Additions (all are syntax or type errors today, except where D1-D3 apply)

| Feature | Syntax | Milestone |
|---|---|---|
| Loop control | `break`, `continue` | M2 |
| Local loop variable | `for(var i = 0, i < n, i += 1) { }` | M2 |
| Compound assignment | `+= -= *= /= %=` | M2 |
| Comparison as a value | `x = a == b` | M1 (done) |
| Choose a value | `c ? a : b` | M2 |
| Default for `nil` | `x = v ?? 5` (0 is kept, unlike with `or`) | M2 |
| Array literal | `[10, 20, 30]`, keys 0, 1, 2 | M2 |
| Table literal | trailing comma; computed keys `{ [k] = v }` | M2 |
| Numbers | `1e-3`, `0xFF`; overflow is an error | M2 |
| Strings | `\xNN` (`\n \t \\ \"` and multi-line strings work since M1) | M2 |
| Local named functions | `function inner(a) { }` inside a function, as `api.md` already promises | M2 |
| Default parameters | `function f(x, gain = 1.0)` | M2 |
| Destructuring (D10) | `var {x, y} = pose.position` | M2 |
| Relative includes | looked up next to the including file first | M2 |
| Iteration | `for(k, v in t) { }`, safe while changing `t` | M4 |
| String building | `"robot " + id`, `string.format("%.2f", x)` | M4 |
| Rest parameters | `function f(a, rest...)` | M4 |
| Error handling | `error(msg)`, `assert(c, msg)`, `pcall(f, ...)` | M4 |
| Tasks (D8), prototypes and operators (D9) | above | M6 |

A newline keeps today's meaning: it ends a statement unless the next token can continue the expression. The exception
is `return`, where a newline always ends it. `f⏎(x)` stays a call and gets a warning.

### 4.3 Compiler warnings

On by default, never errors: assigning a global that is only ever assigned inside a function (usually a missing `var`),
unused locals, hiding a parent variable, unreachable code. `strict` at the top of a file turns the first one into an
error.

Two more:

- **Unknown names:** reading a name that no known file assigns and the robot does not provide. This needs the
  description of the robot (D24). Without one, the compiler lists these names in a single note instead.
- **`!` on a condition:** `!` is the bitwise "not", so `!(1 == 1)` is -2, which counts as true. The warning suggests
  `not`.

## 5. Target architecture

### 5.1 Compiler: new library `libbuzzc`

```
source -> lexer -> Pratt parser -> AST -> resolver -> code generator -> .bo + .bdb
                                                                     -> .basm (text, optional)
```

- **Lexer:** every token carries file, line and column. All strings are handled here, once.
- **Parser:** one table of operators with their binding powers. Reports several errors per run, not only the first.
- **Resolver:** assigns slots, finds captures and which ones are reassigned, and produces the warnings.
- **Code generator:** the position of each instruction comes from its AST node. That fixes the wrong lines in errors.
- **Debug information:** `.bdb` gets a version number, the names and slots of local variables, and a fingerprint of the
  script. The bytecode carries the same fingerprint, so a mismatch is noticed.
- **Use as a library:** `bzzc`, the REPL and the editor (section 12) call it directly. `bzzparse`, `bzzasm` and
  `bzzdeasm` remain as thin tools with the same options.

### 5.2 VM core

- **Values:** 16-byte tagged values stored directly in the stack and in tables. Numbers and `nil` never allocate.
  Strings, tables, closures and user data live on the heap.
- **`buzzobj_t` stays a pointer** to a union with today's member names. For heap types it points to the object itself.
  For numbers, `buzzvm_stack_at()` returns a temporary copy that is valid until the calling C function returns or,
  for host code, until the VM runs again. One difference from today: host code can no longer keep a pointer to a
  number in a global variable across steps. None of the projects in section 2 appears to do that.
- **Calls:** one contiguous stack of values and one array of frames. No allocation per call. Depth limit with a Buzz
  error.
- **No C between two script functions:** the built-in functions that call a closure (`foreach`, `map`, `reduce`, `filter`)
  hand the call to the VM and are resumed with its result. So the VM can pause anywhere, for a task (D8) or for the
  debugger (D19). Today 15 places call scripts from C: 12 are such loops, the others are message listeners and the two
  stigmergy conflict handlers.
- **Limits:** on instructions per call from the host and on memory (D23).
- **Closures:** an explicit list of captures. Captured variables that are never reassigned are copied; the others live
  in a small shared cell.
- **`self`:** still bound when a function is stored in a table, so callbacks such as `neighbors.listen("t", obj.handler)`
  keep working. A call through `x.f()` uses `x`, which fixes `clone()` and makes prototypes possible.
- **Tables:** an insertion-ordered hash with a fast path for keys 0..n-1. Iteration tolerates changes.
- **Garbage collector:** mark and sweep, triggered by allocated bytes, run only between instructions. Anything handed
  to a C function is kept alive until that function returns.
- **Strings:** interned in a hash table and collected like other objects, with 32-bit ids.
- **Errors:** every failure is a Buzz error with file, line and call trace. No `abort()` in the library.
  New `buzzvm_clear_error()` lets a robot recover.
- **Same input, same run:** nothing a script can see depends on memory addresses, on when the garbage collector runs,
  or on the order of a hash table. Replay (D17) needs this.
- **Bytecode check at load:** jump targets, slots and stack depth are verified once, so the main loop can skip those
  checks safely.

### 5.3 Swarm layer

- **Codec:** one module for encoding and decoding, with bounds on size and depth. Bad packets are dropped and counted.
- **Header:** every message starts with the format version and a network number (D26).
- **Time:** ages and durations travel in real time, not in steps (D22).
- **User data:** a C type can supply encode and decode functions, so matrices can be sent.
- **Stigmergy:** deletions are kept as markers with a timestamp and expire later. Timestamps are 32-bit.
  A query for an unknown key is forwarded once per robot, not forever.
- **Outgoing queue:** one queue per message type with a size limit, and a replaceable scheduler. The default mixes
  types fairly. Your size/urgency/age scheme can be plugged in.
- **Editor traffic:** a message type of its own, with a limited share of each packet (D20).

### 5.4 C API additions

`buzzvm_register(vm, "name", f)`, typed argument readers (`buzzvm_arg_int`, `_float`, `_string`, with good error
messages), typed user data, `buzzvm_clear_error()`, message statistics, recording a run (D17), breakpoints
and stepping (D19), allowing an editor to observe the robot (D20), the length of a step (D22), limits (D23), the network
number (D26), and compiling from a string (in `libbuzzc`).

On top of this API there is a host library that runs a robot's main loop (D25). Using it is optional.

`libbuzz` gets a version number that its file name carries, because M3 breaks binary compatibility.

## 6. Milestones

Each one ends with all tests passing and a VM that ARGoS can use. Sizes are rough estimates of new code.

### M0. Safety net: done

- [x] Branch `buzz2` from `claude/eager-fermat`; tag `buzz-classic` on the same point.
- [x] `ctest` works from the build directory; the older test programs are registered.
- [x] Language tests (`src/testing/lang`): scripts with their expected output in comments.
- [x] Multi-robot simulator (`bzzsim`) with lost, late and reordered messages and dying robots, and tests for it
      (`src/testing/swarm`).
- [x] C API test with the call patterns of ROSBuzz, BuzzKH4 and the ARGoS controller.
- [x] Fuzzers for scripts, bytecode and messages. Benchmarks.
- [x] `-DBUZZ_SANITIZE=ON` for memory checks; CI for Linux and macOS. CI starts working when the branch is pushed.

Each known bug has a test that is expected to fail, marked with the milestone that fixes it. When a bug is fixed, its
test complains until the mark is removed.

Not covered by a test: the memory leak after a lost conflict (the leak checker is off), the debugger, and the ARGoS
controllers (Reset after an error, integer arguments, eye-bot `rotate()`).

Two bugs are already fixed, because they made every script fail under the sanitizers: functions registered twice
(`buzzvm_function_register`) and a signed shift in `buzzmsg_deserialize_u32`.

### M1. Compiler front end (about 3,700 lines; replaces 2,560)

- [x] Lexer, AST, Pratt parser, resolver, code generator for today's instructions. Same syntax as now.
- [x] `bzzparse`, `bzzasm`, `bzzdeasm`, `bzzc` on top of `libbuzzc`; correct string quoting in `.basm`.
- [x] Debug information with local variables and the script fingerprint (D18, D19).
- [x] Compare with the old compiler: run every script through both, on the old VM, and compare the output. Each
      difference must match an entry in 4.1.

**Done when:** all compiler bugs are closed, the fuzzer finds no crash, and error positions are right.

Notes from M1:

- `libbuzzc` is `src/buzz/buzzc*.c` (about 3,300 lines with `bzzc`), with the public header `buzzc.h`. `bzzc` is now a C program;
  `bzzparse` and `bzzasm` give the same files as `bzzc`, and every language test checks it. `BZZPARSE` and `BZZASM` are
  no longer used, and `BuzzConfig.cmake` no longer needs `bzzparse` and `bzzasm` to find Buzz.
- **Fingerprint:** a 64-bit FNV-1a hash of the whole bytecode, stored in the `.bdb`. A debugger compares it with the hash
  of the bytecode it runs. Today's bytecode has no room for it without breaking today's VMs, and it does not need it:
  the hash is computed from the bytecode. So "the bytecode carries the same fingerprint" (5.1) moves to M3, with the
  new bytecode format (D4). **Confirmed** (2026-12-20): the fingerprint will be in both the bytecode and the `.bdb`.
- `.bdb` version 2 starts with `BZDB` and holds files, positions, functions and local variables, in little endian.
  `buzzdebug_fromfile()` still reads the old format. The format is in `assembler.md`.
- Precedence, from loosest: `or`, `and`, `not`, comparisons, `+ -`, `* /`, `%`, unary `-`, `^`, shifts, `& |`, `!`.
  Only the logical operators and unary minus moved; the rest is as in Buzz 1.
- Two additions came for free, as they were syntax errors: comparisons as values (4.2), and reserved words after `.`
  and as table keys (`t.if`, `{ .while = 1 }`).
- String ids follow the order of the script, as in Buzz 1, because `foreach` visits tables in the order of the ids.
  This can go when `foreach` follows insertion order (section 3, "Defaults unless you object").
- Errors: up to 20 per run, each with its position and the line of the script. Nesting deeper than 1000 levels stops
  the compilation.
- Outside the compiler: table errors point to the table operation (`buzzvm_step` sets `oldpc`, one line), the
  assembler no longer leaks its labels, and `buzzdebug_tofile()` returns 1 when it can't open the file (it returned 0,
  which means success).
- Comparison (`src/testing/compare`): 144 scripts, no unexpected difference. The 17 expected ones are in
  `expected.txt`.
- Fuzzing: 8,000 damaged scripts, 5,000 of them with the sanitizers and the leak checker, and hand-made extreme inputs:
  no crash, hang or leak. `fuzz/scripts` now also checks that `bzzasm` rebuilds the same bytecode from the assembly.
- Fixed after M1, as CI showed them: `buzzvm_destroy()` did not free the error message, and removing from a `buzzset`
  leaked the element. Removing a node with two children also destroyed the element that took its place, which stayed
  in the set (`capi/set` checks it now). CI runs Linux and macOS, with and without sanitizers.
- Public headers have Doxygen comments, and `doc/Doxyfile` builds the C API reference (`doxygen doc/Doxyfile`). The
  headers of `libbuzzc` and of the debug information have no warnings. About 270 members of the older headers have no
  comment yet: 160 in the ARGoS classes, the rest mostly in `buzztype.h`, `buzzutils.h` and `buzzmath.h`.
- Found and left for M3: when a function gets more arguments than it has parameters, the lambdas it creates read the
  extra arguments instead of their own parameters (`lang/bug_extra_arguments_lambda`). Buzz 1 does the same; the VM
  has no instruction to cut the local variables to a size.

### M2. Language, part 1: compile-time features (about 1,200 lines)

- [x] The M2 rows of 4.2, D3, the warnings in 4.3, `--migrate` and `--std=1`. Reserve `import` (D13).
- [x] Robot descriptions (D24), with files for the ARGoS robots and ROSBuzz.
- [x] Update `syntax.md`, `api.md` and `buzz-mode.el`.

None of these needs a new VM, so you can use them early.
**Done when:** every feature has tests and documentation, and the shipped libraries compile without warnings.

Notes from M2:

- About 1,830 lines more in `libbuzzc` (now about 5,200 with `bzzc`). The new file `buzzc_check.c` holds the
  checks that need the whole script: globals, unknown names, robots and numbers of arguments.
- **VM change brought forward from M3, confirmed** (2026-12-20). Default parameters need to know whether an argument was given,
  and today's VM does not say how many arguments a script function got. So `LLOAD` past the end of the local variables
  now gives `nil`, and `LSTORE` past the end fills the gap with `nil`: a missing argument is `nil`, which is the M3
  behavior (`lang/bug_missing_arguments` passes now). Inserting past the end of a `buzzdarray` recursed forever; fixed.
  A function with a default parameter starts with `LLOAD n; LSTORE n` on its last parameter, then
  `if(p == nil) p = default` for each defaulted one. On an older VM, a call that leaves out a defaulted argument stops
  with an error; everything else in M2 runs on today's VM.
- **Decisions I made, confirmed** (2026-12-20):
  - `??` binds tighter than comparisons and looser than `+ -`, and groups to the right, as in Swift and Kotlin:
    `t.n ?? 0 > 1` is `(t.n ?? 0) > 1`. `? :` is the loosest operator and groups to the right.
  - A default applies when the argument is missing or `nil`, as with `??`. Defaults must be the last parameters.
  - `--std=1` only gives back the five words (`true`, `false`, `break`, `continue`, `import`); the rest is Buzz 2.
    `--migrate` reads the script as `--std=1` does, prints what changes meaning, and writes no file. It lists operator
    precedence (`not`, `-x^y`, `a or b and c`), calls on the right of `and`/`or`, `return` with a value on the next line,
    a file included twice, lambda parameters that hide parent names, captured variables assigned after their
    declaration (D1), and the reserved words used as names.
  - `strict` is not a reserved word: it counts only as the first word of a file, alone on its line.
  - Messages are sorted by file and line, whatever pass found them.
- **Compound assignment** on `t.k` and `t[k]` computes the table and the key once. Without a SWAP instruction this
  needs temporaries: hidden local variables in functions, and the hidden globals `$1` and `$2` in the global code, which
  has no local variables. A script can't name them, and they are set back to `nil` after the statement.
- **Local named functions** behave like `var f = function() {}`: the function gets a copy of the variables before `f`
  has its value, so it can't call itself until D1 (M3). The compiler warns; `lang/new_capture_by_reference` has the case.
- **Robot descriptions:** the syntax of 13.3, plus `function a.b.c(...)` and `var a.b` for names in tables, defaults for
  optional arguments, `rest...` (only in descriptions until M4), and `include`, looked up next to the description. A
  robot is named after its file. The names of the VM are a description built into the compiler, with their numbers of
  arguments. A test counts if it is `x`, `x != nil`, `not x`, `x == nil` (for `else`), or the left side of `and`, `or`
  and `? :`. A name that only some robots have gets one warning, at its first unguarded use.
- **Robot files** (`src/robots`, installed in `share/buzz/robots`): `footbot`, `eyebot` and `spiri` share
  `argos/common.bzi`, all from the controller sources. `rosbuzz` comes from `MISTLab/ROSBuzz`, branch master
  (`buzz_utility.cpp`, `buzzuav_closures.cpp`); its numbers of arguments are those of `buzzvm_lnum_assert`, or of the
  arguments the function reads. The description says `BVMSTATE`, the right name (confirmed); ROSBuzz master misspells
  it `BMVSTATE` where it sets it.
  `buzz_make()` takes `ROBOTS footbot ...`. `bzzc --robot robots/footbot` also searches the include path.
- **Warnings:** all of 4.3, plus calls with the wrong number of arguments, a captured variable that is still `nil`
  (`var f = function() { f() }`), and `(` or `[` at the start of a line. `log` counts as built in, although the host
  gives it (decided 2026-12-20): every host has it, and otherwise almost every script got the note about unknown names.
- **Libraries:** `matrix.bzz`, `table.bzz` and `queue.bzz` no longer leak globals (`lang/bug_library_globals` passes),
  and `arrows.bzz` no longer hides a parameter. The M4 item stays for the rest of the rewrite. The test scripts got the
  `var` declarations the warnings asked for. `lang/shipped_libraries` checks that the libraries compile without
  warnings.
- **Tests:** 18 new language tests, one per feature or warning, plus C API tests for the new functions. `runtest.py`
  has `#@ warnings`, `#@ compile-only` and `#@ bzzc OPTIONS`, and a test fails on a warning it does not expect.
- **Comparison:** 150 scripts, no unexpected difference; three new expected ones (`bug_exponent`,
  `bug_integer_overflow`, `testio`). The tool now counts a script that only the new compiler accepts as a 4.2
  addition, not a difference, and passes the `#@ bzzc` options of a test.
- **Fuzzing:** 4,500 damaged scripts, 1,500 of them with the sanitizers, with random `--std=1`, `--migrate`, `-w` and
  robot descriptions, some of them damaged too: no crash or hang. `fuzz/scripts` does the same with fewer inputs.
- `buzz-mode.el` was rewritten after M2 (2026-12-20, on your request). Fixed: highlighting failed (a face that doesn't
  exist), indentation counted brackets in strings and comments and ignored bodies without braces, TAB moved the cursor,
  single-quoted strings and comment commands did not work, part of a name such as `myVar` looked like a constant, and
  the byte compiler gave about 30 warnings. Added: Flymake with `bzzc`, `C-c C-c` to compile, completion and Eldoc
  from the built-in names and the robot descriptions (with their comments), Imenu, electric brackets, package headers.
  `buzz-robots` and `buzz-include-path` go in `.dir-locals.el`. A lambda in a call is now indented one step, not two.
  `src/testing/emacs` has 23 tests, run by `ctest` when Emacs is installed; CI installs it on Linux.
  For it, `bzzc` got `--check` (messages only, no file) and `--builtins` (prints the built-in names as a
  description), and `libbuzzc` got `buzzc_builtin_names()`.

### M3. VM core (about 6,700 lines; replaces about 3,700)

- [ ] Values, heap, strings, tables, frames, errors, bytecode format and loader (D4, D6, D7). All but the errors of step 4.
- [x] The bytecode carries the fingerprint (D4, 5.1). The loader checks it and refuses damaged bytecode; for today's
      `.bo` files it computes it.
- [x] Captures by reference (D1), `0.0` (D2).
- [ ] The existing libraries and swarm code run on top through the public C API.
- [ ] Pause and resume at any instruction, also inside `foreach` and similar functions (D19).
- [ ] `failsafe()` (D16). Recording a run, and a minimal `bzzreplay` that repeats it and compares (D17).
- [ ] Length of a step (D22), limits on instructions and memory (D23).
- [ ] First version of the host library (D25): main loop, errors, limits, recording. `bzzsim` and ARGoS use it.
- [ ] ARGoS plugin: use accessors, and fix Reset after an error, integer arguments and the eye-bot `rotate()`. Robots
      stop when their script fails; motion commands that expire (D16). The Qt editor keeps working, without new features.
- [ ] Library version number. `bzzsim` is installed with the other tools, so that people can test their own scripts.
- [ ] Build ROSBuzz and the Buzz part of BuzzKH4 against the new library, with your help.

**Done when:** the C API test passes, ROSBuzz and BuzzKH4 compile, today's `.bo` files run, all VM bugs are closed, the
sanitizers are clean, loop and `fib` are at least 10 times faster with linear table growth, and every script in the test
suite can be recorded and replayed with the same result.

M3 goes in seven steps, each ending with all tests passing:

1. New core under today's bytecode: values, heap and collector, strings, tables, frames, interpreter for the 47
   opcodes of today, the `buzzobj_t` layer, D6, the VM bugs of section 7. Benchmark. **Done** (notes below).
2. New `.bo` format, loader, fingerprint and bytecode check (D4); captures by reference (D1): new opcodes, compiler,
   `--target=classic`, `bzzasm`/`bzzdeasm`; the lambda that reads an extra argument. **Done** (notes below).
3. No C between script functions: `foreach` and the others are resumed by the VM; pause and resume (D19).
4. Errors with file, line and trace, `buzzvm_clear_error()`, `failsafe()` (D16), step length (D22), limits (D23).
   Errors get kinds that fit: until then, division by zero and bad table keys say "type mismatch".
5. Recording and `bzzreplay` (D17), tried on every test script.
6. Host library (D25), `bzzsim` and ARGoS on top of it, the ARGoS fixes, library version, `bzzsim` installed.
7. C API additions of 5.4 (typed arguments, `buzzvm_register`), test builds of ROSBuzz and BuzzKH4.

Notes from M3, step 1:

- **New files:** `buzzvm_int.h` (internal, not installed, not in the API documentation) and `buzztbl.c`. Rewritten:
  `buzzvm.c`, `buzzheap.c`, `buzzstrman.c`, most of `buzztype.c`. The other modules changed where they used the
  fields that are now private.
- **Values and heap** as in 5.2. A heap object is a header (list link, creation number, size) followed by today's
  `union buzzobj_u`, so `o->t.value` and the others keep working. Strings are interned with 32-bit ids; the id of
  bytecode string *i* is still *i*. Globals are an array indexed by string id. Tables keep insertion order, with an
  open-addressing index, and no index at all while the keys are 0..n-1. One stack of values, one of local variables,
  one array of frames.
- **`buzzobj_t` for C code:** heap objects are handed out directly and stay alive until the C function returns
  (for host code, until the VM runs again). Numbers and `nil` are temporary copies with the same lifetime. A library
  that stores a value in a C structure (stigmergy, outgoing messages) keeps a heap copy of it, which the collector
  marks. Measured cost of the layer: a million calls of `math.abs()` take 0.24 s instead of 2.75 s, so the fallback of
  section 8 is not needed.
- **C API changes (D6, accepted):** `struct buzzvm_s` keeps `bcode bcode_size pc oldpc lsyms strings swarms
  swarmmembers state error errormsg robot`. `buzzheap_t` is gone. String ids are `uint32_t` (`buzzvm_pushs()`,
  `buzzstrman_*`). A closure object has `ncaps` instead of `actrec`. `buzzdict_foreach()` on a table does not compile;
  `buzztable_foreach()` now goes in insertion order and allows changes to the table. New: `buzzvm_stack_size()`,
  `buzzvm_stack_get()`, `buzzvm_stack_type()`, `buzzvm_stack_int()`, `buzzvm_stack_float()`,
  `buzzvm_set_max_depth()`, `buzzvm_globals_foreach()`, `buzzvm_call_depth()`, `buzzoutmsg_queue_count()`, and the
  `buzz_float_t` type (D7). `buzzobj_getuserdata()` compiles now. The ARGoS controller and its Qt state tree use only
  these.
- **Behavior:** integers wrap on overflow; integer division and remainder by zero are errors; `%` has the sign of the
  divisor; shifts use the low 5 bits of the count; comparisons with NaN are false; functions can be compared for
  equality; tables and other objects are ordered by creation, not by address; a float key with an integral value is
  the same as the integer key; tables, closures and NaN as keys are errors; `0.0` is false (D2); more than 10,000
  nested calls is an error. In a function called through `x.f()`, `self` is `x`; through `f()`, it is the table `f`
  was stored in. Every value a script sees is the same from run to run.
- **Bugs closed** (section 7): `foreach` with changes, native functions in `foreach` (they still run through C
  until step 3, but correctly), `%`, division by zero, NaN, comparing functions, `t[{}]`, `clone` (cycles and
  `self`), endless recursion, `buzzobj_eq()` on strings, `buzzobj_getuserdata()`, the `buzzvm_tget()` message, the
  Qt state tree leak. Also two of M5: the double `onconflict` (the handlers are no longer freed by hand) and the
  conflict leak (the copy of the losing entry was never freed). 14 tests lost their `xfail` line. `fuzz/messages` passes too (20,000 damaged messages, five seeds): decoding now checks bounds
  and depth. The rest of the M5 message work stays.
- **Debugger:** `buzzdebug_backtrace()` reads the frames (it showed the same place at every level), and
  `buzzdebug_stack_dump()` no longer leaks.
- **Speed** (Release builds, best of 3, on this 2016 laptop):

  | Benchmark | Before | Now | |
  |---|---|---|---|
  | `fib` | 0.336 s | 0.024 s | 14x |
  | `loop` | 1.501 s | 0.100 s | 15x |
  | `swarm` | 1.928 s | 0.281 s | 6.9x |
  | `table` | 1.144 s | 0.007 s | 165x |
  | `vectors` | 0.145 s | 0.021 s | 6.9x |

  Table growth is linear: 1.28 million entries take 0.37 s. The whole test suite (Debug build) takes 27 s instead of
  245 s.
- **Checks:** all tests pass, also with the sanitizers. Every script of the repository, compiled once and run on the
  old and the new VM, prints the same, except the 14 fixed bugs, runtime errors that now have a message instead of
  "(no message)", `testtable` (insertion order instead of hash order), and `shape_buzz`, which no longer times out.
  ARGoS: 30 foot-bots for 300 steps with neighbors, stigmergy, swarms and listeners, without errors. With a broadcast
  at every step, stigmergy messages never leave the queue; that is the old queue order, for M5.

Notes from M3, step 2:

- **New files:** `buzzbcode.h` (public) and `buzzbcode.c`: reading, checking and writing bytecode. Changed: the
  compiler (`buzzc_resolve.c`, `buzzc_gen.c`), `buzzvm.c`, `buzzheap.c`, `buzzasm.c`, `buzzdebug.c`.
- **Format (D4):** magic `00 00 'B' 'Z'`, version 2, the fingerprint, then the function table (entry, parameters,
  local slots, stack size, and the slot of each capture in the function that creates the closure), then today's
  layout (strings, code), which is all a version 1 file holds. Addresses count from the start of that part, so the
  `.bdb` format does not change; its fingerprint is the one in the header. The table is documented in
  `assembler.md` and `buzzbcode.h`.
- **New opcodes:** 47 `lcell n` (slot `n` becomes a cell holding the value on the stack) and 48 `closure n` (a
  closure of function `n` of the table; slot 0, `self`, is always captured). `lload` and `lstore` go through a cell.
  A cell is an internal heap type: scripts and the C API never see one.
- **D1 in the compiler:** each function has its own slots: `self`, the captures, the parameters, the variables. A
  captured variable gets a cell only when something can change it after the closure is made: it is assigned after its
  declaration (outside the step of its own `for(var ...)`), or it is captured before it has its value (a recursive
  lambda, a default that uses a later parameter). The others are copied, as in Buzz 1, which keeps most closures as
  cheap as today. The variable of `for(var ...)` gets a new cell at each iteration, before the step runs; a `var` in a
  loop body gets a new cell each time it is declared. Local named functions can call themselves now.
- **The lambda that reads an extra argument:** a closure of the table drops the arguments beyond its parameters.
- **`--target=classic`** writes today's layout, opcodes 0-46 only, with today's slot numbering (a lambda sees all the
  slots of its parent), so `.bo` and `.bdb` are byte for byte those of step 1 for all 125 scripts that both compile. It
  refuses, with an error that names the variable, a capture that would need a cell. Only two scripts of the repository
  are refused, both correctly: the D1 test and a compound assignment test that changes a captured counter. With this
  target an extra argument still shifts the lambda's parameters, as in Buzz 1.
- **`--std=1` does not copy** (it only gives back the five words, as decided in M2). Copying is a property of the
  bytecode, so it belongs to the target; one compiler mode that copies for the new VM would be a third behavior to test
  and document, for scripts that `--target=classic` either runs the same or refuses. `--migrate` lists the captures
  that change.
- **The check at load time** (`buzzbcode_read()`): the fingerprint; a linear decode (known opcodes, complete
  instructions, no new opcodes in version 1); jump targets, function entries and `pushcn`/`pushl` addresses at
  instruction starts; then an abstract run from the global code, every function of the table and every
  `pushcn`/`pushl` target: the same stack depth on all paths, no underflow, `callc`/`calls` right after the `pushi` of
  the argument count, string ids, slots and captures in range, no path off the end. The stack size of each function is
  computed by `buzzbcode_write()`, and the check refuses a smaller one. Errors are `BUZZVM_ERROR_BCODE` with a message.
  The interpreter dropped the bounds checks of jump targets and arguments, and the check of `pc` at every
  instruction: `pc` is checked against the bitmap of checked instructions only where it comes from data (a call, a
  return). The checks of stack and slot capacity stay, because C code can change the stack between instructions.
- **`bzzasm`/`bzzdeasm`:** `.version 2` and `.fun @entry params slots captures...`; without `.version 2`, `bzzasm`
  writes version 1. `bzzdeasm` prints the table and the fingerprint.
- **Checks:** all 125 tests pass, also with the sanitizers; `fuzz/bytecode` lost its `knownbug` line, and now damages
  bytecode of both versions and gives most damaged version 2 files a correct fingerprint, so that the check of the code
  sees the damage (7,000 inputs, 4,000 of them with the sanitizers, no crash). Damaged bytecode that passes the check
  can loop forever (`lload 1` becoming `lload 96` gives `nil < 3`, which is true): about one input in 1,300. Until step
  4 limits instructions, the fuzzer counts these hangs without failing; step 4 makes them fail again. New tests: `closures_shared`,
  `target_classic`, `compile_classic_errors`, the version 1 cases of `capi/compiler`. Every script, compiled with each
  target and run on the new VM, prints the same, except `bug_extra_arguments_lambda`. Scripts compiled by the Buzz 1
  compiler (tag `buzz-classic`) load and run; they print what they printed with the step 1 VM, except the fixed bugs.
  The only Buzz 1 file the check refuses is the bytecode of an empty script, which ends with `nop` and no `done`: the
  old VM stopped it with "pc out of range" too. Speed is that of step 1.

### M4. Libraries and language, part 2 (about 2,500 lines)

- [ ] `for ... in`, string `+` and `format`, rest parameters, `error`/`assert`/`pcall`.
- [ ] Port `math`, `string`, `io` and `mat` to typed arguments. GSL error handler, bounds checks, `mat.solve`,
      optional build.
- [ ] Table library in C (append, remove, sort, contains). Rewrite the `.bzz` libraries without leaking globals.
- [ ] `import` (D13).

**Done when:** all library bugs are closed and the Kalman test passes with `solve` instead of `inv`.

### M5. Swarm layer (about 3,100 lines; replaces about 2,700)

- [ ] Codec and wire format (D5), stigmergy, neighbors, swarm membership, queues and scheduler, matrix messages.
- [ ] `neighbors.share()` and `known()` (D11), evaporation (D14). Both belong in the first version of the new wire format.
- [ ] Network number, and functions that arrive safely (D26). Real time in messages and `seconds()` (D22).
- [ ] The host library packs and unpacks packets (D25).
- [ ] `bzzsim` gets robots with different step lengths.
- [ ] Observing a swarm through the mesh (D20), in C, with the experiment of 12.4 as a test.
- [ ] Random seed from time, robot id and process, so real robots differ.

**Done when:** all messaging bugs are closed; robots agree on stigmergy contents under random loss, delay and
reordering; the ages of 12.4 stay right when half of the robots run at half speed; the message fuzzer finds no crash.

### M6. Language, part 3: tasks, operators, swarm libraries (about 2,500 lines)

- [ ] D8 and D9. `task`, `vec2` and reactive libraries in Buzz. Operators for matrices.
- [ ] `on_step()` and `clock()` (D12).
- [ ] The swarm libraries of section 10, with one page of documentation each.
- [ ] A swarm you can ask (D15), built on those libraries.

**Done when:** the pattern formation example is rewritten with the new features and behaves the same in ARGoS; the
scout mission in 11.1 runs in `bzzsim` with 20% loss and a dying scout, and each question costs about 15 bytes per
robot per step.

### M7. Debugger, tools and release (about 3,500 lines)

- [ ] The debugging protocol (D18) for ARGoS, `bzzsim` and recordings, with breakpoints, stepping, call stack and local
      variables (D19). It replaces the unused code in `buzzdebug.c`. Simple local REPL.
- [ ] `bzzreplay` becomes a tool for people: breakpoints, going back, several robots on one time line (D17).
- [ ] Review your `BUGS` list. `buzz_make()` in CMake accepts scripts in subfolders.
- [ ] A ROS 2 node as an example of the host library (D25).
- [ ] Migration guide, full documentation pass, final test builds of ROSBuzz, BuzzKH4 and BittyBuzz with your help.
- [ ] A website that presents Buzz 2, published with the release (13.7).

**Done when:** a script running in ARGoS can be debugged from VS Code or Emacs, and Buzz 2 can be released.

### M8. The editor (about 4,500 lines, 2,500 of them JavaScript)

- [ ] The local program and its web page (D21): writing, compiling, warnings, running on all robots, debugger.
- [ ] The swarm view (12.2) for every target, and the mesh connection to real robots (D20).
- [ ] Clicking a robot in ARGoS selects it in the editor. Then remove the Qt editor from the plugin.
- [ ] Optional: Buzz in a web page (11.4), with the same page.

**Done when:** the editor does everything the Qt editor does, and shows a swarm of 49 robots in `bzzsim` through one
robot, with 20% loss.

### Order

`M0 -> M1 -> M2 -> M3 -> M4 -> M5 -> M6 -> M7 -> M8`. M5 only needs M3, so it can run alongside M4. M6 needs M5, because
the swarm libraries use `share()`. M8 can come after the release of Buzz 2. Stopping after M2 or M5 would still leave a
coherent release.

## 7. Where each reviewed bug is closed

| Milestone | Bugs |
|---|---|
| M0 | Growing function list (fixed) |
| M1 | `return` + newline; hidden lambda parameters; stray `}`; `and`/`or`/`not`; `-x^2`; global `var` and `return`; string escapes; names starting with `include`; repeated includes; script ending in a name; empty script; error positions |
| M3 | Changing tables in `foreach`; native functions in `foreach`; `%`; division by zero; NaN; comparing functions; `t[{}]`; too few arguments; `clone`; ARGoS Reset and argument types; `buzzobj_eq()` on strings; `buzzobj_getuserdata()`; `buzzvm_tget()` error message; Qt state tree leak |
| M4 | `gaussian`; `string.sub`; `tostring`; GSL aborts; library globals |
| M5 | Delete then put; message order; endless queries; timestamps; tables over 255; conflict leak; double `onconflict`; corrupted packets; `swarm.id(n)`; `kin(n)`; `select(256)`; random seed; freeing the old `onconflict` handler |
| M7 | Debugger |

Hidden lambda parameters need M3 as well when a function is called with too few arguments.

Found while writing the API comments (2026-12-20), not in the review: `buzzobj_eq()` never finds two strings equal;
`buzzobj_getuserdata()` uses a union member that does not exist; the `buzzvm_tget()` error passes an integer to `%s`;
the Qt state tree never deletes the items it removes. `onconflict` and `onconflictlost` call `free()` on the old handler,
which is still on the heap, so the collector frees it again: this may be the double `onconflict` of the review.

## 8. Risks

| Risk | What we do about it |
|---|---|
| A C integration relies on something we did not see | C API test in M0; real test builds in M3 and M7; classic branch stays available |
| The compatibility layer for `buzzobj_t` costs more than the spike suggests | Measure in the first week of M3, before porting anything else. Fallback: keep boxed objects with pooled allocation, which needs no API change |
| Subtle changes in old scripts | Old and new compilers compared on every script; `--migrate`; `--std=1` |
| Scope growth | M6, M7 and M8 can be cut without affecting the rest. The Qt editor is removed only when the new one replaces it |
| Answers about the swarm are taken for exact (D15) | `age` and `steady` are part of every answer, and every example uses them |
| Replay drifts from the recorded run (D17) | M3 tests it on every script. The recording contains checkpoints, so a difference is found where it starts |
| Watching a swarm changes it (D19, D20) | Nothing is sent without an editor; its share of each packet is limited; real robots are not stopped by default |
| The editor opens a door to the robots (D20, D21) | Off until the host program allows it; read-only over the mesh; the local program accepts only this computer unless told otherwise |
| A robot description is missing or out of date (D24) | Without one, a single note replaces the warnings. The host library can list the names a robot really has |

## 9. Not in this plan

Static types, bit fields, the `%(...)` syntax, true multiple returns, a JIT. None of them is blocked by the design.
The ideas behind `%(...)` are in D15, with today's syntax.

Also left for later: changing variables or loading scripts on real robots through the mesh, and questions typed in the
editor that the script does not declare (12.4).

When two behaviors move the same robot, the last command wins, as today. Combining them can be a library.

## 10. Swarm libraries written in Buzz

The goal is a small set of libraries that show what Buzz is for: each one is short enough to fit on a slide, solves a
real swarm problem, and survives lost packets and dead robots.

![Robots spelling BUZZ](rewrite-shape.png)

*42 robots that know only the distance and direction of their neighbors. They elect a leader, build a shared coordinate
frame, share out the places and move. 20% of the packets are lost. Three robots die at step 250 and the spares replace
them. This ran in today's Buzz, on the new simulator.*

### 10.1 What I tried

I wrote these in today's Buzz and ran them on simulated robots, with perfect sensors. They are now tests, in
`src/testing/swarm/`. "Lines" excludes comments and blank lines.

| Library | What you get | Lines | Tested with |
|---|---|---|---|
| `leader` | One robot everybody agrees on; another one if it dies | 17 | 49 robots, 30% loss, leader dies |
| `crowd` | Totals known by every robot: how many we are, how many are ready | 17 | 49 robots, 30% loss, two die |
| `gradient` | Distance from the nearest source | 13 | 49 robots, 30% loss, source moves |
| `average` | Agreement on an average, without a leader | 8 | 49 robots, 30% loss |
| `frame` | A shared coordinate frame from distances and directions | 33 | 49 robots, 30% loss |
| `claims` | Who does what: the cheapest robot for each job | 36 | through `shape` |
| `shape` | The swarm draws a picture | 35 | 42 robots, 20% loss, three die |
| firefly sync | Everybody acts at the same moment | 16 | 49 robots, 20% loss |
| vote | The swarm picks the best of several options | 18 | 49 robots, 20% loss |

For comparison, `barrier.bzz` in ROSBuzz takes 90 lines (with a timeout, and a second copy for another state machine)
and must be told how many robots to wait for. With `crowd`, a barrier is one line, and it adapts when robots die:
`if(ready.total == robots.total) ...`

### 10.2 What was awkward, and what I would change in Buzz

**D11. Neighbors remember what they share.** Seven of the nine needed the same 19-line helper: keep the last value
heard from each neighbor, drop it when the neighbor goes silent.

```ruby
neighbors.share("hops", 3)                 # my neighbors see this
for(rid, n in neighbors.known()) {         # robots heard in the last 10 steps
  log(rid, " is ", n.distance, " cm away and has hops = ", n.hops)
}
```

- *Why in the VM and not in a library:* the details are easy to get wrong. At 30% loss, counting robots was right in
  37% of the steps when neighbors were kept for 5 steps, and in 100% when kept for 10.
- *Cheaper too:* only the latest value is sent, once per step, with all keys in one message. With `broadcast`, a script
  that sends more than fits builds an endless queue: 2,408 messages after 200 steps in my test.
- `neighbors` and its methods keep their meaning: robots heard in this step. `n.age` says how old the data is, so motion
  code can ignore stale positions. `neighbors.memory(steps)` changes the 10.
- *Cost:* a new message type in the wire format (D5). Breaks nothing.

**D12. Libraries can run by themselves.** Today the script must call `leader_step()`, then `crowd_step()`, in the right
order, exactly once. If two libraries both need a leader, neither can safely call `leader_step()`.

```ruby
on_step(function() { ... })                # runs before step(), in order of registration
clock()                                    # control steps since the start
```

Tasks (D8) use the same mechanism, so `task.run()` disappears. ARGoS, ROSBuzz and BuzzKH4 all start a step with
`buzzvm_function_call(vm, "step", 0)`, so they need no change.

**D13. Modules.** With `include` every helper and variable is global, so my libraries had to write
`leader_step`, `crowd_new`, `LEADER_MAX_HOPS`.

```ruby
var leader = import "leader.bzz"           # runs once; its top-level names are private
log(leader.id)
```

The file returns what it wants to expose. `import` becomes a reserved word; `include` stays as it is. This was in
section 9 ("not in this plan").

**D14. Stigmergy that evaporates.** In the figure, the dead robots' places were never freed with today's stigmergy: 36
of 39 ended up filled. With claims that expire, 39 of 39 (both on two random seeds).

```ruby
claims = stigmergy.create(1)
claims.evaporate(120)                      # entries nobody renews for 120 steps disappear
```

The age travels with the value, so a robot that missed the news cannot bring an old entry back. Off by default.

### 10.3 How it would look

Sketches: this syntax does not exist yet. The whole `leader` library, from 17 + 19 lines to 12:

```ruby
var leader = { .id = id, .hops = 0, .up = id }

on_step(function() {
  var best = { .id = id, .hops = 0, .up = id }
  for(rid, n in neighbors.known()) {
    if(n.leader == nil or n.leader.hops > 30) continue
    if(n.leader.id < best.id or (n.leader.id == best.id and n.leader.hops + 1 < best.hops))
      best = { .id = n.leader.id, .hops = n.leader.hops + 1, .up = rid }
  }
  leader.id = best.id  leader.hops = best.hops  leader.up = best.up
  neighbors.share("leader", leader)
})

return leader
```

Counting the swarm, the whole script:

```ruby
var crowd = import "crowd.bzz"
var robots = crowd.new("robots", 1)
function step() { log("we are ", robots.total) }
```

Finding the way home:

```ruby
var gradient = import "gradient.bzz"
var home = gradient.new("home")
function step() {
  home.source = (id == 0)
  var next = home.downhill()               # the neighbor closest to home
  if(next != nil) goto(10.0 * math.cos(next.azimuth), 10.0 * math.sin(next.azimuth))
}
```

A mission, with tasks: gather, wait for everyone, spell a word, and start over with whoever is left.

```ruby
var crowd = import "crowd.bzz"
var shape = import "shape.bzz"
var robots = crowd.new("robots", 1)
var ready = crowd.new("ready", 0)

task.start(function() {
  while(true) {
    shape.gather()
    ready.mine = 1
    wait_until(function() { return ready.total == robots.total })
    shape.draw(["#..#.#", "####.#", "#..#.#"], 60.0)
    wait(500)
    ready.mine = 0
    wait_until(function() { return ready.total == 0 })
  }
})
```

### 10.4 Effect on the plan

D11-D14 are part of the milestones in section 6. The main effect is on the order: M5 comes before M6.

### 10.5 Questions

1. **Which ones to highlight?** I suggest `leader`, `crowd`, `gradient`, `claims`, `shape` and `vote`, and `frame`
   under the hood. `shape` is the one for the front page.
2. **What is missing?** Candidates I did not try: flocking and pattern formation with `neighbors` (the documented
   examples already cover the idea), area coverage, chains and paths, pheromone maps, collective transport.
3. **Should swarms scope messages?** Today `neighbors.listen` hears every robot, whatever its swarm. A `share` limited to
   one swarm would let the same library run separately in each. I left it out, because `neighbors.kin()` may be enough.

## 11. Programming the swarm, not only the robot

Buzz made the swarm a type of the language, but you cannot ask it anything. A swarm object can `join`, `leave`, `select`,
`others`, `in` and `exec`. It cannot say how many robots it has, whether they are all ready, or which three are closest to
a target. The bottom-up half of Buzz (neighbors, stigmergy) is rich, and the top-down half stops at membership.

### 11.1 D15. A swarm you can ask

```ruby
var everyone = swarm.everyone()
var scouts   = everyone.pick("scouts", 3, function() { return distance_to(site) })
var arrived  = scouts.all("arrived", function() { return distance_to(site) < 20 })
var reading  = scouts.mean("reading", function() { return temperature })

function step() {
  scouts.exec(function() { go_to(site) })
  if(arrived.value and arrived.steady > 10) log("mean reading: ", reading.value)
}
```

**Choosing robots.** The result is a swarm, so `exec`, `intersection` and the rest work on it. Membership stays up to
date: if a scout dies, the next closest robot takes over.

| Call | Members |
|---|---|
| `s.where(name, f)` | Those for which `f()` is true now. (`select` decides once) |
| `s.pick(name, k, cost)` | The `k` robots with the lowest `cost()` |

**Asking.** `count(name)`, `sum`, `mean`, `min`, `max`, `all`, `any` (name, function), and the general form
`reduce(name, f, combine, start)`. Each robot runs the function for itself, and every robot learns the answer.

**Questions are declared, not called.** The obvious form, `if(scouts.all(arrived)) ...`, does not work: if only one robot
reaches that line, the others do not know that they should answer. So a question is created by every robot at the
beginning, with a name, like a stigmergy, and read when needed.

**Answers are estimates**, and the language says so:

| Field | Meaning |
|---|---|
| `q.value` | The answer; `nil` until there is one |
| `q.age` | Steps since the answer was computed |
| `q.steady` | Steps since it last changed |

While robots move or die, part of the swarm can be missed or counted twice for a few steps. `steady` is the simple
defense: act on an answer that has stopped changing. If the network splits, each part answers for itself.

**Relation to `repl.org`.** Your `%(expression) { ... }` is `where` plus `exec`, and your map/reduce is `reduce`. Your
notes ask whether that can always run without a center. My answer: yes, when `combine` gives the same result in any
order and grouping (sum, minimum, set union), because partial results can then be merged along the leader tree. Other
functions need all the data in one place, and stay out.

**What I tried.** `pick`, count and mean take 21 lines of today's Buzz on top of the libraries of section 10 (listing in
11.6). 49 robots, 20% loss, three scouts, one dies at step 150: at the end every robot has the exact count and mean of the
swarm and of the scouts, with three random seeds. `all` is the barrier in `src/testing/swarm/crowd_barrier.bzz`.

**Cost.** The prototype sends about 260 bytes per robot per step, for four totals, the leader and the claims. The new wire
format (M5) has to bring a question down to about 15 bytes. Breaks nothing.

### 11.2 D16. Robots that fail safely

When a script fails today, the ARGoS controller returns without touching the wheels, so the last speed stays in force (I
read this in the code, I did not run it). Silence has the same effect: in my first shape prototype, two robots that lost
contact kept their last command and drifted more than 11 m away, in simulation.

```ruby
function failsafe(error) {                 # runs once, when the script fails
  set_wheels(0.0, 0.0)
}
```

- `failsafe()` runs on an empty stack after any error that reaches the host code, in `init()`, `step()` or a message
  listener. If it fails too, nothing else runs.
- Host code sees the same error state as today, so ROSBuzz and BuzzKH4 need no change.
- The ARGoS controllers stop the robot when a script fails, also without a `failsafe()`.
- Motion commands can expire: after `motion_timeout(10)`, a robot that gets no motion command for 10 steps stops. Off by
  default. This lives in the ARGoS controllers, because `goto()` and `set_wheels()` do.

Breaks nothing, except scripts that count on the robot moving on after an error.

### 11.3 D17. Record and replay

Everything a script sees goes through the VM: messages, neighbors, sensors, files, results of C functions, random
numbers. If the VM writes these down, the same run can be repeated on a laptop, stopped anywhere and inspected. After a
failed field test, that answers "what was robot 12 thinking?".

```bash
bzzsim --record run/ -n 20 -s 1000 script.bo script.bdb
bzzreplay run/robot12.brec script.bo script.bdb
```

- **Recorded:** what host code gives to the VM through the C API, and what `io` reads from files. The other built-in
  functions run again during the replay, except those whose last digit depends on the machine, such as `math.sin`: their
  results are recorded too.
- **On a robot:** `buzzvm_record(vm, file)` and nothing else. My estimate is 18 MB per hour, at 10 steps per second and
  500 bytes per step.
- **Why now:** it only works if nothing a script can see depends on addresses, garbage collection or hash order (5.2).
  That is easy to build into a new VM and hard to add later.
- **Order:** M3 has the recording and a replay that checks itself, which is also a strong test of the new VM. The
  comfortable tool comes in M7.

Breaks nothing.

### 11.4 Optional: Buzz in a web page

Trying Buzz today means installing ARGoS. `bzzsim` is a small C program that only needs the VM, so it should compile to
WebAssembly once GSL is optional (M4). A page with an editor and 50 moving robots would let students and newcomers start
in a minute, and would run the examples of section 10 live. The page is the one of the editor (D21), so this belongs to
M8. I have not tried it. It is the first thing to cut if time is short.

### 11.5 Open points

To be settled before their milestone; none of them holds back M1 or M2.

1. **Names (M6).** I propose explicit names for questions and chosen swarms, because robots must agree on what is what.
   The alternative is numbering them in order of creation: shorter, but a robot that skips one gets all the others wrong.
2. **`steady` (M6).** Should `value` stay `nil` until the answer has been steady for some steps? Safer, but slower, and
   counts in a moving swarm may never settle. I propose to leave the choice to the script.
3. **Stopping by default (M3).** Should the ARGoS controllers stop a robot whose script failed, as proposed, or only when
   asked?

### 11.6 Listing: the prototype of 11.1

Today's Buzz, with the libraries in `src/testing/swarm/lib`. It becomes a test when M6 starts.

```ruby
include "crowd.bzz"
include "claims.bzz"

# How many are in, and what is the mean of a value over them
function ask_new(topic) {
  return { .n = crowd_new(string.concat(topic, "/n")), .sum = crowd_new(string.concat(topic, "/sum")),
           .count = 0, .mean = nil }
}
function ask_step(a, in, value) {
  a.n.mine = in
  a.sum.mine = in * value
  crowd_step(a.n)
  crowd_step(a.sum)
  a.count = a.n.total
  if(a.count > 0) a.mean = a.sum.total / (1.0 * a.count)
}

# The k robots with the lowest cost
function pick_new(vsid, k) { return { .k = k, .claims = claims_new(vsid), .in = 0 } }
function pick_step(p, cost) {
  var costs = {}
  var i = 0
  while(i < p.k) { costs[i] = cost i = i + 1 }
  p.in = (claims_step(p.claims, costs) != nil)
}
```

## 12. The editor

Today the editor is part of the ARGoS plugin: 3,300 lines of Qt that read the VM's tables directly. D6 hides those, so it
needs work in any case. The new one works with and without ARGoS, has a full debugger, and can look at a real swarm
through the mesh network of the robots.

### 12.1 D18. The editor talks to targets

The editor never links to ARGoS. It connects to a *target*, and every target answers the same questions.

```
 web page ----+                              +-- ARGoS plugin (small server)
 VS Code  ----+-- protocol over a socket ----+-- bzzsim, or a recorded run
 Emacs    ----+                              +-- one robot or radio ~~~ mesh ~~~ the other robots
```

| Target | Time can stop | Data |
|---|---|---|
| ARGoS, `bzzsim` | Yes | Complete and exact |
| Recorded run (D17) | Yes, and go back | Complete and exact, for the recorded robots |
| Real swarm | No | Partial, with its age |

- **Debugging** uses the Debug Adapter Protocol: each robot appears as a thread, and variables are loaded only when
  opened. The swarm view needs a few requests of our own, which the protocol allows.
- **Editing** uses the Language Server Protocol: errors, warnings, completion and "go to definition" come from `libbuzzc`.
- VS Code and Emacs speak both, so people can keep the editor they know.
- Clicking a robot in ARGoS sends "show robot 12" to the editor.

### 12.2 The swarm at a glance

A tree that opens on demand:

```
swarm: 49 robots, 2 silent for over 30 s
+- robot 12   0.2 s old   running   explore.bzz
|   +- battery  71
|   +- leader   { id: 0, hops: 3 }
|   +- map      (not loaded, click to ask)
+- robot 31   1.4 s old   ERROR explore.bzz:42
+- robot 40   2.0 s old   running   OLD SCRIPT
+- robot 7    48 s old    last heard through robot 12
```

- **Ages instead of timestamps.** Robots share no clock, and the time of arrival misleads when the data was relayed. Each
  robot that relays a report adds the time it kept it.
- **Three states for a value:** known, does not exist, not heard yet. The tree never shows the last two as `nil`.
- **Grouping** by swarm, by script version or by state. Filters such as `battery < 20` work on what the editor already
  knows.
- **Old scripts** are found with the fingerprint (5.1). The names of variables and functions come from the `.bdb` file on
  the laptop, so robots send only numbers for them.

### 12.3 D19. The debugger

**In ARGoS, `bzzsim` and recordings:** breakpoints (also with a condition, such as `id == 12`), stepping, call stack,
local and global variables. When one robot stops, the whole simulation waits, and the ARGoS window keeps working.

- A paused VM returns to the host with the existing state `BUZZVM_STATE_STOPPED`. Only a host that allows debugging ever
  sees it, so ROSBuzz and BuzzKH4 need no change.
- C functions in host programs can still use `buzzvm_closure_call()`. The VM cannot pause inside those: a breakpoint there
  records the variables and goes on.

**On real robots,** stopping one robot changes the experiment: it goes silent, its neighbors believe it died, and it may
keep its last speed. So the default is different:

- A breakpoint records the variables at that line and goes on. The editor receives the record.
- For step-by-step work, record the run and replay it on the laptop (D17).
- A real stop must be asked for, and calls a safety function first, as in D16.

### 12.4 D20. Watching a swarm through the mesh

The `swarm` table is not enough for this: it only knows direct neighbors, because membership messages are not forwarded.

- The editor connects through one robot, or a radio on the laptop. It is an observer: it does not appear in `neighbors`,
  and the swarm libraries do not count it.
- Each robot learns its distance in hops from the editor. Without an editor, robots send nothing.
- At every step a robot sends a few reports: those it has not sent for the longest time, its own included. Only robots
  closer to the editor take them, and they keep the youngest report of each robot.
- A report is a summary: state, script fingerprint and the variables on a watch list. Details of a robot are sent only
  while it is open in the editor, and go before everything else.
- The messages travel in the packets that host programs already send, so the radio code of ROSBuzz and BuzzKH4 stays as it
  is.

**What I tried,** in today's Buzz on `bzzsim`: 20% loss, robots in a square grid that do not move, the editor attached
to a corner, reports with one number.

| | 49 robots | 100 robots | 100 robots |
|---|---|---|---|
| Reports per robot per step | 4 | 4 | 8 |
| Average age of a summary | 12 steps | 28 steps | 15 steps |
| Oldest summary | 49 steps | 143 steps | 76 steps |
| Age of the farthest robot, when selected | 7 steps | 11 steps | 11 steps |
| Bytes per robot per step | 142 | 152 | 214 |

The ages matched the real ones exactly. With half of the robots at half speed, they were wrong by up to 23 steps, which is
why D22 exists. Spreading the reports everywhere, instead of towards the editor, gave an average
age of 25 steps for 49 robots. I have not tried moving robots, late packets, or several editors.

**Read-only.** The host program must allow observation. Changing variables or sending scripts through the mesh would let
anyone in radio range control the swarm, so it needs signed messages and is left for later. In ARGoS and `bzzsim` the
debugger can change variables.

**Questions.** The watch list takes names such as `battery` or `leader.hops`. Swarm questions (D15) that the script
declares are shown too. Typing a new question in the editor means sending code to the robots, so it is left for later as
well.

### 12.5 D21. A web page served by a local program

One program in C, with `libbuzzc` and the protocols in it, opens the editor in the browser. Everything is inside the
program, so it works in the field without internet.

- *Why not Qt:* the same page serves the editor, the playground (11.4) and a tablet in the field, and nothing links to
  ARGoS's version of Qt.
- *Cost:* JavaScript in the project, and the Qt editor goes away. To keep it small: an existing component for the text
  area, no framework and no build step.
- *Safety:* it accepts connections only from the same computer, and checks that they come from its own page. Opening it to
  a tablet is an explicit option with a password.

### 12.6 Open points

None of them holds back M1.

1. **Name (M8).** `bzzedit`?
2. **Connection to real robots (M5).** Which way comes first: a program on one robot that the laptop reaches over Wi-Fi,
   or a radio on the laptop? It depends on your robots.
3. **Share of each packet (M5).** How much may the editor use? More means fresher data and less room for the script.
   With one report per step, which took about 60 bytes per robot, the average age for 49 robots was 42 steps instead of
   12. I propose to choose the default when the new wire format can be measured, and to let the host program change it.

## 13. What was still missing

These came from a last check of the plan for structural gaps. D22, D25 and D26 touch the C API or the message format, so
they have to be in their first version.

### 13.1 D22. Buzz learns how long a step is

Buzz counts steps, and nobody tells it how long one is. "120 steps" is 12 seconds on a robot with 10 steps per second, and
24 on one with 5. That breaks everything that passes ages between robots: expiring stigmergy (D14), the age of an answer
(D15) and the editor (D20). In the experiment of 12.4, with half of the robots at half speed, ages were wrong by up to 23
steps.

```c
buzzvm_set_step_time(vm, 0.1);             /* seconds; may change at every step */
```

```ruby
wait(50)                                   # 50 steps, as in D8
wait(seconds(5))                           # the number of steps that take 5 seconds on this robot
claims.evaporate(seconds(12))              # 12 seconds on every robot
```

- Scripts still count in steps. `seconds()` converts, and everything shared between robots should use it.
- Messages carry ages in real time, and each robot converts them to its own steps. No clocks are compared.
- If the host program does not give the length, messages assume 0.1 s and `seconds()` is an error. With equal robots,
  everything then works as if only steps existed. ARGoS and `bzzsim` always give it.

Breaks nothing.

### 13.2 D23. A step always ends

`while(1) { }` in `step()` blocks the whole robot program: I tried it, and the program had to be killed. `failsafe()` does
not help, because no error ever happens.

```c
buzzvm_set_limits(vm, 100000000, 64 << 20);     /* instructions per call from the host, bytes */
```

- Passing a limit is an error like any other: file, line and call trace, and then `failsafe()` runs, with a small
  allowance of its own.
- `pcall` cannot catch it. Otherwise a loop around `pcall` would go on forever.
- Instructions are counted, not milliseconds, so a recorded run stops at the same place in the replay (D17).
- The counter is checked only when the script jumps back or calls a function, so it costs little.
- Off unless the host program sets it. ARGoS and `bzzsim` set it.

Breaks nothing.

### 13.3 D24. The compiler knows the robot

`set_wheels` and `goto` come from the host program. The compiler cannot tell them from a typo such as `set_wheel`, so it
either warns about every robot function or misses the typo. A small file describes the robot:

```ruby
# footbot.bzi
function set_wheels(left, right)           # speed of the wheels, in cm/s
function goto(x, y)                        # moves along a vector; its length is the speed, in cm/s
var proximity                              # 24 readings: { .value, .angle }
```

```bash
bzzc --robot footbot.bzi script.bzz
```

- It gives the warnings for unknown names and wrong numbers of arguments. The editor takes completion and help from it
  (D18).
- With several `--robot` options, the script must work on all of them. A name that only some robots have needs a test
  first, such as `if(goto != nil)`.
- It is optional, and it never changes the bytecode.
- The host library can print the names a robot has registered, as a starting point for the file.

Breaks nothing.

### 13.4 D25. One library for the robot's side

Every project writes the same code around the VM: read the packet, fill the queues, run a step, pack the answer, report
errors. In ROSBuzz this file has 631 lines, in BuzzKH4 560. Each of them would also have to add `failsafe()`, recording,
the editor, the step length and the limits.

```c
buzzhost_t h = buzzhost_new(&(struct buzzhost_config_s){
   .robot       = 12,
   .step_time   = 0.1,
   .packet_size = 190,
   .send        = my_send,                 /* give a packet to the radio */
   .sensors     = my_sensors,              /* update the variables of the robot */
   .stop        = my_stop                  /* stop the motors */
});
buzzhost_load(h, "script.bo", "script.bdb");
/* when a packet arrives */
buzzhost_receive(h, from, distance, azimuth, elevation, data, size);
/* at every control step */
buzzhost_step(h);
```

- It only uses the public C API. Existing projects can stay as they are, and move when they want the new features.
- `bzzsim` and ARGoS use it first, so it is tested from the start.
- **ROS 2:** ROSBuzz is a ROS 1 package, and ROS 1 is no longer supported. A ROS 2 node written with this library is the
  example for everybody else. It shows how to connect a robot; it does not replace ROSBuzz.

Breaks nothing.

### 13.5 D26. Messages that say where they belong

Today two swarms in the same room hear each other, and a function inside a message is only a number:

- A Buzz function is sent as its position in the bytecode. A robot with another script runs whatever is there.
- A C function is sent as its position in the list of registered functions. In ARGoS, `set_wheels` on a foot-bot has the
  same position as `takeoff` on an eye-bot, even with the same script. (I read this in the code, I did not run it.)

The new format (D5) changes this:

- **Network number:** one byte after the version, set by the host program, 0 by default. Messages from another network are
  dropped and counted. It is not called a swarm, because `swarm.create(1)` means something else.
- **Buzz functions** carry the fingerprint of the script (5.1). With another script, the message is dropped and counted.
- **C functions** are sent by name. If the robot does not have it, the message is dropped and counted.
- **A flag for signed messages** is reserved and not used yet. It is needed before the editor may change real robots
  (D20).

Robots with different scripts can still talk to each other, as long as they do not send functions. The cost is one byte
per message. Breaks nothing beyond D5.

### 13.6 Open points

None of them holds back M1.

1. **Limit by default (M3).** 100 million instructions per step in ARGoS and `bzzsim`? A loop with a million iterations
   takes about 15 million.
2. **ROS 2 (M7).** Which robot or simulator for the example, and in this repository or in one of its own?

### 13.7 The website

It is published with the release, because earlier it would show features that do not exist yet. Most of the material comes
from this plan: the robots spelling BUZZ, the libraries of section 10 with their full code, the scout mission of 11.1, and
the swarm view. When M8 is done, the playground (11.4) becomes the front page.

To decide before M7: where it lives, and whether it is for researchers, students or both.
