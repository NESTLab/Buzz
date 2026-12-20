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
