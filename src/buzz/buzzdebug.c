#include "buzzdebug.h"
#include "buzzbcode.h"
#include "buzzasm.h"
#include "buzzvm_int.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

/****************************************/
/****************************************/

buzzdebug_entry_t buzzdebug_entry_new(uint64_t l,
                                      uint64_t c,
                                      const char* fn) {
   buzzdebug_entry_t x = malloc(sizeof(struct buzzdebug_entry_s));
   x->line = l;
   x->col = c;
   x->fname = fn;
   return x;
}

void buzzdebug_off2script_destroyf(const void* key, void* data, void* params) {
   free((void*)key);
   free(*(buzzdebug_entry_t*)data);
   free(data);
}

void buzzdebug_script2off_destroyf(const void* key, void* data, void* params) {
   free(*(buzzdebug_entry_t*)key);
   free((void*)key);
   free(data);
}

uint32_t buzzdebug_entryhash(const void* key) {
   buzzdebug_entry_t x = *(const buzzdebug_entry_t*)key;
   char* str;
   uint32_t h;
   asprintf(&str, "%s:%" PRIu64 ":%" PRIu64, x->fname, x->line, x->col);
   h = buzzdict_strkeyhash(&str);
   free(str);
   return h;
}

int buzzdebug_entrycmp(const void* a, const void* b) {
   buzzdebug_entry_t x = *(const buzzdebug_entry_t*)a;
   buzzdebug_entry_t y = *(const buzzdebug_entry_t*)b;
   int cmp = strcmp(x->fname, y->fname);
   if(cmp == 0) {
      if(x->line < y->line) return -1;
      if(x->line > y->line) return 1;
      if(x->col < y->col) return -1;
      if(x->col > y->col) return 1;
      return 0;
   }
   else
      return cmp;
}

/****************************************/
/****************************************/

int buzzdebug_fnames_cmp(const void* a, const void* b) {
   const char* d1 = *(const char**)a;
   const char* d2 = *(const char**)b;
   return strcmp(d1, d2);
}

void buzzdebug_fnames_destroy(void* data, void* params) {
   free(*(char**)data);
}

/****************************************/
/****************************************/

static void buzzdebug_function_destroyf(uint32_t pos, void* data, void* params) {
   buzzdebug_function_t f = *(buzzdebug_function_t*)data;
   free(f->name);
   free(f);
}

static void buzzdebug_local_destroyf(uint32_t pos, void* data, void* params) {
   buzzdebug_local_t l = *(buzzdebug_local_t*)data;
   free(l->name);
   free(l);
}

buzzdebug_t buzzdebug_new() {
   /* Make room for the debug information structure */
   buzzdebug_t x = (buzzdebug_t)malloc(sizeof(struct buzzdebug_s));
   /* Create new file name set  */
   x->fnames = buzzset_new(sizeof(char*),
                           buzzdebug_fnames_cmp,
                           buzzdebug_fnames_destroy);
   /* Make hash map for offset -> script data */
   x->off2script = buzzdict_new(100,
                                sizeof(int32_t),
                                sizeof(buzzdebug_entry_t),
                                buzzdict_int32keyhash,
                                buzzdict_int32keycmp,
                                buzzdebug_off2script_destroyf);
   /* Make hash map for script -> offset data */
   x->script2off = buzzdict_new(100,
                                sizeof(buzzdebug_entry_t),
                                sizeof(int32_t),
                                buzzdebug_entryhash,
                                buzzdebug_entrycmp,
                                buzzdebug_script2off_destroyf);
   /* Make list of breakpoints */
   x->breakpoints = buzzdarray_new(5, sizeof(int32_t), NULL);
   /* Make lists of functions and local variables */
   x->functions = buzzdarray_new(10, sizeof(buzzdebug_function_t), buzzdebug_function_destroyf);
   x->locals = buzzdarray_new(10, sizeof(buzzdebug_local_t), buzzdebug_local_destroyf);
   x->fingerprint = 0;
   x->feps = NULL;
   return x;
}

/****************************************/
/****************************************/

void buzzdebug_destroy(buzzdebug_t* dbg) {
   buzzdarray_destroy(&(*dbg)->breakpoints);
   buzzdarray_destroy(&(*dbg)->functions);
   buzzdarray_destroy(&(*dbg)->locals);
   buzzdict_destroy(&(*dbg)->off2script);
   buzzdict_destroy(&(*dbg)->script2off);
   buzzset_destroy(&(*dbg)->fnames);
   free(*dbg);
   *dbg = NULL;
}

/****************************************/
/****************************************/

/*
 * Debug information files.
 *
 * Version 2 (all numbers little endian):
 *
 *   "BZDB"  u16 version  u16 0  u64 fingerprint of the bytecode
 *   u32 count, then for each source file:     u16 length, name
 *   u32 count, then for each position:        u32 offset, u32 line, u32 column, u32 file index
 *   u32 count, then for each function:        i32 entry, i32 end, u16 length, name
 *   u32 count, then for each local variable:  i32 from, i32 to, u32 slot, u16 length, name
 *
 * Before version 2 the file had no header: only positions, each as
 *   u32 offset, u64 line, u64 column, u16 length, file name
 * in the byte order of the machine.
 */

#define BUZZDEBUG_MAGIC "BZDB"

/*
 * A buffer being read, with bounds checks.
 */
struct buzzdebug_reader_s {
   const uint8_t* p;
   const uint8_t* end;
   int ok;
};

static uint64_t buzzdebug_read_uint(struct buzzdebug_reader_s* r, int bytes) {
   if(!r->ok || r->end - r->p < bytes) { r->ok = 0; return 0; }
   uint64_t v = 0;
   for(int i = 0; i < bytes; ++i) v |= (uint64_t)r->p[i] << (8 * i);
   r->p += bytes;
   return v;
}

/* Reads a string of at most 65535 bytes; returns a new string or NULL */
static char* buzzdebug_read_str(struct buzzdebug_reader_s* r) {
   uint16_t len = (uint16_t)buzzdebug_read_uint(r, 2);
   if(!r->ok || r->end - r->p < len) { r->ok = 0; return NULL; }
   char* s = (char*)malloc(len + 1);
   memcpy(s, r->p, len);
   s[len] = 0;
   r->p += len;
   return s;
}

static int buzzdebug_read_v2(buzzdebug_t dbg, const uint8_t* buf, size_t size) {
   struct buzzdebug_reader_s r = { buf + 4, buf + size, 1 };
   uint16_t version = (uint16_t)buzzdebug_read_uint(&r, 2);
   buzzdebug_read_uint(&r, 2);
   if(version != 2) return 0;
   dbg->fingerprint = buzzdebug_read_uint(&r, 8);
   /* Files */
   uint32_t nfiles = (uint32_t)buzzdebug_read_uint(&r, 4);
   if(!r.ok || nfiles > (size_t)(r.end - r.p) / 2) return 0;
   char** files = (char**)calloc(nfiles ? nfiles : 1, sizeof(char*));
   for(uint32_t i = 0; i < nfiles && r.ok; ++i) files[i] = buzzdebug_read_str(&r);
   /* Positions */
   uint32_t n = (uint32_t)buzzdebug_read_uint(&r, 4);
   if(r.ok && n > (size_t)(r.end - r.p) / 16) r.ok = 0;
   for(uint32_t i = 0; i < n && r.ok; ++i) {
      int32_t off = (int32_t)buzzdebug_read_uint(&r, 4);
      uint32_t line = (uint32_t)buzzdebug_read_uint(&r, 4);
      uint32_t col = (uint32_t)buzzdebug_read_uint(&r, 4);
      uint32_t f = (uint32_t)buzzdebug_read_uint(&r, 4);
      if(f >= nfiles) r.ok = 0;
      if(r.ok) buzzdebug_info_set(dbg, off, line, col, files[f]);
   }
   for(uint32_t i = 0; i < nfiles; ++i) free(files[i]);
   free(files);
   /* Functions */
   n = (uint32_t)buzzdebug_read_uint(&r, 4);
   if(r.ok && n > (size_t)(r.end - r.p) / 10) r.ok = 0;
   for(uint32_t i = 0; i < n && r.ok; ++i) {
      int32_t entry = (int32_t)buzzdebug_read_uint(&r, 4);
      int32_t end = (int32_t)buzzdebug_read_uint(&r, 4);
      char* name = buzzdebug_read_str(&r);
      if(r.ok) buzzdebug_function_add(dbg, name, entry, end);
      free(name);
   }
   /* Local variables */
   n = (uint32_t)buzzdebug_read_uint(&r, 4);
   if(r.ok && n > (size_t)(r.end - r.p) / 14) r.ok = 0;
   for(uint32_t i = 0; i < n && r.ok; ++i) {
      int32_t from = (int32_t)buzzdebug_read_uint(&r, 4);
      int32_t to = (int32_t)buzzdebug_read_uint(&r, 4);
      uint32_t slot = (uint32_t)buzzdebug_read_uint(&r, 4);
      char* name = buzzdebug_read_str(&r);
      if(r.ok) buzzdebug_local_add(dbg, name, slot, from, to);
      free(name);
   }
   return r.ok;
}

static int buzzdebug_read_v1(buzzdebug_t dbg, const uint8_t* buf, size_t size) {
   const uint8_t* p = buf;
   const uint8_t* end = buf + size;
   char* srcfname = NULL;
   while(end - p >= 22) {
      uint32_t offset;
      uint64_t line, col;
      uint16_t srcfnlen;
      memcpy(&offset, p, 4);
      memcpy(&line, p + 4, 8);
      memcpy(&col, p + 12, 8);
      memcpy(&srcfnlen, p + 20, 2);
      p += 22;
      if(end - p < srcfnlen) break;
      srcfname = (char*)realloc(srcfname, srcfnlen + 1);
      memcpy(srcfname, p, srcfnlen);
      srcfname[srcfnlen] = 0;
      p += srcfnlen;
      buzzdebug_info_set(dbg, offset, line, col, srcfname);
   }
   free(srcfname);
   return p == end;
}

int buzzdebug_fromfile(buzzdebug_t dbg,
                       const char* fname) {
   /* Read the whole file */
   FILE* fd = fopen(fname, "rb");
   if(!fd) return 0;
   size_t cap = 4096, size = 0;
   uint8_t* buf = (uint8_t*)malloc(cap);
   while(1) {
      if(size == cap) {
         cap *= 2;
         buf = (uint8_t*)realloc(buf, cap);
      }
      size_t n = fread(buf + size, 1, cap - size, fd);
      size += n;
      if(n == 0) break;
   }
   int err = ferror(fd);
   fclose(fd);
   int ok = 0;
   if(!err) {
      if(size >= 4 && memcmp(buf, BUZZDEBUG_MAGIC, 4) == 0)
         ok = buzzdebug_read_v2(dbg, buf, size);
      else
         ok = buzzdebug_read_v1(dbg, buf, size);
   }
   free(buf);
   return ok;
}

/****************************************/
/****************************************/

struct buzzdebug_writer_s {
   FILE* fd;
   int ok;
};

static void buzzdebug_write_uint(struct buzzdebug_writer_s* w, uint64_t v, int bytes) {
   uint8_t b[8];
   for(int i = 0; i < bytes; ++i) b[i] = (uint8_t)(v >> (8 * i));
   if(w->ok && fwrite(b, 1, bytes, w->fd) != (size_t)bytes) w->ok = 0;
}

static void buzzdebug_write_str(struct buzzdebug_writer_s* w, const char* s) {
   size_t len = strlen(s);
   if(len > UINT16_MAX) len = UINT16_MAX;
   buzzdebug_write_uint(w, len, 2);
   if(w->ok && fwrite(s, 1, len, w->fd) != len) w->ok = 0;
}

/* Collects positions, to write them in the order of the offsets */
struct buzzdebug_pos_s {
   int32_t offset;
   buzzdebug_entry_t e;
};

struct buzzdebug_collect_s {
   struct buzzdebug_pos_s* pos;
   uint32_t n;
   const char** files;
   uint32_t nfiles;
};

static void buzzdebug_collect_pos(const void* key, void* data, void* params) {
   struct buzzdebug_collect_s* c = (struct buzzdebug_collect_s*)params;
   c->pos[c->n].offset = *(const int32_t*)key;
   c->pos[c->n].e = *(buzzdebug_entry_t*)data;
   ++c->n;
}

static void buzzdebug_collect_file(void* data, void* params) {
   struct buzzdebug_collect_s* c = (struct buzzdebug_collect_s*)params;
   c->files[c->nfiles++] = *(const char**)data;
}

static int buzzdebug_pos_cmp(const void* a, const void* b) {
   int32_t x = ((const struct buzzdebug_pos_s*)a)->offset;
   int32_t y = ((const struct buzzdebug_pos_s*)b)->offset;
   return (x > y) - (x < y);
}

int buzzdebug_tofile(const char* fname,
                     buzzdebug_t dbg) {
   FILE* fd = fopen(fname, "wb");
   if(!fd) return 1;
   struct buzzdebug_writer_s w = { fd, 1 };
   /* Positions in the order of the offsets, files in alphabetical order */
   struct buzzdebug_collect_s c;
   c.pos = (struct buzzdebug_pos_s*)malloc((buzzdict_size(dbg->off2script) + 1) * sizeof(struct buzzdebug_pos_s));
   c.n = 0;
   c.files = (const char**)malloc((buzzset_size(dbg->fnames) + 1) * sizeof(char*));
   c.nfiles = 0;
   buzzdict_foreach(dbg->off2script, buzzdebug_collect_pos, &c);
   buzzset_foreach(dbg->fnames, buzzdebug_collect_file, &c);
   qsort(c.pos, c.n, sizeof(struct buzzdebug_pos_s), buzzdebug_pos_cmp);
   /* Header */
   if(fwrite(BUZZDEBUG_MAGIC, 1, 4, fd) != 4) w.ok = 0;
   buzzdebug_write_uint(&w, BUZZDEBUG_FILE_VERSION, 2);
   buzzdebug_write_uint(&w, 0, 2);
   buzzdebug_write_uint(&w, dbg->fingerprint, 8);
   /* Files */
   buzzdebug_write_uint(&w, c.nfiles, 4);
   for(uint32_t i = 0; i < c.nfiles; ++i) buzzdebug_write_str(&w, c.files[i]);
   /* Positions */
   buzzdebug_write_uint(&w, c.n, 4);
   for(uint32_t i = 0; i < c.n; ++i) {
      uint32_t f = 0;
      while(f < c.nfiles && strcmp(c.files[f], c.pos[i].e->fname) != 0) ++f;
      buzzdebug_write_uint(&w, (uint32_t)c.pos[i].offset, 4);
      buzzdebug_write_uint(&w, c.pos[i].e->line, 4);
      buzzdebug_write_uint(&w, c.pos[i].e->col, 4);
      buzzdebug_write_uint(&w, f, 4);
   }
   free(c.pos);
   free(c.files);
   /* Functions */
   buzzdebug_write_uint(&w, buzzdarray_size(dbg->functions), 4);
   for(uint32_t i = 0; i < buzzdarray_size(dbg->functions); ++i) {
      buzzdebug_function_t f = buzzdebug_function_get(dbg, i);
      buzzdebug_write_uint(&w, (uint32_t)f->entry, 4);
      buzzdebug_write_uint(&w, (uint32_t)f->end, 4);
      buzzdebug_write_str(&w, f->name);
   }
   /* Local variables */
   buzzdebug_write_uint(&w, buzzdarray_size(dbg->locals), 4);
   for(uint32_t i = 0; i < buzzdarray_size(dbg->locals); ++i) {
      buzzdebug_local_t l = buzzdebug_local_get(dbg, i);
      buzzdebug_write_uint(&w, (uint32_t)l->from, 4);
      buzzdebug_write_uint(&w, (uint32_t)l->to, 4);
      buzzdebug_write_uint(&w, l->slot, 4);
      buzzdebug_write_str(&w, l->name);
   }
   if(fclose(fd) != 0) w.ok = 0;
   return w.ok ? 0 : 1;
}

/****************************************/
/****************************************/

void buzzdebug_function_add(buzzdebug_t dbg,
                            const char* name,
                            int32_t entry,
                            int32_t end) {
   buzzdebug_function_t f = (buzzdebug_function_t)malloc(sizeof(struct buzzdebug_function_s));
   f->name = strdup(name);
   f->entry = entry;
   f->end = end;
   buzzdarray_push(dbg->functions, &f);
}

buzzdebug_function_t buzzdebug_function_at(buzzdebug_t dbg,
                                           int32_t offset) {
   for(uint32_t i = 0; i < buzzdarray_size(dbg->functions); ++i) {
      buzzdebug_function_t f = buzzdebug_function_get(dbg, i);
      if(f->entry <= offset && offset < f->end) return f;
   }
   return NULL;
}

void buzzdebug_local_add(buzzdebug_t dbg,
                         const char* name,
                         uint32_t slot,
                         int32_t from,
                         int32_t to) {
   buzzdebug_local_t l = (buzzdebug_local_t)malloc(sizeof(struct buzzdebug_local_s));
   l->name = strdup(name);
   l->slot = slot;
   l->from = from;
   l->to = to;
   buzzdarray_push(dbg->locals, &l);
}

uint32_t buzzdebug_locals_at(buzzdebug_t dbg,
                             int32_t offset,
                             buzzdebug_local_t* buf,
                             uint32_t max) {
   uint32_t n = 0;
   for(uint32_t i = 0; i < buzzdarray_size(dbg->locals); ++i) {
      buzzdebug_local_t l = buzzdebug_local_get(dbg, i);
      if(offset < l->from || offset >= l->to) continue;
      /* Is it hidden by another visible variable with the same name, or does it hide one? */
      int hidden = 0;
      for(uint32_t j = 0; j < buzzdarray_size(dbg->locals); ++j) {
         buzzdebug_local_t o = buzzdebug_local_get(dbg, j);
         if(o == l || offset < o->from || offset >= o->to) continue;
         if(strcmp(o->name, l->name) == 0 &&
            (o->slot > l->slot || (o->slot == l->slot && j < i))) { hidden = 1; break; }
      }
      if(hidden) continue;
      /* Insert sorted by slot */
      uint32_t k = n < max ? n : max;
      while(k > 0 && buf[k-1]->slot > l->slot) {
         if(k < max) buf[k] = buf[k-1];
         --k;
      }
      if(k < max) buf[k] = l;
      ++n;
   }
   return n;
}

uint64_t buzzdebug_fingerprint_bcode(const uint8_t* bcode,
                                     uint32_t size) {
   if(buzzbcode_version(bcode, size) == 2 && size >= BUZZBCODE_FINGERPRINT_END)
      return buzzbcode_fnv1a(bcode + BUZZBCODE_FINGERPRINT_END, size - BUZZBCODE_FINGERPRINT_END);
   return buzzbcode_fnv1a(bcode, size);
}

/****************************************/
/****************************************/

void buzzdebug_info_set(buzzdebug_t dbg,
                        int32_t offset,
                        uint64_t line,
                        uint64_t col,
                        const char* fname) {
   /* Save filename */
   /* Check whether it's already in the set */
   const char* fn;
   const char** test = buzzset_fetch(dbg->fnames, &fname, char*);
   if(test) {
      /* File name found in the set */
      fn = *test;
   }
   else {
      /* Not in the set - make a duplicate */
      fn = strdup(fname);
      /* Add the duplicate to the set */
      buzzset_insert(dbg->fnames, &fn);
   }
   /* Make new entry */
   buzzdebug_entry_t e = buzzdebug_entry_new(line, col, fn);
   /* Add entry to offset -> script structure */
   buzzdict_set(dbg->off2script, &offset, &e);
   /* Add entry to script -> offset structure only if
    * 1. it does not exist, OR
    * 2. it exists, but the stored offset is larger than the passed one
    */
   if(!buzzdict_exists(dbg->script2off, &e) ||
      *buzzdict_get(dbg->script2off, &e, int32_t) > offset) {
      /* Make new entry */
      e = buzzdebug_entry_new(line, col, fn);
      /* Add entry to script -> offset structure */
      buzzdict_set(dbg->script2off, &e, &offset);
   }
}

/****************************************/
/****************************************/

const int32_t* buzzdebug_info_get_fromscript(buzzdebug_t dbg,
                                             uint64_t line,
                                             uint64_t col,
                                             const char* fname) {
   /* Make entry */
   buzzdebug_entry_t e = buzzdebug_entry_new(line, col, fname);
   /* Search for it in the structure */
   const int32_t* found = buzzdict_get(dbg->script2off, &e, int32_t);
   /* Cleanup */
   free(e);
   /* Return result */
   return found;
}

/****************************************/
/****************************************/

int offset_compare(const void* a, const void* b) {
   int32_t x = *(int32_t*)a;
   int32_t y = *(int32_t*)b;
   if(x < y) return -1;
   if(x > y) return 1;
   return 0;
}

void buzzdebug_breakpoint_set_offset(buzzdebug_t dbg,
                                     int32_t off) {
   if(buzzdarray_find(dbg->breakpoints, offset_compare, &off) ==
      buzzdarray_size(dbg->breakpoints)) {
      buzzdarray_push(dbg->breakpoints, &off);
   }
}

/****************************************/
/****************************************/

int buzzdebug_breakpoint_exists(buzzdebug_t dbg,
                                int32_t off) {
   return
      buzzdarray_find(dbg->breakpoints, offset_compare, &off) <
      buzzdarray_size(dbg->breakpoints);
}

/****************************************/
/****************************************/

buzzvm_state buzzdebug_continue(buzzvm_t vm,
                                buzzdebug_t dbg) {
   /* Make sure the VM is either ready or stopped */
   if(vm->state != BUZZVM_STATE_READY) {
      if(vm->state == BUZZVM_STATE_STOPPED)
         vm->state = BUZZVM_STATE_READY;
      else return vm->state;
   }
   /* Go on until the end, an error, or a breakpoint */
   while(!buzzdebug_breakpoint_exists(dbg, vm->pc) &&
         buzzvm_step(vm) == BUZZVM_STATE_READY);
   if(buzzdebug_breakpoint_exists(dbg, vm->pc))
      vm->state = BUZZVM_STATE_STOPPED;
   return vm->state;
}

/****************************************/
/****************************************/

buzzvm_state buzzdebug_closure_call(buzzvm_t vm,
                                    uint32_t argc,
                                    buzzdebug_t dbg) {
   /* Make sure the VM is either ready or stopped */
   if(vm->state != BUZZVM_STATE_READY) {
      if(vm->state == BUZZVM_STATE_STOPPED)
         vm->state = BUZZVM_STATE_READY;
      else return vm->state;
   }
   buzzvm_int_t* v = VMI(vm);
   if(v->sp - v->frames[v->nframes - 1].sbase < argc + 1) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "closure call with %u arguments, but the stack has fewer values", argc);
      return vm->state;
   }
   /* Insert the self table (nil) under the closure */
   buzzvm_pushnil(vm);
   memmove(v->stack + v->sp - argc - 1,
           v->stack + v->sp - argc - 2,
           (argc + 1) * sizeof(buzzval_t));
   v->stack[v->sp - argc - 2] = buzzval_nil();
   /* Push the argument count */
   buzzvm_pushi(vm, argc);
   /* Save the current call depth */
   uint32_t frames = v->nframes;
   /* Call the closure and keep stepping until it returns */
   if(buzzvm_callc(vm) != BUZZVM_STATE_READY) return vm->state;
   while(v->nframes > frames) {
      if(buzzdebug_breakpoint_exists(dbg, vm->pc)) {
         vm->state = BUZZVM_STATE_STOPPED;
         return vm->state;
      }
      if(buzzvm_step(vm) != BUZZVM_STATE_READY)
         return vm->state;
   }
   return vm->state;
}

/****************************************/
/****************************************/

buzzvm_state buzzdebug_function_call(buzzvm_t vm,
                                     const char* fname,
                                     uint32_t argc,
                                     buzzdebug_t dbg) {
   /* Make sure the VM is either ready or stopped */
   if(vm->state != BUZZVM_STATE_READY) {
      if(vm->state == BUZZVM_STATE_STOPPED ||
         vm->state == BUZZVM_STATE_DONE)
         vm->state = BUZZVM_STATE_READY;
      else return vm->state;
   }
   /* Push the function name (return with error if not found) */
   buzzvm_pushs(vm, buzzvm_string_register(vm, fname, 0));
   /* Get associated symbol */
   buzzvm_gload(vm);
   /* Make sure it's a closure */
   buzzvm_type_assert(vm, 1, BUZZTYPE_CLOSURE);
   /* Move closure before arguments */
   buzzvm_int_t* v = VMI(vm);
   if(argc > 0) {
      if(v->sp - v->frames[v->nframes - 1].sbase < argc + 1) {
         buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "function call with %u arguments, but the stack has fewer values", argc);
         return vm->state;
      }
      buzzval_t c = v->stack[v->sp - 1];
      memmove(v->stack + v->sp - argc, v->stack + v->sp - argc - 1, argc * sizeof(buzzval_t));
      v->stack[v->sp - argc - 1] = c;
   }
   /* Call the closure */
   return buzzdebug_closure_call(vm, argc, dbg);
}

/****************************************/
/****************************************/

static void buzzdebug_print_val(FILE* stream,
                                buzzval_t x,
                                buzzvm_t vm,
                                uint32_t depth);

static void buzzdebug_print_table(FILE* stream,
                                  buzzobj_t o,
                                  buzzvm_t vm,
                                  uint32_t depth) {
   buzztbl_int_t* t = buzztbl_int(o);
   fprintf(stream, "[table] %" PRIu32 " elements\n", t->pub.size);
   /* Tables in tables, cycles included, are printed down to a fixed depth */
   if(depth >= 8) {
      fprintf(stream, "\t\t\t...\n");
      return;
   }
   for(uint32_t i = 0; i < t->nslots; ++i) {
      if(t->entries[i].key.type == BUZZTYPE_NIL) continue;
      fprintf(stream, "\t\t\t");
      buzzdebug_print_val(stream, t->entries[i].key, vm, depth + 1);
      fprintf(stream, " -> ");
      buzzdebug_print_val(stream, t->entries[i].value, vm, depth + 1);
      fprintf(stream, "\n");
   }
}

static void buzzdebug_print_val(FILE* stream,
                                buzzval_t x,
                                buzzvm_t vm,
                                uint32_t depth) {
   switch(x.type) {
      case BUZZTYPE_NIL:
         fprintf(stream, "[nil]");
         break;
      case BUZZTYPE_INT:
         fprintf(stream, "[int] %d", x.u.i);
         break;
      case BUZZTYPE_FLOAT:
         fprintf(stream, "[float] %f", (double)x.u.f);
         break;
      case BUZZTYPE_TABLE:
         buzzdebug_print_table(stream, x.u.o, vm, depth);
         break;
      case BUZZTYPE_CLOSURE:
         if(x.u.o->c.value.isnative)
            fprintf(stream, "[n-closure] %d", x.u.o->c.value.ref);
         else
            fprintf(stream, "[c-closure] %d", x.u.o->c.value.ref);
         break;
      case BUZZTYPE_STRING:
         fprintf(stream, "[string] %" PRIu32 ":'%s'", x.u.o->s.value.sid, x.u.o->s.value.str);
         break;
      case BUZZTYPE_USERDATA:
         fprintf(stream, "[userdata]");
         break;
      default:
         fprintf(stream, "[TODO] type = %" PRIu32, x.type);
   }
}

void buzzdebug_stack_dump(buzzvm_t vm,
                          uint32_t idx,
                          FILE* stream) {
   buzzvm_int_t* v = VMI(vm);
   char* curinstr = NULL;
   if(!buzz_instruction_deasm(vm->bcode, vm->oldpc, &curinstr)) curinstr = NULL;
   char* nextinstr = NULL;
   if(!buzz_instruction_deasm(vm->bcode, vm->pc, &nextinstr)) nextinstr = NULL;
   fprintf(stream, "============================================================\n");
   fprintf(stream, "state: %s\terror: %d\n", buzzvm_state_desc[vm->state], vm->error);
   fprintf(stream, "code size: %u\toldpc: %d\tpc: %d\n", vm->bcode_size, vm->oldpc, vm->pc);
   fprintf(stream, "stacks: %" PRIu32 "\tcur: %u\n", v->nframes, idx);
   fprintf(stream, "cur instr: %s\n", curinstr ? curinstr : "deasm error");
   fprintf(stream, "next instr: %s\n", nextinstr ? nextinstr : "deasm error");
   free(curinstr);
   free(nextinstr);
   if(idx >= 1 && idx <= v->nframes) {
      /* The operands of a call go from its base to the base of the next call */
      uint32_t f = v->nframes - idx;
      uint32_t base = v->frames[f].sbase;
      uint32_t top = (f + 1 < v->nframes) ? v->frames[f + 1].sbase : v->sp;
      for(int64_t i = (int64_t)top - 1; i >= (int64_t)base; --i) {
         fprintf(stream, "\t%" PRId64 "\t", i - (int64_t)base);
         buzzdebug_print_val(stream, v->stack[i], vm, 0);
         fprintf(stream, "\n");
      }
   }
   fprintf(stream, "============================================================\n\n");
}

/****************************************/
/****************************************/

void buzzdebug_backtrace_entry(uint32_t idx,
                               buzzdebug_t dbg,
                               uint32_t pc,
                               FILE* stream) {
   fprintf(stream, "#%u: ", idx);
   buzzdebug_function_t f = buzzdebug_function_at(dbg, (int32_t)pc);
   if(!f) {
      fprintf(stream, "<function for offset %u not found>\n", pc);
      return;
   }
   const buzzdebug_entry_t* e = buzzdebug_info_get_fromoffset(dbg, (int32_t*)&pc);
   if(e) fprintf(stream, "%s() at %s:%" PRIu64 ":%" PRIu64 "\n", f->name, (*e)->fname, (*e)->line, (*e)->col);
   else  fprintf(stream, "%s()\n", f->name);
}

void buzzdebug_backtrace(buzzvm_t vm,
                         buzzdebug_t dbg,
                         FILE* stream) {
   buzzvm_int_t* v = VMI(vm);
   /* The current call is at the current pc */
   buzzdebug_backtrace_entry(1, dbg, vm->pc, stream);
   /*
    * Each call beneath is at its call instruction, the one before the
    * return address of the call above it
    */
   uint32_t n = 2;
   for(int64_t i = (int64_t)v->nframes - 1; i >= 1; --i) {
      if(v->frames[i].retpc <= 0) continue;
      buzzdebug_backtrace_entry(n++, dbg, (uint32_t)(v->frames[i].retpc - 1), stream);
   }
}

/****************************************/
/****************************************/

struct buzzdebug_gsyms_dump_params_s {
   buzzvm_t vm;
   FILE* stream;
};

static void buzzdebug_gsyms_dump_funp(buzzvm_t vm,
                                      const char* name,
                                      buzzobj_t value,
                                      void* params) {
   struct buzzdebug_gsyms_dump_params_s* p = params;
   fprintf(p->stream, "[%s] -> ", name);
   /* The value can be any object */
   buzzdebug_print_val(p->stream, buzzvm_obj2val(vm, value), vm, 0);
   fprintf(p->stream, "\n");
}

void buzzdebug_gsyms_dump(buzzvm_t vm,
                          FILE* stream) {
   struct buzzdebug_gsyms_dump_params_s p = {
      .vm = vm,
      .stream = stream
   };
   buzzvm_globals_foreach(vm, buzzdebug_gsyms_dump_funp, &p);
}

/****************************************/
/****************************************/

