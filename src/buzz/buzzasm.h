#ifndef BUZZASM_H
#define BUZZASM_H

/**
 * @file buzzasm.h
 * @brief Assembler and disassembler of Buzz assembly code.
 */

#include <buzz/buzzvm.h>
#include <buzz/buzzdebug.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * Compiles an assembly file into bytecode.
    * @param fname The file name where the code is located.
    * @param buf The buffer in which the bytecode will be stored. Created internally.
    * @param size The size of the bytecode buffer.
    * @param dbg The debug data structure to fill into. Created internally.
    * @return 0 if no error occurred, 1 for I/O error, 2 for compilation error.
    */
   extern int buzz_asm(const char* fname,
                       uint8_t** buf,
                       uint32_t* size,
                       buzzdebug_t* dbg);

   /**
    * Writes a string in double quotes, as assembly files store them.
    * Escapes: `\n`, `\t`, `\r`, `\\`, `\"`, and `\xNN` for the other control characters.
    * @param f Where to write.
    * @param str The string.
    * @param len Its length.
    */
   extern void buzz_asm_quote(FILE* f,
                              const char* str,
                              size_t len);

   /**
    * Decompiles bytecode into an assembly file.
    * @param buf The buffer in which the bytecode is stored.
    * @param size The size of the bytecode buffer.
    * @param dbg The debug data structure.
    * @param fname The file name where the assembly will be written.
    * @return 0 if no error occurred, 1 for I/O error, 2 for decompilation error.
    */
   extern int buzz_deasm(const uint8_t* buf,
                         uint32_t size,
                         buzzdebug_t dbg,
                         const char* fname);

   /**
    * Decompiles the bytecode of a single instruction.
    * This function writes the decompiled instruction into a new string pointed to by
    * *buf. When you're done with it, you must free it.
    * NOTE: no sanity check is performed to make sure that this function does not
    * read beyond the bcode buffer size.
    * @param bcode The buffer in which the bytecode is stored.
    * @param off The offset at which decompilation must occur.
    * @param buf The bytecode where the 
    * @return 1 if no error occurred, 0 for decompilation error.
    */
   extern int buzz_instruction_deasm(const uint8_t* bcode,
                                     uint32_t off,
                                     char** buf);

#ifdef __cplusplus
}
#endif

#endif
