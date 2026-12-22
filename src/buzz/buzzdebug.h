#ifndef BUZZDEBUG_H
#define BUZZDEBUG_H

/**
 * @file buzzdebug.h
 * @brief Debug information: source positions, functions, local variables and breakpoints.
 */

/** @cond */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
/** @endcond */

#include <stdio.h>
#include <buzz/buzzvm.h>
#include <buzz/buzzset.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * A position in a script.
    */
   struct buzzdebug_entry_s {
      /** Script line */
      uint64_t line;
      /** Script column */
      uint64_t col;
      /** Script file name */
      const char* fname;
   };
   /** Pointer to a position in a script. */
   typedef struct buzzdebug_entry_s* buzzdebug_entry_t;

   /**
    * Not used: replaced by buzzdebug_function_s. Kept so that code that names it compiles.
    */
   struct buzzdebug_fep_entry_s {
      /** Offset of the function */
      int64_t off;
      /** Name of the function */
      char* fname;
      /** Documentation string of the function */
      char* docstring;
      /** Names of the parameters */
      buzzdarray_t params;
   };

   /**
    * A function of the script.
    */
   struct buzzdebug_function_s {
      /** Its name: that of the variable or key it was assigned to, "<lambda>" or "<script>" */
      char* name;
      /** Offset of its first instruction */
      int32_t entry;
      /** Offset after its last instruction */
      int32_t end;
   };
   /** Pointer to a function of the script. */
   typedef struct buzzdebug_function_s* buzzdebug_function_t;

   /**
    * A local variable of the script. Inside nested functions, the variables of the enclosing
    * functions are listed again, with the range of the nested function. When two visible
    * variables have the same name, the one with the higher slot hides the other.
    */
   struct buzzdebug_local_s {
      /** Its name */
      char* name;
      /** Its position in the activation record of the function */
      uint32_t slot;
      /** First offset where it exists */
      int32_t from;
      /** Offset after the last one where it exists */
      int32_t to;
   };
   /** Pointer to a local variable of the script. */
   typedef struct buzzdebug_local_s* buzzdebug_local_t;

   /** Version of the debug information files written by buzzdebug_tofile() */
#define BUZZDEBUG_FILE_VERSION 2

   /**
    * Definition of the buzz debug data structure.
    */
   struct buzzdebug_s {
      /** File name set */
      buzzset_t fnames;
      /** Offset -> script information */
      buzzdict_t off2script;
      /** Script -> offset information */
      buzzdict_t script2off;
      /** Not used, always NULL: see functions */
      buzzdarray_t feps;
      /** Breakpoint list */
      buzzdarray_t breakpoints;
      /** Functions (buzzdebug_function_t), in the order they were added */
      buzzdarray_t functions;
      /** Local variables (buzzdebug_local_t), in the order they were added */
      buzzdarray_t locals;
      /** Fingerprint of the bytecode this information is about; 0 if unknown */
      uint64_t fingerprint;
   };
   /** Pointer to debug information. */
   typedef struct buzzdebug_s* buzzdebug_t;

   /**
    * Creates a new debug structure.
    * @return A new debug structure.
    */
   extern buzzdebug_t buzzdebug_new();

   /**
    * Destroys the given debug structure.
    * @param dbg The debug structure.
    */
   extern void buzzdebug_destroy(buzzdebug_t* dbg);

   /**
    * Reads a debug information file into the given data structure.
    * Reads the current format and the one of Buzz before version 2, which has only positions.
    * @param dbg The debug structure.
    * @param fname The file to read from.
    * @returns 1 if no error, 0 otherwise.
    */
   extern int buzzdebug_fromfile(buzzdebug_t dbg,
                                 const char* fname);

   /**
    * Writes the content of a debug data structure to file, in the format of version
    * BUZZDEBUG_FILE_VERSION. The target file is truncated before being written into.
    * @param fname The file to write into.
    * @param dbg The debug structure.
    * @returns 0 if no error, 1 otherwise.
    */
   extern int buzzdebug_tofile(const char* fname,
                               buzzdebug_t dbg);

   /**
    * Adds a function.
    * @param dbg The debug data structure.
    * @param name The name of the function.
    * @param entry The offset of its first instruction.
    * @param end The offset after its last instruction.
    */
   extern void buzzdebug_function_add(buzzdebug_t dbg,
                                      const char* name,
                                      int32_t entry,
                                      int32_t end);

   /**
    * Returns the function that contains an offset, or NULL.
    * @param dbg The debug data structure.
    * @param offset The bytecode offset.
    * @return The function, or NULL.
    */
   extern buzzdebug_function_t buzzdebug_function_at(buzzdebug_t dbg,
                                                     int32_t offset);

   /**
    * Adds a local variable.
    * @param dbg The debug data structure.
    * @param name The name of the variable.
    * @param slot Its position in the activation record.
    * @param from The first offset where it exists.
    * @param to The offset after the last one where it exists.
    */
   extern void buzzdebug_local_add(buzzdebug_t dbg,
                                   const char* name,
                                   uint32_t slot,
                                   int32_t from,
                                   int32_t to);

   /**
    * Finds the local variables that are visible at an offset, without those hidden by
    * another variable with the same name. They are sorted by slot.
    * @param dbg The debug data structure.
    * @param offset The bytecode offset.
    * @param buf Where to put them.
    * @param max The size of buf.
    * @return The number of visible variables, which can be more than max.
    */
   extern uint32_t buzzdebug_locals_at(buzzdebug_t dbg,
                                       int32_t offset,
                                       buzzdebug_local_t* buf,
                                       uint32_t max);

   /**
    * Computes the fingerprint of a bytecode: the 64-bit FNV-1a hash of the bytes after the
    * fingerprint field for bytecode of version 2, of all its bytes for bytecode of Buzz 1
    * (see buzzbcode.h). The fingerprint stored in the bytecode is not trusted.
    * Compare it with the field fingerprint to know whether debug information matches a
    * bytecode. A VM gives the fingerprint of its bytecode with buzzvm_fingerprint().
    * @param bcode The bytecode.
    * @param size Its size.
    * @return The fingerprint.
    */
   extern uint64_t buzzdebug_fingerprint_bcode(const uint8_t* bcode,
                                               uint32_t size);

   /**
    * Sets the given debug information for a specific bytecode offset.
    * @param dbg The debug data structure.
    * @param offset The bytecode offset.
    * @param line The script line number.
    * @param col The script column number.
    * @param fname The file name.
    */
   extern void buzzdebug_info_set(buzzdebug_t dbg,
                                  int32_t offset,
                                  uint64_t line,
                                  uint64_t col,
                                  const char* fname);

   /**
    * Retrieves a pointer to the offset corresponding to the given script position.
    * If nothing was found, NULL is returned.
    * @param dbg The debug data structure.
    * @param line The line in the script.
    * @param col The column in the script.
    * @param fname The file name in the script.
    * @return A pointer to the value of the found offset, or NULL.
    */
   extern const int32_t* buzzdebug_info_get_fromscript(buzzdebug_t dbg,
                                                       uint64_t line,
                                                       uint64_t col,
                                                       const char* fname);
   
   /**
    * Sets a breakpoint at the given offset.
    * @param dbg The debug data structure.
    * @param off The bytecode offset.
    */
   extern void buzzdebug_breakpoint_set_offset(buzzdebug_t dbg,
                                               int32_t off);

   /**
    * Returns 1 if a breakpoint exists at the given offset.
    * @param dbg The debug data structure.
    * @param off The bytecode offset.
    * @return 1 if a breakpoint exists at the given offset.
    */
   extern int buzzdebug_breakpoint_exists(buzzdebug_t dbg,
                                          int32_t off);

   /**
    * Executes a script up to completion, stopping for beakpoints.
    * @param vm The VM data.
    * @param dbg The debug data structure.
    * @return The updated VM state.
    */
   extern buzzvm_state buzzdebug_continue(buzzvm_t vm,
                                          buzzdebug_t dbg);

   /**
    * Calls a Buzz closure, stopping for breakpoints.
    * It expects the stack to be as follows:
    * #1   arg1
    * #2   arg2
    * ...
    * \#N   argN
    * \#N+1 closure
    * This function pops all arguments.
    * @param vm The VM data.
    * @param argc The number of arguments.
    * @param dbg The debug data structure.
    * @return 0 if everything OK, a non-zero value in case of error
    */
   extern buzzvm_state buzzdebug_closure_call(buzzvm_t vm,
                                              uint32_t argc,
                                              buzzdebug_t dbg);

   /**
    * Calls a function defined in Buzz, stopping for breakpoints.
    * It expects the stack to be as follows:
    * #1 arg1
    * #2 arg2
    * ...
    * \#N argN
    * This function pops all arguments.
    * @param vm The VM data.
    * @param fname The function name.
    * @param argc The number of arguments.
    * @param dbg The debug data structure.
    * @return 0 if everything OK, a non-zero value in case of error
    */
   extern buzzvm_state buzzdebug_function_call(buzzvm_t vm,
                                               const char* fname,
                                               uint32_t argc,
                                               buzzdebug_t dbg);

   /**
    * Dumps the operand stack of an active call.
    * The index goes from 1 (the current call) to the number of active
    * calls, the outermost being the global code.
    * @param vm The VM data.
    * @param idx The index of the stack to dump.
    * @param stream The output stream.
    */
   extern void buzzdebug_stack_dump(buzzvm_t vm,
                                    uint32_t idx,
                                    FILE* stream);

   /**
    * Prints the backtrace (i.e., the call stack).
    * @param vm The VM data.
    * @param dbg The debug data structure.
    * @param stream The output stream.
    */
   extern void buzzdebug_backtrace(buzzvm_t vm,
                                   buzzdebug_t dbg,
                                   FILE* stream);

   /**
    * Dumps the current global symbol table.
    * @param vm The VM data.
    * @param stream The output stream.
    */
   extern void buzzdebug_gsyms_dump(buzzvm_t vm,
                                    FILE* stream);

#ifdef __cplusplus
}
#endif

/**
 * Returns the debug data corresponding to the given offset.
 * This function returns NULL if the offset is not stored in the structure.
 * @param dbg The debug data structure.
 * @param off The bytecode offset.
 * @return The debug data corresponding to the given offset.
 */
#define buzzdebug_info_get_fromoffset(dbg, off) buzzdict_get(dbg->off2script, off, buzzdebug_entry_t)

/**
 * Returns the number of elements in the data structure.
 * @param dbg The debug data structure.
 */
#define buzzdebug_info_count(dbg) buzzdict_size(dbg->off2script)

/**
 * Returns 1 if the data structure is empty, 0 otherwise.
 * @param dbg The debug data structure.
 */
#define buzzdebug_info_isempty(dbg) buzzdict_isempty(dbg->off2script)

/**
 * Returns 1 if debug data at the offset exists, 0 otherwise.
 * @param dbg The debug data structure.
 * @param off The bytecode offset.
 */
#define buzzdebug_info_exists_offset(dbg, off) buzzdict_exists(dbg->off2script, off)

/**
 * Returns the offset of a breakpoint given its index.
 * @param dbg The debug data structure.
 * @param idx The index of the wanted breakpoint.
 */
#define buzzdebug_breakpoint_get_offset(dbg, idx) buzzdarray_get(dbg->breakpoints, idx, int32_t)

/**
 * Removes a breakpoint given its index.
 * @param dbg The debug data structure.
 * @param idx The index of the wanted breakpoint.
 */
#define buzzdebug_breakpoint_remove(dbg, idx) buzzdarray_remove(dbg->breakpoints, idx)

/**
 * Removes all breakpoints.
 * @param dbg The debug data structure.
 */
#define buzzdebug_breakpoint_clear(dbg) buzzdarray_clear(dbg->breakpoints, 5)

/**
 * Returns the number of functions.
 * @param dbg The debug data structure.
 */
#define buzzdebug_function_count(dbg) buzzdarray_size((dbg)->functions)

/**
 * Returns a function.
 * @param dbg The debug data structure.
 * @param idx The index, from 0 to buzzdebug_function_count()-1.
 */
#define buzzdebug_function_get(dbg, idx) buzzdarray_get((dbg)->functions, idx, buzzdebug_function_t)

/**
 * Returns the number of local variables.
 * @param dbg The debug data structure.
 */
#define buzzdebug_local_count(dbg) buzzdarray_size((dbg)->locals)

/**
 * Returns a local variable.
 * @param dbg The debug data structure.
 * @param idx The index, from 0 to buzzdebug_local_count()-1.
 */
#define buzzdebug_local_get(dbg, idx) buzzdarray_get((dbg)->locals, idx, buzzdebug_local_t)

/**
 * Returns the number of breakpoints currently set.
 * @param dbg The debug data structure.
 */
#define buzzdebug_breakpoint_count(dbg) buzzdarray_size(dbg->breakpoints)

#endif
