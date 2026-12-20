# Tests

Build Buzz, then, in the build directory:

```bash
ctest -j8 --output-on-failure
```

Configure with `-DBUZZ_SANITIZE=ON` to look for memory errors at the same time. That build is slow and does not
include ARGoS.

| Folder | What it tests |
|---|---|
| `lang/` | The language and its libraries, one robot |
| `swarm/` | Neighbors, messages, stigmergy, swarms: many robots, with lost and late messages |
| `swarm/lib/` | Swarm libraries, used by the tests |
| `test_capi.c` | The C API, used in the way ROSBuzz, BuzzKH4 and ARGoS use it |
| `test_buzzc.c` | The compiler library and the debug information |
| `compare/` | The compiler against the one of Buzz 1 (see below) |
| `fuzz/` | Damaged scripts, bytecode and messages |
| `bench/` | Speed: `bench.py --build DIR [--than OTHER_DIR]` |
| `sim/` | `bzzsim`, the simulator that runs the scripts. `bzzsim -h` lists its options |

## Adding a test

Add a `.bzz` file to `lang/` or `swarm/` and run `cmake` again. The file says what to expect:

```ruby
# Two robots hear each other
#@ sim -n 2 -s 3
#@ count
function check() { log("I hear ", neighbors.count(), " robot") }
#> 2x I hear 1 robot
```

`runtest.py --help` describes the format. Each script is compiled with `bzzc`, and also with `bzzparse` and `bzzasm`,
which must give the same files.

## Comparing with the Buzz 1 compiler

```bash
python3 compare/compare_compilers.py --build BUILD_DIR
```

This builds the compiler of Buzz 1 from its sources in git (commit `6f2f38e`), compiles every script of the
repository with both compilers, runs them on the same VM, and compares what they print. Each difference must be listed
in `compare/expected.txt`, with the entry of section 4.1 of `doc/rewrite-plan.md` that explains it. With `-v` it also
shows where the positions of runtime errors moved.

## Known bugs

`bug_*` files describe bugs that exist today, and `new_*` files describe behavior that is planned. A line such as
`#@ xfail M3 reason` says which milestone of `doc/rewrite-plan.md` fixes it. The test fails if the bug disappears,
so that the line gets removed and the test guards the fix from then on.
