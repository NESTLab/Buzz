# Buzz rewrite plan

Status: accepted on 2026-12-12: decisions D1-D14 as written, D15-D17 in principle (their open points are in 11.5).
M0 is done. M1 has not started: it waits for your go.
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
| `ideas.org` | Compact data in messages | M5 (wire format), later (bit fields) |
| `TypedBuzz` sketch | Static types | Not planned; the AST makes it possible later |

## 3. Decisions for you

D1-D10 are here, D11-D14 in section 10, D15-D17 in section 11. D1-D14 were accepted as recommended, D15-D17 in principle.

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
  exactly, so `bzzc --migrate` will list them. `bzzc --std=1` keeps the old copying.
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

- New `.bo` layout: magic number, version, function table (parameters, locals, stack size), checked at load time.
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

- **Limit:** a task cannot `yield` from inside a C function's callback, such as `neighbors.foreach`. It gets a clear
  error. The new `for ... in` loop has no such limit.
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

### 4.2 Additions (all are syntax or type errors today, except where D1-D3 apply)

| Feature | Syntax | Milestone |
|---|---|---|
| Loop control | `break`, `continue` | M2 |
| Local loop variable | `for(var i = 0, i < n, i += 1) { }` | M2 |
| Compound assignment | `+= -= *= /= %=` | M2 |
| Comparison as a value | `x = a == b` | M2 |
| Choose a value | `c ? a : b` | M2 |
| Default for `nil` | `x = v ?? 5` (0 is kept, unlike with `or`) | M2 |
| Array literal | `[10, 20, 30]`, keys 0, 1, 2 | M2 |
| Table literal | trailing comma; computed keys `{ [k] = v }` | M2 |
| Numbers | `1e-3`, `0xFF`; overflow is an error | M2 |
| Strings | working `\n \t \\ \" \xNN`; multi-line | M2 |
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
reading a name that is never assigned in a known file, unused locals, hiding a parent variable, unreachable code.
`strict` at the top of a file turns the first one into an error.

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
- **Use as a library:** `bzzc`, the REPL and the ARGoS editor call it directly. `bzzparse`, `bzzasm` and `bzzdeasm`
  remain as thin tools with the same options.

### 5.2 VM core

- **Values:** 16-byte tagged values stored directly in the stack and in tables. Numbers and `nil` never allocate.
  Strings, tables, closures and user data live on the heap.
- **`buzzobj_t` stays a pointer** to a union with today's member names. For heap types it points to the object itself.
  For numbers, `buzzvm_stack_at()` returns a temporary copy that is valid until the calling C function returns or,
  for host code, until the VM runs again. One difference from today: host code can no longer keep a pointer to a
  number in a global variable across steps. None of the projects in section 2 appears to do that.
- **Calls:** one contiguous stack of values and one array of frames. No allocation per call. Depth limit with a Buzz
  error.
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
- **User data:** a C type can supply encode and decode functions, so matrices can be sent.
- **Stigmergy:** deletions are kept as markers with a timestamp and expire later. Timestamps are 32-bit.
  A query for an unknown key is forwarded once per robot, not forever.
- **Outgoing queue:** one queue per message type with a size limit, and a replaceable scheduler. The default mixes
  types fairly. Your size/urgency/age scheme can be plugged in.

### 5.4 C API additions

`buzzvm_register(vm, "name", f)`, typed argument readers (`buzzvm_arg_int`, `_float`, `_string`, with good error
messages), typed user data, `buzzvm_clear_error()`, message statistics, recording a run (D17), and compiling from a
string (in `libbuzzc`).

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

### M1. Compiler front end (about 3,500 lines; replaces 2,560)

- [ ] Lexer, AST, Pratt parser, resolver, code generator for today's instructions. Same syntax as now.
- [ ] `bzzparse`, `bzzasm`, `bzzdeasm`, `bzzc` on top of `libbuzzc`; correct string quoting in `.basm`.
- [ ] Compare with the old compiler: run every script through both, on the old VM, and compare the output. Each
      difference must match an entry in 4.1.

**Done when:** all compiler bugs are closed, the fuzzer finds no crash, and error positions are right.

### M2. Language, part 1: compile-time features (about 1,000 lines)

- [ ] The M2 rows of 4.2, D3, the warnings in 4.3, `--migrate` and `--std=1`. Reserve `import` (D13).
- [ ] Update `syntax.md`, `api.md` and `buzz-mode.el`.

None of these needs a new VM, so you can use them early.
**Done when:** every feature has tests and documentation, and the shipped libraries compile without warnings.

### M3. VM core (about 5,500 lines; replaces about 3,700)

- [ ] Values, heap, strings, tables, frames, errors, bytecode format and loader (D4, D6, D7).
- [ ] Captures by reference (D1), `0.0` (D2).
- [ ] The existing libraries and swarm code run on top through the public C API.
- [ ] `failsafe()` (D16). Recording a run, and a minimal `bzzreplay` that repeats it and compares (D17).
- [ ] ARGoS plugin: use accessors, and fix Reset after an error, integer arguments and the eye-bot `rotate()`. Robots
      stop when their script fails; motion commands that expire (D16).

**Done when:** the C API test passes, today's `.bo` files run, all VM bugs are closed, the sanitizers are clean,
loop and `fib` are at least 10 times faster with linear table growth, and every script in the test suite can be
recorded and replayed with the same result.

### M4. Libraries and language, part 2 (about 2,500 lines)

- [ ] `for ... in`, string `+` and `format`, rest parameters, `error`/`assert`/`pcall`.
- [ ] Port `math`, `string`, `io` and `mat` to typed arguments. GSL error handler, bounds checks, `mat.solve`,
      optional build.
- [ ] Table library in C (append, remove, sort, contains). Rewrite the `.bzz` libraries without leaking globals.
- [ ] `import` (D13).

**Done when:** all library bugs are closed and the Kalman test passes with `solve` instead of `inv`.

### M5. Swarm layer (about 2,500 lines; replaces about 2,700)

- [ ] Codec and wire format (D5), stigmergy, neighbors, swarm membership, queues and scheduler, matrix messages.
- [ ] `neighbors.share()` and `known()` (D11), evaporation (D14). Both belong in the first version of the new wire format.
- [ ] Random seed from time, robot id and process, so real robots differ.

**Done when:** all messaging bugs are closed; robots agree on stigmergy contents under random loss, delay and
reordering; the message fuzzer finds no crash.

### M6. Language, part 3: tasks, operators, swarm libraries (about 2,500 lines)

- [ ] D8 and D9. `task`, `vec2` and reactive libraries in Buzz. Operators for matrices.
- [ ] `on_step()` and `clock()` (D12).
- [ ] The swarm libraries of section 10, with one page of documentation each.
- [ ] A swarm you can ask (D15), built on those libraries.

**Done when:** the pattern formation example is rewritten with the new features and behaves the same in ARGoS; the
scout mission in 11.1 runs in `bzzsim` with 20% loss and a dying scout, and each question costs about 15 bytes per
robot per step.

### M7. Tools and release (about 2,000 lines)

- [ ] Debugger: breakpoints, stepping, call trace, replacing the unused code in `buzzdebug.c`. Simple local REPL.
- [ ] `bzzreplay` becomes a tool for people: breakpoints, going back, several robots on one time line (D17).
- [ ] ARGoS editor compiles in-process and shows warnings. Review your `BUGS` list. `buzz_make()` in CMake accepts
      scripts in subfolders.
- [ ] Optional: Buzz in a web page (11.4).
- [ ] Migration guide, full documentation pass, test builds of ROSBuzz, BuzzKH4 and BittyBuzz with your help.

### Order

`M0 -> M1 -> M2 -> M3 -> M4 -> M5 -> M6 -> M7`. M5 only needs M3, so it can run alongside M4. M6 needs M5, because the
swarm libraries use `share()`. Stopping after M2 or M5 would still leave a coherent release.

## 7. Where each reviewed bug is closed

| Milestone | Bugs |
|---|---|
| M0 | Growing function list (fixed) |
| M1 | `return` + newline; hidden lambda parameters; stray `}`; `and`/`or`/`not`; `-x^2`; global `var` and `return`; string escapes; names starting with `include`; repeated includes; script ending in a name; empty script; error positions |
| M3 | Changing tables in `foreach`; native functions in `foreach`; `%`; division by zero; NaN; comparing functions; `t[{}]`; too few arguments; `clone`; ARGoS Reset and argument types |
| M4 | `gaussian`; `string.sub`; `tostring`; GSL aborts; library globals |
| M5 | Delete then put; message order; endless queries; timestamps; tables over 255; conflict leak; double `onconflict`; corrupted packets; `swarm.id(n)`; `kin(n)`; `select(256)`; random seed |
| M7 | Debugger |

Hidden lambda parameters need M3 as well when a function is called with too few arguments.

## 8. Risks

| Risk | What we do about it |
|---|---|
| A C integration relies on something we did not see | C API test in M0; real test builds in M7; classic branch stays available |
| The compatibility layer for `buzzobj_t` costs more than the spike suggests | Measure in the first week of M3, before porting anything else. Fallback: keep boxed objects with pooled allocation, which needs no API change |
| Subtle changes in old scripts | Old and new compilers compared on every script; `--migrate`; `--std=1` |
| Scope growth | M6 and M7 can be cut without affecting the rest |
| Answers about the swarm are taken for exact (D15) | `age` and `steady` are part of every answer, and every example uses them |
| Replay drifts from the recorded run (D17) | M3 tests it on every script. The recording contains checkpoints, so a difference is found where it starts |

## 9. Not in this plan

Static types, bit fields, the `%(...)` syntax, true multiple returns, a JIT. None of them is blocked by the design.
The ideas behind `%(...)` are in D15, with today's syntax.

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

**Relation to `repl.org`.** Your `%(expression) { ... }` is `where` plus `exec`, and your map/reduce is `reduce`. Your notes
ask whether that can always run without a center. My answer: yes, when `combine` gives the same result in any order and
grouping (sum, minimum, set union), because partial results can then be merged along the leader tree. Other functions
need all the data in one place, and stay out.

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
numbers. If
the VM writes these down, the same run can be repeated on a laptop, stopped anywhere and inspected. After a failed field
test, that answers "what was robot 12 thinking?".

```bash
bzzsim --record run/ -n 20 -s 1000 script.bo script.bdb
bzzreplay run/robot12.brec script.bo script.bdb
```

- **Recorded:** what host code gives to the VM through the C API, and what `io` reads from files. The other built-in
  functions run again during the replay, except those whose last digit depends on the machine, such as `math.sin`: their
  results are recorded too.
- **On a robot:** `buzzvm_record(vm, file)` and nothing else. My estimate is 18 MB per hour, at 10 steps per second and 500
  bytes per step.
- **Why now:** it only works if nothing a script can see depends on addresses, garbage collection or hash order (5.2).
  That is easy to build into a new VM and hard to add later.
- **Order:** M3 has the recording and a replay that checks itself, which is also a strong test of the new VM. The
  comfortable tool comes in M7.

Breaks nothing.

### 11.4 Optional: Buzz in a web page

Trying Buzz today means installing ARGoS. `bzzsim` is a small C program that only needs the VM, so it should compile to
WebAssembly once GSL is optional (M4). A page with an editor and 50 moving robots would let students and newcomers start
in a minute, and would run the examples of section 10 live. I have not tried it. It is the first thing to cut if time is
short.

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
