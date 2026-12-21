#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "buzzc_int.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

const buzzc_pos_t buzzc_nopos = { BUZZC_NOFILE, 0, 0 };

/****************************************/
/****************************************/

/*
 * Memory comes from big chunks, released together.
 */

#define BUZZC_ARENA_CHUNK 65536

/* The strictest alignment of the basic types (max_align_t is C11) */
union buzzc_align_u {
   long long ll;
   long double ld;
   double d;
   void* p;
   void (*fp)(void);
};

struct buzzc_arena_s {
   struct buzzc_arena_s* next;
   size_t size;
   size_t used;
   union buzzc_align_u data[];
};

static void buzzc_oom(buzzc_t c) {
   if(c->oom) longjmp(*c->oom, 1);
   fprintf(stderr, "buzzc: out of memory\n");
   abort();
}

void* buzzc_xrealloc(buzzc_t c, void* p, size_t size) {
   void* np = realloc(p, size);
   if(!np && size > 0) buzzc_oom(c);
   return np;
}

void* buzzc_alloc(buzzc_t c, size_t size) {
   /* Round up to keep the next allocation aligned */
   size = (size + sizeof(union buzzc_align_u) - 1) / sizeof(union buzzc_align_u) * sizeof(union buzzc_align_u);
   struct buzzc_arena_s* a = c->arena;
   if(!a || a->used + size > a->size) {
      size_t csize = size > BUZZC_ARENA_CHUNK ? size : BUZZC_ARENA_CHUNK;
      a = (struct buzzc_arena_s*)malloc(sizeof(struct buzzc_arena_s) + csize);
      if(!a) buzzc_oom(c);
      a->size = csize;
      a->used = 0;
      if(c->arena && csize > BUZZC_ARENA_CHUNK) {
         /* Big allocation: keep using the current chunk for small ones */
         a->next = c->arena->next;
         c->arena->next = a;
      }
      else {
         a->next = c->arena;
         c->arena = a;
      }
   }
   void* p = (char*)a->data + a->used;
   a->used += size;
   memset(p, 0, size);
   return p;
}

char* buzzc_strndup(buzzc_t c, const char* s, size_t len) {
   char* d = (char*)buzzc_alloc(c, len + 1);
   memcpy(d, s, len);
   d[len] = 0;
   return d;
}

void buzzc_vec_grow(buzzc_t c, void** data, uint32_t* cap, size_t elsize) {
   uint32_t ncap = *cap ? *cap * 2 : 8;
   *data = buzzc_xrealloc(c, *data, ncap * elsize);
   *cap = ncap;
}

void buzzc_avec_grow(buzzc_t c, void** data, uint32_t size, uint32_t* cap, size_t elsize) {
   uint32_t ncap = *cap ? *cap * 2 : 4;
   void* ndata = buzzc_alloc(c, ncap * elsize);
   if(size) memcpy(ndata, *data, size * elsize);
   *data = ndata;
   *cap = ncap;
}

void buzzc_arena_free(struct buzzc_arena_s** a) {
   while(*a) {
      struct buzzc_arena_s* next = (*a)->next;
      free(*a);
      *a = next;
   }
}

/****************************************/
/****************************************/

void buzzc_diag(buzzc_t c, buzzc_severity_e sev, buzzc_pos_t pos, const char* fmt, ...) {
   if(sev == BUZZC_ERROR) {
      /* Only one error per position: the others are consequences of the first */
      for(uint32_t i = c->diags.size; i > 0; --i) {
         struct buzzc_diag_s* d = &c->diags.data[i-1];
         if(d->severity != BUZZC_ERROR) continue;
         if(pos.file != BUZZC_NOFILE &&
            d->file == c->files.data[pos.file].path &&
            d->line == pos.line && d->col == pos.col) return;
         break;
      }
      ++c->nerrors;
      if(c->nerrors > BUZZC_MAX_ERRORS) {
         c->stop = 1;
         if(c->nerrors == BUZZC_MAX_ERRORS + 1) {
            struct buzzc_diag_s d = {
               .severity = BUZZC_NOTE, .file = NULL, .line = 0, .col = 0,
               .message = "too many errors, giving up"
            };
            buzzc_vec_push(c, c->diags, d);
         }
         return;
      }
   }
   /* Format the message */
   va_list ap;
   va_start(ap, fmt);
   int n = vsnprintf(NULL, 0, fmt, ap);
   va_end(ap);
   if(n < 0) n = 0;
   char* msg = (char*)buzzc_alloc(c, (size_t)n + 1);
   va_start(ap, fmt);
   vsnprintf(msg, (size_t)n + 1, fmt, ap);
   va_end(ap);
   struct buzzc_diag_s d = {
      .severity = sev,
      .file = pos.file != BUZZC_NOFILE ? c->files.data[pos.file].path : NULL,
      .line = pos.line,
      .col = pos.col,
      .message = msg
   };
   buzzc_vec_push(c, c->diags, d);
}

/****************************************/
/****************************************/

/*
 * Prints the line of the source a message is about, and a caret under the column.
 */
static void buzzc_print_excerpt(buzzc_t c, const struct buzzc_diag_s* d, FILE* f) {
   if(!d->file || d->line == 0) return;
   /* Find the file */
   const struct buzzc_file_s* sf = NULL;
   for(uint32_t i = 0; i < c->files.size; ++i)
      if(c->files.data[i].path == d->file) { sf = &c->files.data[i]; break; }
   if(!sf) return;
   /* Find the line */
   const char* s = sf->text;
   const char* end = sf->text + sf->len;
   for(uint32_t l = 1; l < d->line && s < end; ++s)
      if(*s == '\n') ++l;
   if(s >= end && d->line > 1) return;
   const char* e = s;
   while(e < end && *e != '\n' && *e != '\r') ++e;
   /* Long or binary lines are not worth printing */
   if(e - s > 200) return;
   for(const char* p = s; p < e; ++p)
      if((unsigned char)*p < 32 && *p != '\t') return;
   fprintf(f, "   %.*s\n   ", (int)(e - s), s);
   for(uint32_t i = 1; i < d->col && s + i - 1 < e; ++i)
      fputc(s[i-1] == '\t' ? '\t' : ' ', f);
   fprintf(f, "^\n");
}

void buzzc_print_diags(buzzc_t c, FILE* f) {
   static const char* sevdesc[] = { "error", "warning", "note" };
   for(uint32_t i = 0; i < c->diags.size; ++i) {
      const struct buzzc_diag_s* d = &c->diags.data[i];
      if(d->file && d->line > 0)
         fprintf(f, "%s:%u:%u: %s: %s\n", d->file, d->line, d->col, sevdesc[d->severity], d->message);
      else if(d->file)
         fprintf(f, "%s: %s: %s\n", d->file, sevdesc[d->severity], d->message);
      else
         fprintf(f, "bzzc: %s: %s\n", sevdesc[d->severity], d->message);
      buzzc_print_excerpt(c, d, f);
   }
}

/****************************************/
/****************************************/

uint32_t buzzc_file_add(buzzc_t c, const char* name, const char* text, size_t len) {
   struct buzzc_file_s sf;
   memset(&sf, 0, sizeof(sf));
   sf.path = buzzc_strndup(c, name, strlen(name));
   sf.text = buzzc_strndup(c, text, len);
   sf.len = len;
   buzzc_vec_push(c, c->files, sf);
   return c->files.size - 1;
}

uint32_t buzzc_file_load(buzzc_t c, const char* path) {
   FILE* fd = fopen(path, "rb");
   if(!fd) return BUZZC_NOFILE;
   /* Read the whole file */
   size_t cap = 4096, len = 0;
   char* buf = (char*)malloc(cap);
   if(!buf) { fclose(fd); buzzc_oom(c); }
   while(1) {
      if(len == cap) {
         char* nb = (char*)realloc(buf, cap * 2);
         if(!nb) { free(buf); fclose(fd); buzzc_oom(c); }
         buf = nb;
         cap *= 2;
      }
      size_t n = fread(buf + len, 1, cap - len, fd);
      len += n;
      if(n == 0) break;
   }
   int err = ferror(fd);
   fclose(fd);
   if(err) {
      free(buf);
      if(!errno) errno = EIO;
      return BUZZC_NOFILE;
   }
   /* Store the file under its absolute path */
   char* abspath = realpath(path, NULL);
   uint32_t idx = buzzc_file_add(c, abspath ? abspath : path, buf, len);
   free(abspath);
   free(buf);
   return idx;
}

/****************************************/
/****************************************/

static uint32_t buzzc_strhash(const char* s, uint32_t len) {
   uint32_t h = 2166136261u;
   for(uint32_t i = 0; i < len; ++i) {
      h ^= (unsigned char)s[i];
      h *= 16777619u;
   }
   return h;
}

uint32_t buzzc_string_id(buzzc_t c, const char* str, uint32_t len) {
   /* Grow the table at half capacity */
   if(c->strings.size * 2 >= c->strtab_cap) {
      uint32_t ncap = c->strtab_cap ? c->strtab_cap * 2 : 256;
      struct buzzc_strent_s* nt =
         (struct buzzc_strent_s*)buzzc_xrealloc(c, NULL, ncap * sizeof(struct buzzc_strent_s));
      memset(nt, 0, ncap * sizeof(struct buzzc_strent_s));
      for(uint32_t i = 0; i < c->strings.size; ++i) {
         struct buzzc_strent_s* e = &c->strings.data[i];
         uint32_t h = buzzc_strhash(e->str, e->len) & (ncap - 1);
         while(nt[h].str) h = (h + 1) & (ncap - 1);
         nt[h] = *e;
      }
      free(c->strtab);
      c->strtab = nt;
      c->strtab_cap = ncap;
   }
   /* Look for the string */
   uint32_t h = buzzc_strhash(str, len) & (c->strtab_cap - 1);
   while(c->strtab[h].str) {
      if(c->strtab[h].len == len && memcmp(c->strtab[h].str, str, len) == 0)
         return c->strtab[h].id;
      h = (h + 1) & (c->strtab_cap - 1);
   }
   /* Add it */
   struct buzzc_strent_s e = { buzzc_strndup(c, str, len), len, c->strings.size };
   c->strtab[h] = e;
   buzzc_vec_push(c, c->strings, e);
   return e.id;
}

/****************************************/
/****************************************/

uint64_t buzzc_int_literal(const char* s, uint32_t len) {
   uint64_t v = 0;
   if(len > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
      for(uint32_t i = 2; i < len; ++i) {
         char ch = s[i];
         uint64_t d = (ch >= '0' && ch <= '9') ? (uint64_t)(ch - '0') :
            (ch >= 'a' && ch <= 'f') ? (uint64_t)(ch - 'a' + 10) : (uint64_t)(ch - 'A' + 10);
         if(v > (UINT64_MAX >> 4)) return UINT64_MAX;
         v = v * 16 + d;
      }
      return v;
   }
   for(uint32_t i = 0; i < len; ++i) {
      uint64_t d = (uint64_t)(s[i] - '0');
      if(v > (UINT64_MAX - d) / 10) return UINT64_MAX;
      v = v * 10 + d;
   }
   return v;
}

float buzzc_float_literal(const char* s, uint32_t len) {
   char buf[128];
   char* b = len < sizeof(buf) ? buf : (char*)malloc(len + 1);
   if(!b) return HUGE_VALF;
   memcpy(b, s, len);
   b[len] = 0;
   float f = strtof(b, NULL);
   if(b != buf) free(b);
   return f;
}

int buzzc_is_pure(buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_NIL:
      case BUZZC_N_INT:
      case BUZZC_N_FLOAT:
      case BUZZC_N_STRING:
      case BUZZC_N_NAME:
         return 1;
      case BUZZC_N_MEMBER:
         return buzzc_is_pure(n->a);
      case BUZZC_N_INDEX:
         return buzzc_is_pure(n->a) && buzzc_is_pure(n->b);
      default:
         return 0;
   }
}
