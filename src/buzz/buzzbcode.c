#include "buzzbcode.h"
#include "buzzvm.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Reading, checking and writing bytecode. The layout is described in buzzbcode.h.
 */

static const uint8_t buzzbcode_magic[4] = { 0, 0, 'B', 'Z' };

#define BIT_SET(B, I) ((B)[(I) >> 3] |= (uint8_t)(1u << ((I) & 7)))
#define BIT_GET(B, I) (((B)[(I) >> 3] >> ((I) & 7)) & 1)

/* Most values the operand stack of a function may hold, as the table stores 16 bits */
#define BUZZBCODE_MAX_STACK 65535

/****************************************/
/****************************************/

uint64_t buzzbcode_fnv1a(const uint8_t* bytes, size_t size) {
   uint64_t h = 14695981039346656037ull;
   for(size_t i = 0; i < size; ++i) {
      h ^= bytes[i];
      h *= 1099511628211ull;
   }
   return h;
}

int buzzbcode_version(const uint8_t* bytes, uint32_t size) {
   return (size >= 4 && memcmp(bytes, buzzbcode_magic, 4) == 0) ? 2 : 1;
}

static uint32_t rd16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t* p) { return rd16(p) | (rd16(p + 2) << 16); }
static uint64_t rd64(const uint8_t* p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static void wr16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t* p, uint32_t v) { wr16(p, v); wr16(p + 2, v >> 16); }
static void wr64(uint8_t* p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }

static int buzzbcode_fail(char* err, size_t errsize, const char* fmt, ...) {
   if(err && errsize > 0) {
      va_list ap;
      va_start(ap, fmt);
      vsnprintf(err, errsize, fmt, ap);
      va_end(ap);
   }
   return 0;
}

static uint32_t buzzbcode_instr_size(uint8_t op) {
   return op >= BUZZVM_INSTR_PUSHF ? 5 : 1;
}

/****************************************/
/****************************************/

/*
 * The check. First the code is read in a line: every byte belongs to an instruction. Then
 * the code that can run is followed from each entry point (the global code, the functions
 * of the table, the targets of pushcn and pushl), with the depth of the operand stack before
 * each instruction.
 */

struct buzzbcode_check_s {
   buzzbcode_t* b;
   uint8_t* istart;   /* an instruction starts here */
   uint8_t* jtarget;  /* a jump lands here */
   uint8_t* analyzed; /* an entry point already followed */
   int32_t* depth;    /* stack depth before the instruction, -1 if not reached from this entry */
   uint32_t* work;    /* instructions still to follow */
   uint32_t nwork;
   uint32_t* touched; /* instructions reached from this entry */
   uint32_t ntouched;
   char* err;
   size_t errsize;
};

static int buzzbcode_reach(struct buzzbcode_check_s* k, uint32_t from, uint32_t to, int32_t d) {
   if(k->depth[to] < 0) {
      k->depth[to] = d;
      k->touched[k->ntouched++] = to;
      k->work[k->nwork++] = to;
      return 1;
   }
   if(k->depth[to] != d)
      return buzzbcode_fail(k->err, k->errsize,
                            "the stack holds %d or %d values at %u, depending on the path (from %u)",
                            k->depth[to], d, to, from);
   return 1;
}

/*
 * Follows the code from an entry point. fun is the function of the table that starts there,
 * or NULL. Returns the largest stack depth, or -1 on error.
 */
static int32_t buzzbcode_follow(struct buzzbcode_check_s* k, uint32_t entry, const buzzbcode_fun_t* fun) {
   buzzbcode_t* b = k->b;
   const uint8_t* code = b->code;
   int32_t maxd = 0;
   int ok = 1;
   k->nwork = 0;
   k->ntouched = 0;
   buzzbcode_reach(k, entry, entry, 0);
   while(ok && k->nwork > 0) {
      uint32_t off = k->work[--k->nwork];
      int32_t d = k->depth[off];
      uint8_t op = code[off];
      uint32_t arg = buzzbcode_instr_size(op) == 5 ? rd32(code + off + 1) : 0;
      uint32_t next = off + buzzbcode_instr_size(op);
      int32_t need = 0, eff = 0;
      int falls = 1;
      int64_t target = -1;
      BIT_SET(b->checked, off);
      switch(op) {
         case BUZZVM_INSTR_NOP:
         case BUZZVM_INSTR_LREMOVE:
            break;
         case BUZZVM_INSTR_DONE:
         case BUZZVM_INSTR_RET0:
            falls = 0;
            break;
         case BUZZVM_INSTR_RET1:
            need = 1;
            falls = 0;
            break;
         case BUZZVM_INSTR_PUSHNIL:
         case BUZZVM_INSTR_PUSHT:
         case BUZZVM_INSTR_PUSHF:
         case BUZZVM_INSTR_PUSHI:
         case BUZZVM_INSTR_PUSHCC:
            eff = 1;
            break;
         case BUZZVM_INSTR_PUSHS:
            if(arg >= b->nstrings) {
               ok = buzzbcode_fail(k->err, k->errsize, "pushs %u at %u: there are %u strings",
                                   arg, off, b->nstrings);
               break;
            }
            eff = 1;
            break;
         case BUZZVM_INSTR_PUSHCN:
         case BUZZVM_INSTR_PUSHL:
            /* The target was checked when the code was read */
            eff = 1;
            break;
         case BUZZVM_INSTR_CLOSURE: {
            const buzzbcode_fun_t* f = b->funs + arg;
            if(fun) {
               for(uint32_t i = 0; i < f->ncaps; ++i) {
                  if(f->caps[i] >= fun->nlocals) {
                     ok = buzzbcode_fail(k->err, k->errsize,
                                         "closure %u at %u captures slot %u, but the function has %u",
                                         arg, off, f->caps[i], fun->nlocals);
                     break;
                  }
               }
            }
            eff = 1;
            break;
         }
         case BUZZVM_INSTR_DUP:
            need = 1;
            eff = 1;
            break;
         case BUZZVM_INSTR_POP:
         case BUZZVM_INSTR_JUMPZ:
         case BUZZVM_INSTR_JUMPNZ:
            need = 1;
            eff = -1;
            if(op != BUZZVM_INSTR_POP) target = arg;
            break;
         case BUZZVM_INSTR_UNM:
         case BUZZVM_INSTR_LNOT:
         case BUZZVM_INSTR_BNOT:
         case BUZZVM_INSTR_GLOAD:
            need = 1;
            break;
         case BUZZVM_INSTR_ADD:
         case BUZZVM_INSTR_SUB:
         case BUZZVM_INSTR_MUL:
         case BUZZVM_INSTR_DIV:
         case BUZZVM_INSTR_MOD:
         case BUZZVM_INSTR_POW:
         case BUZZVM_INSTR_LAND:
         case BUZZVM_INSTR_LOR:
         case BUZZVM_INSTR_BAND:
         case BUZZVM_INSTR_BOR:
         case BUZZVM_INSTR_LSHIFT:
         case BUZZVM_INSTR_RSHIFT:
         case BUZZVM_INSTR_EQ:
         case BUZZVM_INSTR_NEQ:
         case BUZZVM_INSTR_GT:
         case BUZZVM_INSTR_GTE:
         case BUZZVM_INSTR_LT:
         case BUZZVM_INSTR_LTE:
         case BUZZVM_INSTR_TGET:
            need = 2;
            eff = -1;
            break;
         case BUZZVM_INSTR_GSTORE:
            need = 2;
            eff = -2;
            break;
         case BUZZVM_INSTR_TPUT:
            need = 3;
            eff = -3;
            break;
         case BUZZVM_INSTR_CALLC:
         case BUZZVM_INSTR_CALLS: {
            /* The argument count comes from the pushi just before, and no jump skips it */
            uint32_t prev = off - 5;
            if(off < b->code_start + 5 || !BIT_GET(k->istart, prev) || code[prev] != BUZZVM_INSTR_PUSHI ||
               BIT_GET(k->jtarget, off) || (int32_t)rd32(code + prev + 1) < 0) {
               ok = buzzbcode_fail(k->err, k->errsize,
                                   "%s at %u must come right after pushi with the number of arguments",
                                   buzzvm_instr_desc[op], off);
               break;
            }
            int32_t argc = (int32_t)rd32(code + prev + 1);
            if(argc > BUZZBCODE_MAX_STACK) {
               ok = buzzbcode_fail(k->err, k->errsize, "%s at %u with %d arguments",
                                   buzzvm_instr_desc[op], off, argc);
               break;
            }
            /* self, the closure, the arguments and their count become the return value */
            need = argc + 3;
            eff = -(argc + 2);
            break;
         }
         case BUZZVM_INSTR_LLOAD:
         case BUZZVM_INSTR_LSTORE:
         case BUZZVM_INSTR_LCELL:
            if(fun && arg >= fun->nlocals) {
               ok = buzzbcode_fail(k->err, k->errsize, "%s %u at %u: the function has %u local slots",
                                   buzzvm_instr_desc[op], arg, off, fun->nlocals);
               break;
            }
            need = op == BUZZVM_INSTR_LLOAD ? 0 : 1;
            eff = op == BUZZVM_INSTR_LLOAD ? 1 : -1;
            break;
         case BUZZVM_INSTR_JUMP:
            target = arg;
            falls = 0;
            break;
         default:
            /* Unknown instructions were refused when the code was read */
            ok = buzzbcode_fail(k->err, k->errsize, "unknown instruction %u at %u", op, off);
            break;
      }
      if(!ok) break;
      if(d < need) {
         ok = buzzbcode_fail(k->err, k->errsize, "%s at %u needs %d values on the stack, there are %d",
                             buzzvm_instr_desc[op], off, need, d);
         break;
      }
      int32_t nd = d + eff;
      if(nd > BUZZBCODE_MAX_STACK) {
         ok = buzzbcode_fail(k->err, k->errsize, "the stack holds more than %d values at %u",
                             BUZZBCODE_MAX_STACK, off);
         break;
      }
      if(nd > maxd) maxd = nd;
      if(target >= 0) ok = buzzbcode_reach(k, off, (uint32_t)target, nd);
      if(ok && falls) {
         if(next >= b->code_size)
            ok = buzzbcode_fail(k->err, k->errsize, "the code runs past its end after %u", off);
         else
            ok = buzzbcode_reach(k, off, next, nd);
      }
   }
   for(uint32_t i = 0; i < k->ntouched; ++i) k->depth[k->touched[i]] = -1;
   return ok ? maxd : -1;
}

/*
 * Checks the code part of b, with its function table. With setstack, the stack size of each
 * function is stored in the table; otherwise it must be at least what the code needs.
 */
static int buzzbcode_check(buzzbcode_t* b, int setstack, char* err, size_t errsize) {
   const uint8_t* code = b->code;
   uint32_t size = b->code_size;
   /* Strings */
   if(size < 2) return buzzbcode_fail(err, errsize, "the bytecode is too short");
   b->nstrings = rd16(code);
   uint32_t i = 2;
   for(uint32_t s = 0; s < b->nstrings; ++s) {
      const uint8_t* end = i < size ? (const uint8_t*)memchr(code + i, 0, size - i) : NULL;
      if(!end) return buzzbcode_fail(err, errsize, "string %u of %u is cut", s, b->nstrings);
      i = (uint32_t)(end - code) + 1;
   }
   if(i >= size) return buzzbcode_fail(err, errsize, "the bytecode has no code");
   b->code_start = i;
   /* Bitmaps and work lists */
   size_t nbytes = (size_t)size / 8 + 1;
   struct buzzbcode_check_s k;
   memset(&k, 0, sizeof(k));
   k.b = b;
   k.err = err;
   k.errsize = errsize;
   b->checked = (uint8_t*)calloc(nbytes, 1);
   k.istart = (uint8_t*)calloc(nbytes, 1);
   k.jtarget = (uint8_t*)calloc(nbytes, 1);
   k.analyzed = (uint8_t*)calloc(nbytes, 1);
   k.depth = (int32_t*)malloc((size_t)size * sizeof(int32_t));
   k.work = (uint32_t*)malloc((size_t)size * sizeof(uint32_t));
   k.touched = (uint32_t*)malloc((size_t)size * sizeof(uint32_t));
   int ok = b->checked && k.istart && k.jtarget && k.analyzed && k.depth && k.work && k.touched;
   if(!ok) buzzbcode_fail(err, errsize, "out of memory while checking the bytecode");
   if(ok) memset(k.depth, 0xFF, (size_t)size * sizeof(int32_t));
   /* Read the instructions in a line */
   for(uint32_t off = b->code_start; ok && off < size; ) {
      uint8_t op = code[off];
      if(op >= BUZZVM_INSTR_COUNT) {
         ok = buzzbcode_fail(err, errsize, "unknown instruction %u at %u", op, off);
         break;
      }
      if(op >= BUZZVM_INSTR_LCELL && b->version < 2) {
         ok = buzzbcode_fail(err, errsize, "%s at %u needs bytecode of version 2",
                             buzzvm_instr_desc[op], off);
         break;
      }
      uint32_t n = buzzbcode_instr_size(op);
      if((uint64_t)off + n > size) {
         ok = buzzbcode_fail(err, errsize, "the instruction %s at %u is cut", buzzvm_instr_desc[op], off);
         break;
      }
      BIT_SET(k.istart, off);
      off += n;
   }
   /* Jump targets, closures */
   for(uint32_t off = b->code_start; ok && off < size; off += buzzbcode_instr_size(code[off])) {
      uint8_t op = code[off];
      if(buzzbcode_instr_size(op) == 1) continue;
      uint32_t arg = rd32(code + off + 1);
      if(op == BUZZVM_INSTR_JUMP || op == BUZZVM_INSTR_JUMPZ || op == BUZZVM_INSTR_JUMPNZ ||
         op == BUZZVM_INSTR_PUSHCN || op == BUZZVM_INSTR_PUSHL) {
         if(arg >= size || !BIT_GET(k.istart, arg)) {
            ok = buzzbcode_fail(err, errsize, "%s at %u goes to %u, where no instruction starts",
                                buzzvm_instr_desc[op], off, arg);
            break;
         }
         if(op == BUZZVM_INSTR_PUSHCN || op == BUZZVM_INSTR_PUSHL) continue;
         BIT_SET(k.jtarget, arg);
      }
      else if(op == BUZZVM_INSTR_CLOSURE && arg >= b->nfuns) {
         ok = buzzbcode_fail(err, errsize, "closure %u at %u: there are %u functions", arg, off, b->nfuns);
         break;
      }
   }
   /* The function table */
   for(uint32_t f = 0; ok && f < b->nfuns; ++f) {
      buzzbcode_fun_t* fn = b->funs + f;
      if(fn->entry >= size || !BIT_GET(k.istart, fn->entry))
         ok = buzzbcode_fail(err, errsize, "function %u starts at %u, where no instruction starts",
                             f, fn->entry);
      else if((uint32_t)fn->nlocals < 1u + fn->ncaps + fn->nparams)
         ok = buzzbcode_fail(err, errsize, "function %u has %u local slots, fewer than self, its %u "
                             "captures and its %u parameters", f, fn->nlocals, fn->ncaps, fn->nparams);
   }
   /* Follow the code: the global code, the functions of the table, then the other closures */
   if(ok) ok = buzzbcode_follow(&k, b->code_start, NULL) >= 0;
   for(uint32_t f = 0; ok && f < b->nfuns; ++f) {
      buzzbcode_fun_t* fn = b->funs + f;
      if(BIT_GET(k.analyzed, fn->entry)) {
         ok = buzzbcode_fail(err, errsize, "two functions start at %u", fn->entry);
         break;
      }
      BIT_SET(k.analyzed, fn->entry);
      int32_t d = buzzbcode_follow(&k, fn->entry, fn);
      if(d < 0) ok = 0;
      else if(setstack) fn->maxstack = (uint16_t)d;
      else if(d > fn->maxstack)
         ok = buzzbcode_fail(err, errsize, "function %u needs a stack of %d values, the table says %u",
                             f, d, fn->maxstack);
   }
   for(uint32_t off = b->code_start; ok && off < size; off += buzzbcode_instr_size(code[off])) {
      uint8_t op = code[off];
      if(op != BUZZVM_INSTR_PUSHCN && op != BUZZVM_INSTR_PUSHL) continue;
      uint32_t arg = rd32(code + off + 1);
      if(BIT_GET(k.analyzed, arg)) continue;
      BIT_SET(k.analyzed, arg);
      ok = buzzbcode_follow(&k, arg, NULL) >= 0;
   }
   free(k.istart);
   free(k.jtarget);
   free(k.analyzed);
   free(k.depth);
   free(k.work);
   free(k.touched);
   return ok;
}

/****************************************/
/****************************************/

/*
 * Reads the header and the function table. With verify, checks the fingerprint.
 */
static int buzzbcode_header(buzzbcode_t* b, const uint8_t* bytes, uint32_t size, int verify,
                            char* err, size_t errsize) {
   memset(b, 0, sizeof(*b));
   b->version = (uint16_t)buzzbcode_version(bytes, size);
   if(b->version == 1) {
      b->fingerprint = buzzbcode_fnv1a(bytes, size);
      b->code = bytes;
      b->code_size = size;
   }
   else {
      if(size < BUZZBCODE_HEADER_SIZE) return buzzbcode_fail(err, errsize, "the header is cut");
      uint32_t version = rd16(bytes + 4);
      if(version != BUZZBCODE_VERSION)
         return buzzbcode_fail(err, errsize, "bytecode of version %u; this VM reads versions 1 and %d",
                               version, BUZZBCODE_VERSION);
      if(rd16(bytes + 6) != 0)
         return buzzbcode_fail(err, errsize, "unknown flags 0x%x in the header", rd16(bytes + 6));
      b->fingerprint = rd64(bytes + 8);
      if(verify &&
         b->fingerprint != buzzbcode_fnv1a(bytes + BUZZBCODE_FINGERPRINT_END, size - BUZZBCODE_FINGERPRINT_END))
         return buzzbcode_fail(err, errsize, "the fingerprint does not match: the bytecode is damaged");
      uint32_t nfuns = rd32(bytes + 16);
      if(nfuns > (size - BUZZBCODE_HEADER_SIZE) / 12)
         return buzzbcode_fail(err, errsize, "the function table is cut");
      b->funs = (buzzbcode_fun_t*)calloc(nfuns ? nfuns : 1, sizeof(buzzbcode_fun_t));
      if(!b->funs) return buzzbcode_fail(err, errsize, "out of memory");
      b->nfuns = nfuns;
      uint32_t p = BUZZBCODE_HEADER_SIZE;
      for(uint32_t f = 0; f < nfuns; ++f) {
         buzzbcode_fun_t* fn = b->funs + f;
         if(size - p < 12) {
            buzzbcode_free(b);
            return buzzbcode_fail(err, errsize, "the function table is cut");
         }
         fn->entry = rd32(bytes + p);
         fn->nparams = (uint16_t)rd16(bytes + p + 4);
         fn->nlocals = (uint16_t)rd16(bytes + p + 6);
         fn->maxstack = (uint16_t)rd16(bytes + p + 8);
         fn->ncaps = (uint16_t)rd16(bytes + p + 10);
         p += 12;
         if((size - p) / 2 < fn->ncaps) {
            buzzbcode_free(b);
            return buzzbcode_fail(err, errsize, "the function table is cut");
         }
         if(fn->ncaps > 0) {
            fn->caps = (uint16_t*)malloc(fn->ncaps * sizeof(uint16_t));
            if(!fn->caps) {
               buzzbcode_free(b);
               return buzzbcode_fail(err, errsize, "out of memory");
            }
            for(uint32_t c = 0; c < fn->ncaps; ++c) fn->caps[c] = (uint16_t)rd16(bytes + p + 2 * c);
            p += 2 * fn->ncaps;
         }
      }
      b->code = bytes + p;
      b->code_size = size - p;
   }
   return 1;
}

int buzzbcode_read_header(buzzbcode_t* b, const uint8_t* bytes, uint32_t size, char* err, size_t errsize) {
   return buzzbcode_header(b, bytes, size, 0, err, errsize);
}

int buzzbcode_read(buzzbcode_t* b, const uint8_t* bytes, uint32_t size, char* err, size_t errsize) {
   if(!buzzbcode_header(b, bytes, size, 1, err, errsize)) return 0;
   if(!buzzbcode_check(b, 0, err, errsize)) {
      buzzbcode_free(b);
      return 0;
   }
   return 1;
}

void buzzbcode_free(buzzbcode_t* b) {
   for(uint32_t f = 0; b->funs && f < b->nfuns; ++f) free(b->funs[f].caps);
   free(b->funs);
   free(b->checked);
   b->funs = NULL;
   b->nfuns = 0;
   b->checked = NULL;
}

/****************************************/
/****************************************/

int buzzbcode_write(const uint8_t* code, uint32_t code_size, buzzbcode_fun_t* funs, uint32_t nfuns,
                    uint8_t** out, uint32_t* out_size, char* err, size_t errsize) {
   *out = NULL;
   *out_size = 0;
   /* Compute the stack sizes and check the code */
   buzzbcode_t b;
   memset(&b, 0, sizeof(b));
   b.version = BUZZBCODE_VERSION;
   b.code = code;
   b.code_size = code_size;
   b.funs = funs;
   b.nfuns = nfuns;
   int ok = buzzbcode_check(&b, 1, err, errsize);
   free(b.checked);
   if(!ok) return 0;
   /* Write the header, the table and the code */
   uint64_t size = BUZZBCODE_HEADER_SIZE + (uint64_t)code_size;
   for(uint32_t f = 0; f < nfuns; ++f) size += 12 + 2 * (uint64_t)funs[f].ncaps;
   if(size > INT32_MAX) return buzzbcode_fail(err, errsize, "the bytecode is too large");
   uint8_t* p = (uint8_t*)malloc((size_t)size);
   if(!p) return buzzbcode_fail(err, errsize, "out of memory");
   memcpy(p, buzzbcode_magic, 4);
   wr16(p + 4, BUZZBCODE_VERSION);
   wr16(p + 6, 0);
   wr32(p + 16, nfuns);
   uint32_t q = BUZZBCODE_HEADER_SIZE;
   for(uint32_t f = 0; f < nfuns; ++f) {
      wr32(p + q, funs[f].entry);
      wr16(p + q + 4, funs[f].nparams);
      wr16(p + q + 6, funs[f].nlocals);
      wr16(p + q + 8, funs[f].maxstack);
      wr16(p + q + 10, funs[f].ncaps);
      q += 12;
      for(uint32_t c = 0; c < funs[f].ncaps; ++c, q += 2) wr16(p + q, funs[f].caps[c]);
   }
   memcpy(p + q, code, code_size);
   wr64(p + 8, buzzbcode_fnv1a(p + BUZZBCODE_FINGERPRINT_END, (size_t)size - BUZZBCODE_FINGERPRINT_END));
   *out = p;
   *out_size = (uint32_t)size;
   return 1;
}
