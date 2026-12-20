#include "buzzc_int.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/****************************************/
/****************************************/

buzzc_t buzzc_new() {
   buzzc_t c = (buzzc_t)calloc(1, sizeof(struct buzzc_s));
   if(c) c->use_env = 1;
   return c;
}

/*
 * Releases the state of the last compilation.
 */
static void buzzc_reset(buzzc_t c) {
   buzzc_arena_free(&c->arena);
   buzzc_vec_free(c->files);
   buzzc_vec_free(c->diags);
   c->nerrors = 0;
   c->stop = 0;
   free(c->strtab);
   c->strtab = NULL;
   c->strtab_cap = 0;
   buzzc_vec_free(c->strings);
   buzzc_vec_free(c->code);
   c->nlabels = 0;
   buzzc_vec_free(c->dbgfuns);
   buzzc_vec_free(c->dbglocals);
   c->ok = 0;
   free(c->bcode);
   c->bcode = NULL;
   c->bcode_size = 0;
   if(c->dbg) buzzdebug_destroy(&c->dbg);
   c->dbg = NULL;
}

void buzzc_destroy(buzzc_t* c) {
   if(!*c) return;
   buzzc_reset(*c);
   for(uint32_t i = 0; i < (*c)->incdirs.size; ++i) free((*c)->incdirs.data[i]);
   buzzc_vec_free((*c)->incdirs);
   for(uint32_t i = 0; i < (*c)->prestrings.size; ++i) free((*c)->prestrings.data[i]);
   buzzc_vec_free((*c)->prestrings);
   free(*c);
   *c = NULL;
}

void buzzc_add_include_dir(buzzc_t c, const char* dir) {
   char* d = strdup(dir);
   if(d) buzzc_vec_push(c, c->incdirs, d);
}

void buzzc_use_env_include_path(buzzc_t c, int use) {
   c->use_env = use;
}

void buzzc_add_string(buzzc_t c, const char* str) {
   char* s = strdup(str);
   if(s) buzzc_vec_push(c, c->prestrings, s);
}

/****************************************/
/****************************************/

/*
 * After memory ran out: drops everything but the message.
 */
static int buzzc_out_of_memory(buzzc_t c) {
   static const struct buzzc_diag_s d = {
      .severity = BUZZC_ERROR, .file = NULL, .line = 0, .col = 0, .message = "out of memory"
   };
   c->oom = NULL;
   buzzc_reset(c);
   c->diags.data = (struct buzzc_diag_s*)malloc(sizeof(d));
   if(c->diags.data) {
      c->diags.data[0] = d;
      c->diags.size = c->diags.cap = 1;
   }
   c->nerrors = 1;
   return 0;
}

/*
 * Runs the passes on the script, which is file 0.
 */
static int buzzc_run(buzzc_t c) {
   jmp_buf oom;
   c->oom = &oom;
   if(setjmp(oom)) return buzzc_out_of_memory(c);
   for(uint32_t i = 0; i < c->prestrings.size; ++i)
      buzzc_string_id(c, c->prestrings.data[i], (uint32_t)strlen(c->prestrings.data[i]));
   buzzc_node_t script = buzzc_parse(c, 0);
   if(c->nerrors == 0) buzzc_resolve(c, script);
   if(c->nerrors == 0) buzzc_generate(c, script);
   if(c->nerrors == 0) buzzc_assemble(c);
   c->ok = (c->nerrors == 0);
   if(!c->ok) {
      free(c->bcode);
      c->bcode = NULL;
      c->bcode_size = 0;
      if(c->dbg) buzzdebug_destroy(&c->dbg);
      c->dbg = NULL;
   }
   c->oom = NULL;
   return c->ok;
}

int buzzc_compile_file(buzzc_t c, const char* fname) {
   buzzc_reset(c);
   jmp_buf oom;
   c->oom = &oom;
   if(setjmp(oom)) return buzzc_out_of_memory(c);
   if(buzzc_file_load(c, fname) == BUZZC_NOFILE) {
      buzzc_error(c, buzzc_nopos, "can't read '%s': %s", fname, strerror(errno));
      c->oom = NULL;
      return 0;
   }
   c->oom = NULL;
   return buzzc_run(c);
}

int buzzc_compile_string(buzzc_t c, const char* name, const char* text) {
   buzzc_reset(c);
   jmp_buf oom;
   c->oom = &oom;
   if(setjmp(oom)) return buzzc_out_of_memory(c);
   buzzc_file_add(c, name, text, strlen(text));
   c->oom = NULL;
   return buzzc_run(c);
}

/****************************************/
/****************************************/

uint32_t buzzc_diag_count(buzzc_t c) {
   return c->diags.size;
}

buzzc_diag_t buzzc_diag_get(buzzc_t c, uint32_t i) {
   return i < c->diags.size ? &c->diags.data[i] : NULL;
}

uint32_t buzzc_error_count(buzzc_t c) {
   return c->nerrors;
}

const uint8_t* buzzc_bcode(buzzc_t c, uint32_t* size) {
   if(size) *size = c->ok ? c->bcode_size : 0;
   return c->ok ? c->bcode : NULL;
}

buzzdebug_t buzzc_debug(buzzc_t c) {
   return c->ok ? c->dbg : NULL;
}

int buzzc_write_bcode(buzzc_t c, const char* fname) {
   if(!c->ok) { errno = EINVAL; return 0; }
   FILE* f = fopen(fname, "wb");
   if(!f) return 0;
   size_t n = fwrite(c->bcode, 1, c->bcode_size, f);
   int err = (n != c->bcode_size) || ferror(f);
   if(fclose(f) != 0) err = 1;
   return !err;
}

int buzzc_write_debug(buzzc_t c, const char* fname) {
   if(!c->ok) { errno = EINVAL; return 0; }
   return buzzdebug_tofile(fname, c->dbg) == 0;
}

int buzzc_write_asm(buzzc_t c, FILE* f) {
   if(!c->ok) return 0;
   return buzzc_asm_write(c, f);
}
