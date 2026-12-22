#ifndef BUZZBCODE_H
#define BUZZBCODE_H

/**
 * @file buzzbcode.h
 * @brief The bytecode format: header, function table, and the check made at load time.
 *
 * Bytecode in the format of Buzz 2 (version 2) starts with a header. Integers are little
 * endian.
 *
 * | Bytes | Content                                                   |
 * |-------|-----------------------------------------------------------|
 * | 4     | magic number: two zero bytes, then `BZ`                   |
 * | 2     | version: 2                                                |
 * | 2     | 0                                                         |
 * | 8     | fingerprint: 64-bit FNV-1a hash of all the bytes after it |
 * | 4     | number of functions                                       |
 * |       | the functions, see buzzbcode_fun_t                        |
 *
 * Each function takes 12 bytes, then 2 per capture: entry (4), parameters (2), local slots
 * (2), stack size (2), number of captures (2), then the slot of each capture.
 *
 * The header is followed by the code part, in the layout of Buzz 1: the number of strings
 * (2 bytes), the strings (each one ends with a zero byte), and the instructions. Offsets
 * (jump targets, function entries, debug information) count from the start of the code part.
 *
 * Bytecode of Buzz 1 (version 1) is the code part alone. Its fingerprint is the hash of the
 * whole file. The two formats can't be confused: a code part that starts with two zero bytes
 * has no strings, and its first instruction would be `B` (66), which does not exist.
 */

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

   /** The bytecode version that the compiler writes */
#define BUZZBCODE_VERSION 2

   /** Bytes of the header before the function table */
#define BUZZBCODE_HEADER_SIZE 20

   /** Offset of the fingerprint in the header; the bytes after it are hashed */
#define BUZZBCODE_FINGERPRINT_END 16

   /**
    * A function of the function table.
    *
    * The local slots of a call are: self (slot 0), the captures, the parameters, and the
    * variables of the function. The VM drops the arguments past the parameters.
    */
   typedef struct buzzbcode_fun_s {
      uint32_t entry;    ///< Offset of the first instruction, from the start of the code part
      uint16_t nparams;  ///< Number of parameters
      uint16_t nlocals;  ///< Number of local slots, self, captures and parameters included
      uint16_t maxstack; ///< Most values the function keeps on the operand stack
      uint16_t ncaps;    ///< Number of captures
      uint16_t* caps;    ///< For each capture, the slot of the function that creates the closure
   } buzzbcode_fun_t;

   /**
    * Bytecode, read and checked by buzzbcode_read().
    */
   typedef struct buzzbcode_s {
      uint16_t version;      ///< 1 (Buzz 1, no header) or 2
      uint64_t fingerprint;  ///< As stored (version 2) or computed (version 1)
      uint32_t nfuns;        ///< Functions of the function table; 0 for version 1
      buzzbcode_fun_t* funs; ///< The function table; NULL for version 1
      const uint8_t* code;   ///< The code part, inside the buffer given to buzzbcode_read()
      uint32_t code_size;    ///< Size of the code part
      uint32_t nstrings;     ///< Number of strings
      uint32_t code_start;   ///< Offset of the first instruction in the code part
      uint8_t* checked;      ///< Bit i set if an instruction that was checked starts at offset i
   } buzzbcode_t;

   /**
    * Reads bytecode and checks it.
    *
    * The check covers the header, the fingerprint, the strings, and the code that can run:
    * the instructions exist and are complete, jumps land on instructions, a function never
    * runs past its end, the operand stack never goes below the start of a function and has
    * the same depth on every path to an instruction, string ids exist, the slots of local
    * variables fit the function table, and closures refer to functions.
    * Code that no path reaches is not checked, and can't run.
    * @param b Where to store the result. Free it with buzzbcode_free().
    * @param bytes The bytecode. It must stay valid as long as b is used.
    * @param size Its size.
    * @param err Where to write what is wrong.
    * @param errsize Size of err.
    * @return 1 if the bytecode is valid, 0 if not.
    */
   extern int buzzbcode_read(buzzbcode_t* b,
                             const uint8_t* bytes,
                             uint32_t size,
                             char* err,
                             size_t errsize);

   /**
    * Reads the header and the function table of bytecode, without checking the fingerprint
    * or the code; for tools that show damaged bytecode. The fields nstrings, code_start and
    * checked are not set.
    * @param b Where to store the result. Free it with buzzbcode_free().
    * @param bytes The bytecode. It must stay valid as long as b is used.
    * @param size Its size.
    * @param err Where to write what is wrong.
    * @param errsize Size of err.
    * @return 1 if the header can be read, 0 if not.
    */
   extern int buzzbcode_read_header(buzzbcode_t* b,
                                    const uint8_t* bytes,
                                    uint32_t size,
                                    char* err,
                                    size_t errsize);

   /**
    * Frees what buzzbcode_read() and buzzbcode_read_header() allocated.
    * @param b The bytecode.
    */
   extern void buzzbcode_free(buzzbcode_t* b);

   /**
    * Writes bytecode of version 2: header, function table and code part. The stack size of
    * each function is computed, and the code is checked as buzzbcode_read() does.
    * @param code The code part.
    * @param code_size Its size.
    * @param funs The function table; the field maxstack is set.
    * @param nfuns The number of functions.
    * @param out Where to store the bytecode, allocated with malloc().
    * @param out_size Where to store its size.
    * @param err Where to write what is wrong.
    * @param errsize Size of err.
    * @return 1 on success, 0 if the code is not valid.
    */
   extern int buzzbcode_write(const uint8_t* code,
                              uint32_t code_size,
                              buzzbcode_fun_t* funs,
                              uint32_t nfuns,
                              uint8_t** out,
                              uint32_t* out_size,
                              char* err,
                              size_t errsize);

   /**
    * The version of bytecode, without checking it.
    * @param bytes The bytecode.
    * @param size Its size.
    * @return 2 if it starts with the magic number, 1 otherwise.
    */
   extern int buzzbcode_version(const uint8_t* bytes,
                                uint32_t size);

   /**
    * The 64-bit FNV-1a hash of some bytes.
    * @param bytes The bytes.
    * @param size How many.
    * @return The hash.
    */
   extern uint64_t buzzbcode_fnv1a(const uint8_t* bytes,
                                   size_t size);

#ifdef __cplusplus
}
#endif

#endif
