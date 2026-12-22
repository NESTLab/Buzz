#ifndef BUZZC_H
#define BUZZC_H

/**
 * @file buzzc.h
 * @brief libbuzzc: the Buzz compiler as a library.
 *
 *   source -> lexer -> parser -> AST -> resolver -> code generator -> bytecode + debug information
 *
 * Usage:
 *
 * @code
 *   buzzc_t c = buzzc_new();
 *   buzzc_add_include_dir(c, "/my/libs");
 *   if(buzzc_compile_file(c, "script.bzz")) {
 *      buzzc_write_bcode(c, "script.bo");
 *      buzzc_write_debug(c, "script.bdb");
 *   }
 *   buzzc_print_diags(c, stderr);
 *   buzzc_destroy(&c);
 * @endcode
 *
 * A compiler object can compile several scripts, one after the other. Each compilation replaces the
 * results and the messages of the previous one.
 */

#include <buzz/buzzdebug.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * The compiler state.
    */
   typedef struct buzzc_s* buzzc_t;

   /**
    * How serious a message is.
    */
   typedef enum {
      BUZZC_ERROR = 0, /**< The script does not compile */
      BUZZC_WARNING,   /**< The script compiles, but something looks wrong */
      BUZZC_NOTE       /**< More information about the previous message */
   } buzzc_severity_e;

   /**
    * A message about the script.
    */
   struct buzzc_diag_s {
      /** How serious it is */
      buzzc_severity_e severity;
      /** Absolute path of the file, or the name given to buzzc_compile_string() */
      const char* file;
      /** Line, starting at 1; 0 when the message is not about a position */
      uint32_t line;
      /** Column in bytes, starting at 1; 0 when the message is not about a position */
      uint32_t col;
      /** The message, without position */
      const char* message;
   };
   /** A message, as buzzc_diag_get() returns it. */
   typedef const struct buzzc_diag_s* buzzc_diag_t;

   /**
    * Creates a new compiler.
    * By default, included files are looked for in the current directory, then in the
    * directories of the environment variable BUZZ_INCLUDE_PATH, then in the directories
    * added with buzzc_add_include_dir().
    * @return A new compiler.
    */
   extern buzzc_t buzzc_new();

   /**
    * Destroys a compiler.
    * @param c The compiler.
    */
   extern void buzzc_destroy(buzzc_t* c);

   /**
    * Adds a directory where included files are looked for.
    * @param c The compiler.
    * @param dir The directory.
    */
   extern void buzzc_add_include_dir(buzzc_t c,
                                     const char* dir);

   /**
    * Sets whether the environment variable BUZZ_INCLUDE_PATH is used (the default).
    * @param c The compiler.
    * @param use 1 to use it, 0 not to.
    */
   extern void buzzc_use_env_include_path(buzzc_t c,
                                          int use);

   /**
    * Adds a string to the string table of the bytecode, before those of the script.
    * The first string added has id 0, the second id 1, and so on.
    * @param c The compiler.
    * @param str The string.
    */
   extern void buzzc_add_string(buzzc_t c,
                                const char* str);

   /**
    * Adds a robot description (.bzi file): the names that the robot provides to scripts. With it,
    * the compiler warns about unknown names and calls with the wrong number of arguments. With
    * several descriptions, the script must work on all the robots. Descriptions never change the
    * bytecode.
    * The file is looked for when a script is compiled: as given, then, if the name is not an
    * absolute path, with and without the extension .bzi in the include path and in the directory
    * where Buzz installs its robot descriptions (BUZZ_ROBOT_DIR in buzz/config.h).
    * @param c The compiler.
    * @param fname The file name, or the name of an installed description such as "footbot".
    */
   extern void buzzc_add_robot(buzzc_t c,
                               const char* fname);

   /**
    * Sets the version of the language. With 1, the words that Buzz 2 reserves (true, false,
    * break, continue, import) are names, as in Buzz 1. The default is 2.
    * @param c The compiler.
    * @param std 1 or 2.
    * @return 1 on success, 0 if the version is not 1 or 2.
    */
   extern int buzzc_set_standard(buzzc_t c,
                                 int std);

   /**
    * Sets the VM the bytecode is for.
    * - "buzz2" (the default): bytecode of version 2, with a header and the instructions of
    *   Buzz 2 (see buzzbcode.h).
    * - "classic": bytecode of Buzz 1, for the VMs of Buzz 1 and BittyBuzz. Closures get a copy
    *   of the variables of the function that creates them, as in Buzz 1, so a script where a
    *   closure must see a later change of a variable (D1) gives an error. A function that gets
    *   more arguments than it has parameters passes them on to the closures it creates, as in
    *   Buzz 1.
    * @param c The compiler.
    * @param target The name of the target.
    * @return 1 on success, 0 if the target is unknown.
    */
   extern int buzzc_set_target(buzzc_t c,
                               const char* target);

   /**
    * Sets whether warnings are reported (the default). Errors are always reported.
    * @param c The compiler.
    * @param on 1 to report warnings, 0 not to.
    */
   extern void buzzc_set_warnings(buzzc_t c,
                                  int on);

   /**
    * Sets the migration mode. The script is read as a Buzz 1 script, and the only warnings are
    * about what means something else in Buzz 2: words that became reserved, operators whose
    * precedence changed, and variables that closures will share instead of copying (D1).
    * The script is compiled as usual.
    * @param c The compiler.
    * @param on 1 to turn it on, 0 to turn it off (the default).
    */
   extern void buzzc_set_migrate(buzzc_t c,
                                 int on);

   /**
    * Returns the names that every script gets without a robot description, in the format of a
    * robot description (.bzi): the names of the VM, and log(), which every host gives. Editors
    * use it for completion and help.
    * @return The description, a constant string.
    */
   extern const char* buzzc_builtin_names(void);

   /**
    * Compiles a script file.
    * @param c The compiler.
    * @param fname The file name.
    * @return 1 if the script compiled, 0 if there were errors.
    */
   extern int buzzc_compile_file(buzzc_t c,
                                 const char* fname);

   /**
    * Compiles a script held in memory.
    * @param c The compiler.
    * @param name The name used for the script in messages and debug information.
    * @param text The script. It must end with a '\0'.
    * @return 1 if the script compiled, 0 if there were errors.
    */
   extern int buzzc_compile_string(buzzc_t c,
                                   const char* name,
                                   const char* text);

   /**
    * Returns the number of messages of the last compilation.
    * @param c The compiler.
    * @return The number of messages.
    */
   extern uint32_t buzzc_diag_count(buzzc_t c);

   /**
    * Returns a message of the last compilation.
    * @param c The compiler.
    * @param i The index of the message, from 0 to buzzc_diag_count()-1.
    * @return The message.
    */
   extern buzzc_diag_t buzzc_diag_get(buzzc_t c,
                                      uint32_t i);

   /**
    * Returns the number of errors in the last compilation.
    * @param c The compiler.
    * @return The number of errors.
    */
   extern uint32_t buzzc_error_count(buzzc_t c);

   /**
    * Prints the messages of the last compilation, each with the line of the script it is about.
    * The first line of each message is "file:line:col: error: message".
    * @param c The compiler.
    * @param f Where to print.
    */
   extern void buzzc_print_diags(buzzc_t c,
                                 FILE* f);

   /**
    * Returns the bytecode of the last successful compilation.
    * @param c The compiler.
    * @param size Set to the size of the bytecode.
    * @return The bytecode, owned by the compiler, or NULL.
    */
   extern const uint8_t* buzzc_bcode(buzzc_t c,
                                     uint32_t* size);

   /**
    * Returns the debug information of the last successful compilation.
    * @param c The compiler.
    * @return The debug information, owned by the compiler, or NULL.
    */
   extern buzzdebug_t buzzc_debug(buzzc_t c);

   /**
    * Writes the bytecode of the last successful compilation to a file.
    * @param c The compiler.
    * @param fname The file name.
    * @return 1 on success, 0 on failure (errno is set).
    */
   extern int buzzc_write_bcode(buzzc_t c,
                                const char* fname);

   /**
    * Writes the debug information of the last successful compilation to a file.
    * @param c The compiler.
    * @param fname The file name.
    * @return 1 on success, 0 on failure (errno is set).
    */
   extern int buzzc_write_debug(buzzc_t c,
                                const char* fname);

   /**
    * Writes the last successful compilation as assembly, which bzzasm reads.
    * @param c The compiler.
    * @param f Where to write.
    * @return 1 on success, 0 on failure.
    */
   extern int buzzc_write_asm(buzzc_t c,
                              FILE* f);

#ifdef __cplusplus
}
#endif

#endif
