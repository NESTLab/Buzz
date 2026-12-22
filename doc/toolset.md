# Buzz Toolset

![](diagrams/toolset.png)

The most common use of the Buzz toolset is to compile a Buzz script into bytecode executable by the [Buzz Virtual Machine](concepts/vm.md). The `bzzc` command does it in one step. The same work can be done in two steps, to look at the [assembly code](technical-specifications/assembler.md) in between, as shown in the above image:

  * The `bzzparse` command translates the input script into assembly code.
  * The `bzzasm` command compiles the annotated assembly code into bytecode, and produces an extra file that contains debug information.

Both ways give the same files. The compiler is also a C library, `libbuzzc` (header `buzz/buzzc.h`), for programs that compile scripts themselves.

The fourth tool, called `bzzdeasm`, produces an annotated assembly file from the bytecode and the debug information.

<a name="bzzc"></a>
## bzzc

```bash
bzzc [options] <file.bzz>
```

This command compiles a script `file.bzz` into two files: `file.bo` (the bytecode file), and `file.bdb` (the debugging information file).

Errors are written as `file:line:column: error: message`, followed by the line of the script and a `^` under the column. `bzzc` reports several errors in one run, up to 20. Warnings, written `file:line:column: warning: message`, point at code that compiles but is probably wrong (see the [list of warnings](technical-specifications/syntax.md#warnings)); they don't stop the compilation. Messages come in the order of the files and lines.

Included files are looked for next to the file that includes them, then as written, relative to the current directory, then in the directories of `BUZZ_INCLUDE_PATH`, then in those given with `-I`.

The `bzzc` command accepts the following options:

  * `-I|--include path1:path2:...:pathN`: specifies a list of include paths, searched after `BUZZ_INCLUDE_PATH`
  * `-b|--bytecode file.bo`: specifies an explicit name for the bytecode file
  * `-d|--debug file.bdb`: specifies an explicit name for the debugging information file
  * `-a|--asm file.basm`: also writes the assembly code
  * `-r|--robot robot`: checks the script against a [robot description](technical-specifications/syntax.md#robot-descriptions): a `.bzi` file, or the name of one, such as `footbot`. The option can be repeated for a script meant for several kinds of robots. A description is looked for as given, then, with and without `.bzi`, in the same directories as included files, then in `$PREFIX/share/buzz/robots`, where Buzz installs `footbot`, `eyebot`, `spiri` and `rosbuzz`. Without this option, `bzzc` lists the names that the robot must provide in a single note.
  * `--std=1`: reads the script as Buzz 1, where `true`, `false`, `break`, `continue` and `import` are names. The rest of the language is Buzz 2.
  * `--target=classic`: writes bytecode of Buzz 1, which the VM of Buzz 1 and BittyBuzz run (see [the bytecode](technical-specifications/assembler.md#the-bytecode)). Lambdas get copies of the variables around them, as in Buzz 1, so a script where a lambda must see a later change of a variable is an error. The default, `--target=buzz2`, writes bytecode of version 2, which only the VM of Buzz 2 runs.
  * `--migrate`: lists, as warnings, the places of a Buzz 1 script that mean something else in Buzz 2 (operator precedence, short-circuiting, `return` followed by a value on the next line, a file included twice, lambda parameters that hide parent variables, variables that closures share in Buzz 2 but copy in Buzz 1, the words that Buzz 2 reserves), and writes no file. It reads the script as `--std=1` does.
  * `-c|--check`: reports errors and warnings, and writes no file
  * `--builtins`: prints the names that every script gets, the names of the VM and `log`, as a robot description, and stops
  * `-w|--no-warnings`: reports only errors
  * `-h|--help`: shows help on the command line
  * `-v|--version`: shows the version

Older versions of `bzzc` called `bzzparse` and `bzzasm`, found through the variables `BZZPARSE` and `BZZASM`. They are no longer used.

<a name="bzzparse"></a>
## bzzparse

```bash
bzzparse <infile.bzz> <outfile.basm> [strings.bst]
```

This command compiles the Buzz script `infile.bzz` into an [assembly code](technical-specifications/assembler.md) file `outfile.basm`. The assembly code is [annotated with debug information](technical-specifications/assembler.md#debugging_information) that specifies, for each instruction, the corresponding position in the original script file, as well as in any included files.

`bzzparse` looks into the variable `BUZZ_INCLUDE_PATH` to get a list of include paths. The paths are expressed as a colon-separated list:

```bash
export BUZZ_INCLUDE_PATH=path1:path2:...:pathN
```

The optional file `strings.bst` lists strings, one per line, that get the first string ids, in that order.

<a name="bzzasm"></a>
## bzzasm

```bash
bzzasm <infile.basm> <outfile.bo> <outfile.bdb>
```

This command compiles a Buzz [assembly code](technical-specifications/assembler.md) file `infile.basm` and produces two output files. The first, `outfile.bo`, is the bytecode to be executed by the [Buzz Virtual Machine](concepts/vm.md). The second, `outfile.bdb`, is a binary file containing debugging information.

<a name="bzzdeasm"></a>
## bzzdeasm

```bash
bzzdeasm <infile.bo> <infile.bdb> <outfile.basm>
```

This tool takes as input a bytecode file `infile.bo` and the corresponding debugging information file `infile.bdb`, and produces an [assembly code](technical-specifications/assembler.md) file `outfile.basm`.

<a name="bzzrun"></a>
## bzzrun

```bash
bzzrun [--trace] file.bo file.bdb
```

This is a simple interpreter that executes the given Buzz bytecode file `file.bo`. Its main purpose is to provide a starting point for projects that [integrate Buzz as extension language](integration.md).

As such, the [source code of `bzzrun`](https://github.com/MISTLab/Buzz/blob/master/src/buzz/buzzrun.c) is more interesting than what the command actually does. `bzzrun` can also be used as a simple interpreter for standalone Buzz scripts that do not use any messaging (e.g., neighbors, groups, virtual stigmergy, etc.).

## CMake Support

[CMake](https://cmake.org) is a popular tool to automated the creation of [Makefiles](https://www.gnu.org/software/make). The Buzz distribution includes two CMake modules that make it possible to discover where Buzz was installed, and to use the toolset to compile Buzz scripts. The CMake modules are installed in `$PREFIX/share/buzz/cmake`. `$PREFIX` is the prefix of the Buzz installation, whose default value is `/usr/local`.

### Configuring CMake to Find the Modules

You have two ways to let CMake find the modules.

The first way is to set the variable `CMAKE_MODULE_PATH` to `$PREFIX/share/buzz/cmake` somewhere in your `CMakeLists.txt` file. This will instruct CMake to go look for these modules in that directory. Assuming `$PREFIX` is `/usr/local`, you could write:
```cmake
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} /usr/local/share/buzz/cmake)
```

The second way to let CMake find the Buzz modules is to symlink the modules directly into the CMake distribution. Assuming CMake was installed in `/usr/local`, type:
```bash
cd /usr/local/share/cmake/Modules
sudo ln -s /usr/local/share/buzz/cmake/FindBuzz.cmake
sudo ln -s /usr/local/share/buzz/cmake/UseBuzz.cmake
```

### Using the Modules

Two modules exist: the first, `FindBuzz.cmake`, looks for Buzz tools, libraries, and headers. The second, `UseBuzz.cmake`, defines the command `buzz_make()`, which tells CMake how to compile a Buzz script.

If you intend to use Buzz, you must include a call to both modules in your `CMakeLists.txt` file. You can do this in many ways, but the two most common use cases are the following.

#### 1. Buzz is a required tool in your project
```cmake
# Look for Buzz tools, libraries, and headers
find_package(Buzz REQUIRED)
# Define Buzz-related commands
include(UseBuzz)
# Compile a script that does not include any other script
buzz_make(script1.bzz)
# Compile a script that includes dep1.bzz and dep2.bzz
buzz_make(script2.bzz INCLUDES dep1.bzz dep2.bzz)
# Compile a script for foot-bots, and check it against their description
buzz_make(script3.bzz ROBOTS footbot)
```

#### 2. Buzz is an optional tool in your project
```cmake
# Look for Buzz tools, libraries, and headers
find_package(Buzz)
if(BUZZ_FOUND)
  # Define Buzz-related commands
  include(UseBuzz)
  # Compile a script that does not include any other script
  buzz_make(script1.bzz)
  # Compile a script that includes inc1.bzz and inc2.bzz
  buzz_make(script2.bzz INCLUDES inc1.bzz inc2.bzz)
endif(BUZZ_FOUND)
```

`ROBOTS` takes the same values as `bzzc --robot`: the name of an installed description, or a `.bzi` file of the project, whose changes then trigger a new compilation.

## Emacs

Buzz installs a major mode for Emacs, `buzz-mode`, in `$PREFIX/share/buzz/emacs`. It works with Emacs 27.1 or later.
To use it, add to your init file:

```elisp
(add-to-list 'load-path "/usr/local/share/buzz/emacs")
(require 'buzz-mode)
(add-hook 'buzz-mode-hook #'flymake-mode)
```

You can also install the file with `M-x package-install-file`. The mode opens `.bzz` scripts and `.bzi` robot
descriptions, and gives:

  * highlighting and indentation (`buzz-indent-level`, 2 spaces by default);
  * the errors and warnings of `bzzc` as you type, with `flymake-mode`; `M-g n` and `M-g p` go from one to the next;
  * `C-c C-c` to compile the script with `bzzc` (with a prefix argument, you can edit the command first);
  * completion (`C-M-i`) of the built-in names, of those of the robot and of those of the script, and help in the echo
    area: the arguments of the function you are calling, and the comment of the robot description;
  * the functions of the script in `M-x imenu`, and in the mode line with `which-function-mode`;
  * closing brackets and quotes typed for you (`buzz-electric-pair`).

The variable `buzz-robots` lists the robot descriptions to check scripts against, as `bzzc --robot` does, and
`buzz-include-path` the directories of `bzzc -I`. Set them for a project in its `.dir-locals.el`:

```elisp
((buzz-mode . ((buzz-robots . ("footbot"))
               (buzz-include-path . ("lib")))))
```

`buzz-bzzc-program` is the compiler to use, `bzzc` by default. If the robot descriptions are not installed where `bzzc`
looks for them, set `buzz-robot-directory`.
