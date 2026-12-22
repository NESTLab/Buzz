#include "buzzc_int.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/****************************************/
/****************************************/

buzzc_t buzzc_new() {
   buzzc_t c = (buzzc_t)calloc(1, sizeof(struct buzzc_s));
   if(c) {
      c->use_env = 1;
      c->std = 2;
      c->warnings = 1;
   }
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
   c->robots = NULL;
   c->unit = 0;
   free(c->strtab);
   c->strtab = NULL;
   c->strtab_cap = 0;
   buzzc_vec_free(c->strings);
   buzzc_vec_free(c->code);
   c->nlabels = 0;
   buzzc_vec_free(c->dbgfuns);
   buzzc_vec_free(c->dbglocals);
   buzzc_vec_free(c->funs);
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
   for(uint32_t i = 0; i < (*c)->robotfiles.size; ++i) free((*c)->robotfiles.data[i]);
   buzzc_vec_free((*c)->robotfiles);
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

void buzzc_add_robot(buzzc_t c, const char* fname) {
   char* s = strdup(fname);
   if(s) buzzc_vec_push(c, c->robotfiles, s);
}

int buzzc_set_standard(buzzc_t c, int std) {
   if(std != 1 && std != 2) return 0;
   c->std = std;
   return 1;
}

int buzzc_set_target(buzzc_t c, const char* target) {
   if(strcmp(target, "buzz2") == 0) c->classic = 0;
   else if(strcmp(target, "classic") == 0) c->classic = 1;
   else return 0;
   return 1;
}

void buzzc_set_warnings(buzzc_t c, int on) {
   c->warnings = on ? 1 : 0;
}

void buzzc_set_migrate(buzzc_t c, int on) {
   c->migrate = on ? 1 : 0;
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
 * Puts the messages in reading order: by file (in the order files were read),
 * line and column. Messages without a position go last. The order is otherwise kept.
 */
struct buzzc_diag_key_s {
   uint32_t file, line, col, idx;
};

static int buzzc_diag_cmp(const void* a, const void* b) {
   const struct buzzc_diag_key_s* x = (const struct buzzc_diag_key_s*)a;
   const struct buzzc_diag_key_s* y = (const struct buzzc_diag_key_s*)b;
   if(x->file != y->file) return x->file < y->file ? -1 : 1;
   if(x->line != y->line) return x->line < y->line ? -1 : 1;
   if(x->col != y->col) return x->col < y->col ? -1 : 1;
   return x->idx < y->idx ? -1 : (x->idx > y->idx);
}

static void buzzc_sort_diags(buzzc_t c) {
   uint32_t n = c->diags.size;
   if(n < 2) return;
   struct buzzc_diag_key_s* keys = (struct buzzc_diag_key_s*)malloc(n * sizeof(*keys));
   struct buzzc_diag_s* sorted = (struct buzzc_diag_s*)malloc(n * sizeof(*sorted));
   if(keys && sorted) {
      for(uint32_t i = 0; i < n; ++i) {
         struct buzzc_diag_s* d = &c->diags.data[i];
         keys[i].file = UINT32_MAX;
         keys[i].line = keys[i].col = 0;
         keys[i].idx = i;
         if(d->file && d->line > 0) {
            for(uint32_t f = 0; f < c->files.size; ++f) {
               if(c->files.data[f].path == d->file) {
                  keys[i].file = f;
                  break;
               }
            }
            keys[i].line = d->line;
            keys[i].col = d->col;
         }
      }
      qsort(keys, n, sizeof(*keys), buzzc_diag_cmp);
      for(uint32_t i = 0; i < n; ++i) sorted[i] = c->diags.data[keys[i].idx];
      memcpy(c->diags.data, sorted, n * sizeof(*sorted));
   }
   free(keys);
   free(sorted);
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
   /* --migrate reads Buzz 1 scripts and reports only what changes meaning */
   int std = c->std, warnings = c->warnings;
   if(c->migrate) {
      c->std = 1;
      c->warnings = 0;
   }
   buzzc_node_t script = buzzc_parse(c, 0);
   if(c->nerrors == 0) buzzc_robots_load(c);
   if(c->nerrors == 0) buzzc_resolve(c, script);
   if(c->nerrors == 0) buzzc_check_globals(c);
   c->std = std;
   c->warnings = warnings;
   if(c->nerrors == 0) buzzc_generate(c, script);
   if(c->nerrors == 0) buzzc_assemble(c);
   buzzc_sort_diags(c);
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
