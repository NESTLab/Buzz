#include "buzzasm.h"
#include "buzzdebug.h"
#include "buzzbcode.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <inttypes.h>

/****************************************/
/****************************************/

/*
 * Resizes the bytecode buffer if necessary
 */
#define bcode_resize(INC)                       \
   if((*size) + (INC) >= bcode_max_size) {      \
      bcode_max_size += INC;                    \
      *buf = realloc(*buf, bcode_max_size);     \
   }                                            \

/*
 * Adds an instruction to the bytecode buffer
 */
#define bcode_add_instr(OPCODE)                 \
   bcode_resize(1);                             \
   (*buf)[*size] = (OPCODE);                    \
   ++(*size);

/*
 * Adds an argument to the bytecode buffer
 * @param T The type of the argument (uint32_t or float)
 * @param CONFUN The function call to convert a string into T
 */
#define bcode_add_arg(T, CONVFUN)                                       \
   bcode_resize(sizeof(T))                                              \
   if(argstr == 0 || *argstr == 0) {                                    \
      fprintf(stderr, "ERROR: %s:%zu missing argument\n", fname, lineno); \
      return 2;                                                         \
   }                                                                    \
   char* endptr;                                                        \
   T arg = CONVFUN;                                                     \
   if((arg == 0) && (argstr == endptr)) {                               \
      char* label = strdup(argstr);                                     \
      int32_t pos = *size;                                              \
      buzzdict_set(labsubs, &pos, &label);                              \
   }                                                                    \
   memcpy((*buf) + (*size), (uint8_t*)(&arg), sizeof(T));               \
   (*size) += sizeof(T);

/*
 * Adds an integer argument to the bytecode buffer
 */
#define bcode_add_arg_i() bcode_add_arg(int32_t, strtoul(argstr, &endptr, 10))

/*
 * Adds a float argument to the bytecode buffer
 */
#define bcode_add_arg_f() bcode_add_arg(float, strtof(argstr, &endptr))

/*
 * Adds a label argument to the bytecode buffer
 */
#define bcode_add_arg_l()                                               \
   bcode_resize(sizeof(int32_t));                                       \
   if(argstr == 0 || *argstr == 0) {                                    \
      fprintf(stderr, "ERROR: %s:%zu missing argument\n", fname, lineno); \
      return 2;                                                         \
   }                                                                    \
   char* label = strdup(argstr);                                        \
   int32_t pos = *size;                                                 \
   buzzdict_set(labsubs, &pos, &label);                                 \
   (*size) += sizeof(int32_t);

/****************************************/
/****************************************/

/*
 * Prints a warning if an argument is passed for an opcode that doesn't want one
 */
#define assert_noarg() if(argstr != 0 && *argstr != 0) fprintf(stderr, "WARNING: %s:%zu ignored argument \"%s\"\n", fname, lineno, argstr);

/*
 * Check whether the opcode matches the string label, and if so add stuff to the bytecode
 */
#define noarg_instr(OP) if(strcmp(instr, buzzvm_instr_desc[OP]) == 0) { bcode_add_instr(OP); assert_noarg(); continue; }
#define i_arg_instr(OP) if(strcmp(instr, buzzvm_instr_desc[OP]) == 0) { bcode_add_instr(OP); bcode_add_arg_i(); continue; }
#define f_arg_instr(OP) if(strcmp(instr, buzzvm_instr_desc[OP]) == 0) { bcode_add_instr(OP); bcode_add_arg_f(); continue; }
#define l_arg_instr(OP) if(strcmp(instr, buzzvm_instr_desc[OP]) == 0) { bcode_add_instr(OP); bcode_add_arg_l(); continue; }

/****************************************/
/****************************************/

/* The entries of a dictionary are freed by its destroy function: key, data and string */
void strkeydstryf(const void* key, void* data, void* params) {
   free(*(char**)key);
   free((void*)key);
   free(data);
}

void strdatadstryf(const void* key, void* data, void* params) {
   free(*(char**)data);
   free((void*)key);
   free(data);
}

/****************************************/
/****************************************/

void buzz_asm_quote(FILE* f, const char* s, size_t len) {
   fputc('"', f);
   for(size_t i = 0; i < len; ++i) {
      unsigned char ch = (unsigned char)s[i];
      if(ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
      else if(ch == '\n') fputs("\\n", f);
      else if(ch == '\t') fputs("\\t", f);
      else if(ch == '\r') fputs("\\r", f);
      else if(ch < 32 || ch == 127) fprintf(f, "\\x%02x", ch);
      else fputc(ch, f);
   }
   fputc('"', f);
}

/*
 * Reads a string written by buzz_asm_quote(); s points after the opening quote.
 * The result replaces s. Returns 0 if the string is malformed.
 */
static int buzz_asm_unquote(char* s) {
   char* d = s;
   while(*s && *s != '"') {
      if(*s != '\\') { *d++ = *s++; continue; }
      ++s;
      switch(*s) {
         case 'n':  *d++ = '\n'; ++s; break;
         case 't':  *d++ = '\t'; ++s; break;
         case 'r':  *d++ = '\r'; ++s; break;
         case '\\': *d++ = '\\'; ++s; break;
         case '"':  *d++ = '"';  ++s; break;
         case 'x': {
            if(!isxdigit((unsigned char)s[1]) || !isxdigit((unsigned char)s[2])) return 0;
            char hex[3] = { s[1], s[2], 0 };
            char ch = (char)strtol(hex, NULL, 16);
            if(ch == 0) return 0;
            *d++ = ch;
            s += 3;
            break;
         }
         default:
            return 0;
      }
   }
   if(*s != '"') return 0;
   *d = 0;
   return 1;
}

/*
 * Reads the debug information after '|': line,column,file name
 */
static void buzz_asm_debuginfo(buzzdebug_t dbg, char* debuginfo, uint32_t offset) {
   if(!debuginfo || !*debuginfo) return;
   char* line = strsep(&debuginfo, ",");
   char* col = strsep(&debuginfo, ",");
   /* The file name is the rest of the line, commas included */
   char* srcfname = debuginfo;
   if(!srcfname || !*srcfname) return;
   size_t l = strlen(srcfname);
   if(l > 0 && srcfname[l-1] == '\n') srcfname[l-1] = 0;
   buzzdebug_info_set(dbg, offset,
                      line ? strtol(line, NULL, 10) : 0,
                      col ? strtol(col, NULL, 10) : 0,
                      srcfname);
}

/*
 * A debug directive: .function name @entry @end, or .local name slot @from @to
 */
struct buzz_asm_directive_s {
   int local;
   char* name;
   uint32_t slot;
   char* lab1;
   char* lab2;
};

static void buzz_asm_directive_destroy(uint32_t pos, void* data, void* params) {
   struct buzz_asm_directive_s* d = (struct buzz_asm_directive_s*)data;
   free(d->name);
   free(d->lab1);
   free(d->lab2);
}

/*
 * A function of the function table: .fun @entry parameters slots [capture slots...]
 */
struct buzz_asm_fun_s {
   char* lab;
   buzzbcode_fun_t fun;
};

static void buzz_asm_fun_destroy(uint32_t pos, void* data, void* params) {
   struct buzz_asm_fun_s* f = (struct buzz_asm_fun_s*)data;
   free(f->lab);
   free(f->fun.caps);
}

/* Reads a number of at most 'max' into *v; returns 0 if it is not one */
static int buzz_asm_number(const char* str, uint32_t max, uint32_t* v) {
   if(!str || !isdigit((unsigned char)*str)) return 0;
   char* end;
   unsigned long n = strtoul(str, &end, 10);
   if(*end || n > max) return 0;
   *v = (uint32_t)n;
   return 1;
}

struct buzz_asm_info_s {
   const char* fname;
   uint8_t* buf;
   uint32_t size;
   buzzdict_t labpos;
   int retval;
};

void buzz_asm_labsub(const void* key, void* data, void* params) {
   /* Get compilation state */
   struct buzz_asm_info_s* state = (struct buzz_asm_info_s*)params;
   /* Error found? Don't continue */
   if(state->retval != 0) return;
   /* Get sub position and label */
   int32_t subpos = *(const int32_t*)key;
   char* sublab = *(char**)data;
   /* Look for the sub label in the list of labels */
   const int32_t* labpos = buzzdict_get(state->labpos, &sublab, int32_t);
   if(!labpos) {
      /* Label not found, error */
      fprintf(stderr, "ERROR: %s: unknown label \"%s\"\n", state->fname, sublab);
      state->retval = 2;
   }
   else if((*labpos) >= state->size) {
      /* Label beyond bytecode size, error */
      fprintf(stderr, "ERROR: %s: label \"%s\" at %d is beyond the bytecode size %u\n", state->fname, sublab, (*labpos), state->size);
      state->retval = 2;
   }
   else {
      /* Put the label value at its bytecode position */
      memcpy(state->buf + subpos, labpos, sizeof(int32_t));
   }
}

/****************************************/
/****************************************/

int buzz_asm(const char* fname,
             uint8_t** buf,
             uint32_t* size,
             buzzdebug_t* dbg) {
   /* Make new label position dictionary */
   buzzdict_t labpos = buzzdict_new(100,
                                    sizeof(char*),
                                    sizeof(int32_t),
                                    buzzdict_strkeyhash,
                                    buzzdict_strkeycmp,
                                    strkeydstryf);
   /* Make new label substitution dictionary */
   buzzdict_t labsubs = buzzdict_new(100,
                                     sizeof(int32_t),
                                     sizeof(char*),
                                     buzzdict_int32keyhash,
                                     buzzdict_int32keycmp,
                                     strdatadstryf);
   /* Debug directives, resolved with the labels */
   buzzdarray_t directives = buzzdarray_new(10,
                                            sizeof(struct buzz_asm_directive_s),
                                            buzz_asm_directive_destroy);
   /* Bytecode version, and function table */
   int version = 1;
   buzzdarray_t funs = buzzdarray_new(10,
                                      sizeof(struct buzz_asm_fun_s),
                                      buzz_asm_fun_destroy);
   /* Make new debug data structure */
   *dbg = buzzdebug_new();
   /* Open file */
   FILE* fd = fopen(fname, "r");
   if(!fd) {
      perror(fname);
      return 1;
   }
   /* Create initial bytecode buffer */
   *buf = malloc(256);
   size_t bcode_max_size = 256;
   *size = 0;
   /*
    * Perform first pass - compilation and label collection
    */
   /* Read each line */
   ssize_t read;
   char* rawline = 0;
   char* trimline = 0;
   size_t len = 0;
   size_t lineno = 0;
   while((read = getline(&rawline, &len, fd)) != -1) {
      /* Increase line count */
      ++lineno;
      /* Trim leading space */
      trimline = rawline;
      while(isspace(*trimline)) ++trimline;
      /* Skip empty lines and comment lines */
      if(*trimline == 0 || *trimline == '#') continue;
      /* Is the line a string? 'raw text (old format) or "quoted text" */
      if(*trimline == '\'' || *trimline == '"') {
         char quote = *trimline;
         ++trimline;
         size_t tl = strlen(trimline);
         if(tl > 0 && trimline[tl-1] == '\n') trimline[tl-1] = 0;
         if(quote == '"' && !buzz_asm_unquote(trimline)) {
            fprintf(stderr, "ERROR: %s:%zu malformed string\n", fname, lineno);
            return 2;
         }
         size_t l = strlen(trimline) + 1;
         bcode_resize(l);
         strcpy((char*)(*buf + *size), trimline);
         *size += l;
         continue;
      }
      /* Trim trailing space */
      char* endc = trimline + strlen(trimline) - 1;
      while(endc > trimline && isspace(*endc)) --endc;
      *(endc + 1) = 0;
      /* Is the line a string count marker? */
      if(*trimline == '!') {
         ++trimline;
         uint16_t n = strtol(trimline, NULL, 10);
         bcode_resize(sizeof(uint16_t));
         memcpy((*buf) + (*size), &n, sizeof(uint16_t)); \
         *size += sizeof(uint16_t);
         continue;
      }      
      /* Is the line a debug directive? */
      if(*trimline == '.') {
         struct buzz_asm_directive_s d = { 0, NULL, 0, NULL, NULL };
         char* rest = trimline + 1;
         char* kind = strsep(&rest, " \t");
         if(strcmp(kind, "version") == 0) {
            uint32_t v;
            if(!buzz_asm_number(strsep(&rest, " \t"), 1000, &v) || (v != 1 && v != BUZZBCODE_VERSION)) {
               fprintf(stderr, "ERROR: %s:%zu the bytecode version must be 1 or %d\n", fname, lineno,
                       BUZZBCODE_VERSION);
               return 2;
            }
            version = (int)v;
            continue;
         }
         if(strcmp(kind, "fun") == 0) {
            struct buzz_asm_fun_s f;
            memset(&f, 0, sizeof(f));
            char* lab = strsep(&rest, " \t");
            uint32_t np, nl;
            if(!lab || *lab != '@' ||
               !buzz_asm_number(strsep(&rest, " \t"), UINT16_MAX, &np) ||
               !buzz_asm_number(strsep(&rest, " \t"), UINT16_MAX, &nl)) {
               fprintf(stderr, "ERROR: %s:%zu expected .fun @entry parameters slots [captures...]\n",
                       fname, lineno);
               return 2;
            }
            f.lab = strdup(lab);
            f.fun.nparams = (uint16_t)np;
            f.fun.nlocals = (uint16_t)nl;
            for(char* cap; (cap = strsep(&rest, " \t")) != NULL; ) {
               if(!*cap) continue;
               uint32_t slot;
               if(!buzz_asm_number(cap, UINT16_MAX, &slot) || f.fun.ncaps == UINT16_MAX) {
                  fprintf(stderr, "ERROR: %s:%zu bad capture slot \"%s\"\n", fname, lineno, cap);
                  free(f.lab);
                  free(f.fun.caps);
                  return 2;
               }
               f.fun.caps = (uint16_t*)realloc(f.fun.caps, (f.fun.ncaps + 1) * sizeof(uint16_t));
               f.fun.caps[f.fun.ncaps++] = (uint16_t)slot;
            }
            buzzdarray_push(funs, &f);
            continue;
         }
         if(strcmp(kind, "function") == 0) {
            d.local = 0;
         }
         else if(strcmp(kind, "local") == 0) {
            d.local = 1;
         }
         else {
            fprintf(stderr, "ERROR: %s:%zu unknown directive \".%s\"\n", fname, lineno, kind);
            return 2;
         }
         char* name = strsep(&rest, " \t");
         char* slot = d.local ? strsep(&rest, " \t") : "0";
         char* lab1 = strsep(&rest, " \t");
         char* lab2 = strsep(&rest, " \t");
         if(!name || !slot || !lab1 || !lab2 || !*name || !*lab1 || !*lab2) {
            fprintf(stderr, "ERROR: %s:%zu incomplete directive\n", fname, lineno);
            return 2;
         }
         d.name = strdup(name);
         d.slot = strtoul(slot, NULL, 10);
         d.lab1 = strdup(lab1);
         d.lab2 = strdup(lab2);
         buzzdarray_push(directives, &d);
         continue;
      }
      /* Is the line a label? */
      if(*trimline == '@') {
         /* Parse label and debug info */
         char* labelinfo = strsep(&trimline, "|\n");
         char* debuginfo = strsep(&trimline, "\n");
         /* Add debug information, if any */
         buzz_asm_debuginfo(*dbg, debuginfo, *size);
         /* Remove trailing space from label info */
         endc = labelinfo + strlen(labelinfo) - 1;
         while(endc > labelinfo && isspace(*endc)) --endc;
         *(endc + 1) = 0;
         /* Copy label information for storage */
         char* label = strdup(labelinfo);
         buzzdict_set(labpos, &label, size);
         continue;
      }
      /* Fetch the instruction */
      char* instrinfo = strsep(&trimline, "|\n");
      char* debuginfo = strsep(&trimline, "\n");
      char* instr = strsep(&instrinfo, " \n\t");
      char* argstr = strsep(&instrinfo, " \n\t");
      /* Add debug information, if any */
      buzz_asm_debuginfo(*dbg, debuginfo, *size);
      /* Interpret the instruction */
      noarg_instr(BUZZVM_INSTR_NOP);
      noarg_instr(BUZZVM_INSTR_DONE);
      noarg_instr(BUZZVM_INSTR_PUSHNIL);
      noarg_instr(BUZZVM_INSTR_DUP);
      noarg_instr(BUZZVM_INSTR_POP);
      noarg_instr(BUZZVM_INSTR_RET0);
      noarg_instr(BUZZVM_INSTR_RET1);
      noarg_instr(BUZZVM_INSTR_ADD);
      noarg_instr(BUZZVM_INSTR_SUB);
      noarg_instr(BUZZVM_INSTR_MUL);
      noarg_instr(BUZZVM_INSTR_DIV);
      noarg_instr(BUZZVM_INSTR_MOD);
      noarg_instr(BUZZVM_INSTR_POW);
      noarg_instr(BUZZVM_INSTR_UNM);
      noarg_instr(BUZZVM_INSTR_LAND);
      noarg_instr(BUZZVM_INSTR_LOR);
      noarg_instr(BUZZVM_INSTR_LNOT);
      noarg_instr(BUZZVM_INSTR_BAND);
      noarg_instr(BUZZVM_INSTR_BOR);
      noarg_instr(BUZZVM_INSTR_BNOT);
      noarg_instr(BUZZVM_INSTR_LSHIFT);
      noarg_instr(BUZZVM_INSTR_RSHIFT);
      noarg_instr(BUZZVM_INSTR_EQ);
      noarg_instr(BUZZVM_INSTR_NEQ);
      noarg_instr(BUZZVM_INSTR_GT);
      noarg_instr(BUZZVM_INSTR_GTE);
      noarg_instr(BUZZVM_INSTR_LT);
      noarg_instr(BUZZVM_INSTR_LTE);
      noarg_instr(BUZZVM_INSTR_GLOAD);
      noarg_instr(BUZZVM_INSTR_GSTORE);
      noarg_instr(BUZZVM_INSTR_PUSHT);
      noarg_instr(BUZZVM_INSTR_TPUT);
      noarg_instr(BUZZVM_INSTR_TGET);
      noarg_instr(BUZZVM_INSTR_CALLC);
      noarg_instr(BUZZVM_INSTR_CALLS);
      f_arg_instr(BUZZVM_INSTR_PUSHF);
      i_arg_instr(BUZZVM_INSTR_PUSHI);
      i_arg_instr(BUZZVM_INSTR_PUSHS);
      i_arg_instr(BUZZVM_INSTR_PUSHCN);
      i_arg_instr(BUZZVM_INSTR_PUSHCC);
      i_arg_instr(BUZZVM_INSTR_PUSHL);
      i_arg_instr(BUZZVM_INSTR_LLOAD);
      i_arg_instr(BUZZVM_INSTR_LSTORE);
      i_arg_instr(BUZZVM_INSTR_LREMOVE);
      l_arg_instr(BUZZVM_INSTR_JUMP);
      l_arg_instr(BUZZVM_INSTR_JUMPZ);
      l_arg_instr(BUZZVM_INSTR_JUMPNZ);
      i_arg_instr(BUZZVM_INSTR_LCELL);
      i_arg_instr(BUZZVM_INSTR_CLOSURE);
      /* No match, error */
      fprintf(stderr, "ERROR: %s:%zu unknown instruction \"%s\"\n", fname, lineno, instr);
      return 2;
   }
   /* Close file */
   fclose(fd);
   /*
    * Perform second pass: label substitution
    */
   /* Go through the substitutions */
   struct buzz_asm_info_s state = {
      .fname = fname,
      .buf = *buf,
      .size = *size,
      .labpos = labpos,
      .retval = 0
   };
   buzzdict_foreach(labsubs, buzz_asm_labsub, &state);
   /* Resolve the labels of the debug directives */
   for(uint32_t i = 0; i < buzzdarray_size(directives) && state.retval == 0; ++i) {
      const struct buzz_asm_directive_s* d = &buzzdarray_get(directives, i, struct buzz_asm_directive_s);
      const int32_t* p1 = buzzdict_get(labpos, &d->lab1, int32_t);
      const int32_t* p2 = buzzdict_get(labpos, &d->lab2, int32_t);
      if(!p1 || !p2) {
         fprintf(stderr, "ERROR: %s: unknown label \"%s\"\n", fname, p1 ? d->lab2 : d->lab1);
         state.retval = 2;
      }
      else if(d->local) buzzdebug_local_add(*dbg, d->name, d->slot, *p1, *p2);
      else buzzdebug_function_add(*dbg, d->name, *p1, *p2);
   }
   buzzdarray_destroy(&directives);
   /* Version 2: header and function table */
   if(version == 2 && state.retval == 0) {
      uint32_t n = buzzdarray_size(funs);
      buzzbcode_fun_t* table = (buzzbcode_fun_t*)calloc(n + 1, sizeof(buzzbcode_fun_t));
      for(uint32_t i = 0; i < n && state.retval == 0; ++i) {
         const struct buzz_asm_fun_s* f = &buzzdarray_get(funs, i, struct buzz_asm_fun_s);
         const int32_t* p = buzzdict_get(labpos, &f->lab, int32_t);
         if(!p) {
            fprintf(stderr, "ERROR: %s: unknown label \"%s\"\n", fname, f->lab);
            state.retval = 2;
            break;
         }
         table[i] = f->fun;
         table[i].entry = (uint32_t)*p;
      }
      uint8_t* out;
      uint32_t outsize;
      char err[256];
      if(state.retval == 0) {
         if(buzzbcode_write(*buf, *size, table, n, &out, &outsize, err, sizeof(err))) {
            free(*buf);
            *buf = out;
            *size = outsize;
         }
         else {
            fprintf(stderr, "ERROR: %s: %s\n", fname, err);
            state.retval = 2;
         }
      }
      free(table);
   }
   else if(buzzdarray_size(funs) > 0 && state.retval == 0) {
      fprintf(stderr, "ERROR: %s: .fun needs .version %d\n", fname, BUZZBCODE_VERSION);
      state.retval = 2;
   }
   buzzdarray_destroy(&funs);
   (*dbg)->fingerprint = buzzdebug_fingerprint_bcode(*buf, *size);
   /* Cleanup */
   free(rawline);
   buzzdict_destroy(&labpos);
   buzzdict_destroy(&labsubs);
   return state.retval;
}

/****************************************/
/****************************************/

#define write_arg(T, FMT)                                               \
   if(i + sizeof(T) >= size) {                                          \
      fprintf(stderr, "ERROR: %s: not enough bytes in bytecode for argument of %s at %" PRIu32 "\n", fname, buzzvm_instr_desc[op], i); \
      fclose(fd);                                                       \
      return 2;                                                         \
   }                                                                    \
   fprintf(fd, " " FMT, (*(T*)(buf+i+1)));                              \
   if(buzzdebug_info_exists_offset(dbg, &i)) {                          \
      fprintf(fd, "\t|%" PRIu64 ",%" PRIu64 ",%s",                                    \
              (*buzzdebug_info_get_fromoffset(dbg, &i))->line,          \
              (*buzzdebug_info_get_fromoffset(dbg, &i))->col,           \
              (*buzzdebug_info_get_fromoffset(dbg, &i))->fname);        \
   }                                                                    \
   i += sizeof(T);

int buzz_deasm(const uint8_t* buf,
               uint32_t size,
               buzzdebug_t dbg,
               const char* fname) {
   /* Open file */
   FILE* fd = fopen(fname, "w");
   if(!fd) {
      perror(fname);
      return 1;
   }
   /*
    * Phase 0: the header of version 2
    */
   if(buzzbcode_version(buf, size) == 2) {
      buzzbcode_t b;
      char err[256];
      if(!buzzbcode_read_header(&b, buf, size, err, sizeof(err))) {
         fprintf(stderr, "ERROR: %s: %s\n", fname, err);
         fclose(fd);
         return 2;
      }
      fprintf(fd, ".version %u\n# fingerprint %016" PRIx64 "\n", b.version, b.fingerprint);
      for(uint32_t f = 0; f < b.nfuns; ++f) {
         fprintf(fd, ".fun %u %u %u", b.funs[f].entry, b.funs[f].nparams, b.funs[f].nlocals);
         for(uint32_t c = 0; c < b.funs[f].ncaps; ++c) fprintf(fd, " %u", b.funs[f].caps[c]);
         fprintf(fd, "\t# function %u, stack %u\n", f, b.funs[f].maxstack);
      }
      buf = b.code;
      size = b.code_size;
      buzzbcode_free(&b);
   }
   /*
    * Phase 1: fetch the strings
    */
   /* Fetch and print the string count */
   uint16_t count;
   memcpy(&count, buf, sizeof(uint16_t));
   fprintf(fd, "!%u\n", count);
   /* Go through the strings and print them */
   uint32_t i = sizeof(uint16_t);
   long int c = 0;
   for(; (c < count) && (i < size); ++c) {
      /* Print string */
      buzz_asm_quote(fd, (const char*)buf + i, strnlen((const char*)buf + i, size - i));
      fprintf(fd, "\n");
      /* Advance to first character of next string */
      while(*(buf + i) != 0) ++i;
      ++i;
   }
   if(c < count) {
      fprintf(stderr, "ERROR: %s: scanning string went up to end of file (%ld still to parse)\n", fname, (count - c));
      fclose(fd);
      return 2;
   }
   /*
    * Phase 2: deassemble the opcodes
    */
   /* Calculate max opcode */
   uint32_t maxop = BUZZVM_INSTR_COUNT;
   /* Go through the bytecode */
   for(; i < size; ++i) {
      /* Fetch instruction */
      uint8_t op = buf[i];
      /* Check that it's in the allowed range */
      if(op >= maxop) {
         fprintf(stderr, "ERROR: %s: unknown opcode %u at %u\n", fname, op, i);
         fclose(fd);
         return 2;
      }
      /* Write the op description */
      fprintf(fd, "%u:\t%s", i, buzzvm_instr_desc[op]);
      /* Does the opcode have an argument? */
      if(op == BUZZVM_INSTR_PUSHF) {
         /* Float argument */
         write_arg(float, "%f");
      }
      else if(op > BUZZVM_INSTR_PUSHF) {
         /* Integer argument */
         write_arg(int32_t, "%" PRId32);
      }
      else {
         if(buzzdebug_info_exists_offset(dbg, &i)) {
            fprintf(fd, "\t|%" PRIu64 ",%" PRIu64 ",%s",
                    (*buzzdebug_info_get_fromoffset(dbg, &i))->line,
                    (*buzzdebug_info_get_fromoffset(dbg, &i))->col,
                    (*buzzdebug_info_get_fromoffset(dbg, &i))->fname);
         }
      }
      /* Newline */
      fprintf(fd, "\n");
   }
   /* Close file */
   fclose(fd);
   return 0;
}

/****************************************/
/****************************************/

int buzz_instruction_deasm(const uint8_t* bcode,
                           uint32_t off,
                           char** buf) {
   /* Fetch instruction */
   uint8_t op = bcode[off];
   /* Check that it's in the allowed range */
   if(op >= BUZZVM_INSTR_COUNT) return 0;
   /* Does the opcode have an argument? */
   if(op == BUZZVM_INSTR_PUSHF) {
      /* Float argument */
      asprintf(buf, "%s %f",
               buzzvm_instr_desc[op],
               *(float*)(bcode+off+1));
   }
   else if(op > BUZZVM_INSTR_PUSHF) {
      /* Integer argument */
      asprintf(buf, "%s %d",
               buzzvm_instr_desc[op],
               *(int32_t*)(bcode+off+1));
   }
   else {
      /* No argument */
      asprintf(buf, "%s", buzzvm_instr_desc[op]);
   }
   /* All OK */
   return 1;
}

/****************************************/
/****************************************/
