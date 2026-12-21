#include "buzzstrman.h"
#include "buzzvm_int.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

/*
 * Each string is a buzzstr_s: the characters, their hash, and the union
 * buzzobj_u that values point to. Strings are found by content in a hash
 * table with chaining, and by id in an array. Ids start at 0 and follow the
 * order of registration; the ids of freed strings are used again, the most
 * recently freed first, so the same run always gives the same ids.
 */

struct buzzstrman_s {
   buzzstr_t** ids;      /* id -> string, NULL if the id is free */
   uint32_t nids;        /* ids handed out so far, free ones included */
   uint32_t idcap;
   uint32_t* freeids;    /* stack of free ids */
   uint32_t nfree, freecap;
   buzzstr_t** buckets;
   uint32_t nbuckets;    /* power of 2 */
   uint32_t count;       /* strings */
   size_t bytes;
};

/****************************************/
/****************************************/

uint32_t buzzstr_hash(const char* s, size_t len) {
   /* 32-bit FNV-1a */
   uint32_t h = 2166136261u;
   for(size_t i = 0; i < len; ++i) {
      h ^= (uint8_t)s[i];
      h *= 16777619u;
   }
   return h;
}

/****************************************/
/****************************************/

buzzstrman_t buzzstrman_new() {
   buzzstrman_t sm = (buzzstrman_t)calloc(1, sizeof(struct buzzstrman_s));
   sm->idcap = 64;
   sm->ids = (buzzstr_t**)calloc(sm->idcap, sizeof(buzzstr_t*));
   sm->freecap = 16;
   sm->freeids = (uint32_t*)malloc(sm->freecap * sizeof(uint32_t));
   sm->nbuckets = 64;
   sm->buckets = (buzzstr_t**)calloc(sm->nbuckets, sizeof(buzzstr_t*));
   return sm;
}

/****************************************/
/****************************************/

void buzzstrman_destroy(buzzstrman_t* sm) {
   for(uint32_t i = 0; i < (*sm)->nids; ++i)
      free((*sm)->ids[i]);
   free((*sm)->ids);
   free((*sm)->freeids);
   free((*sm)->buckets);
   free(*sm);
   *sm = NULL;
}

/****************************************/
/****************************************/

static void buzzstrman_rehash(buzzstrman_t sm) {
   uint32_t n = sm->nbuckets * 2;
   buzzstr_t** b = (buzzstr_t**)calloc(n, sizeof(buzzstr_t*));
   for(uint32_t i = 0; i < sm->nbuckets; ++i) {
      buzzstr_t* s = sm->buckets[i];
      while(s) {
         buzzstr_t* next = s->next;
         s->next = b[s->hash & (n - 1)];
         b[s->hash & (n - 1)] = s;
         s = next;
      }
   }
   free(sm->buckets);
   sm->buckets = b;
   sm->nbuckets = n;
}

buzzobj_t buzzstrman_intern(buzzstrman_t sm,
                            const char* str,
                            int protect) {
   size_t len = strlen(str);
   uint32_t h = buzzstr_hash(str, len);
   /* Already there? */
   for(buzzstr_t* s = sm->buckets[h & (sm->nbuckets - 1)]; s; s = s->next) {
      if(s->hash == h && s->len == len && memcmp(s->chars, str, len) == 0) {
         if(protect) s->protect = 1;
         return &s->obj;
      }
   }
   /* Pick an id */
   uint32_t sid;
   if(sm->nfree > 0) {
      sid = sm->freeids[--sm->nfree];
   }
   else {
      if(sm->nids == sm->idcap) {
         sm->idcap *= 2;
         sm->ids = (buzzstr_t**)realloc(sm->ids, sm->idcap * sizeof(buzzstr_t*));
      }
      sid = sm->nids++;
   }
   /* Make the string */
   buzzstr_t* s = (buzzstr_t*)malloc(sizeof(buzzstr_t) + len + 1);
   s->hash = h;
   s->len = (uint32_t)len;
   s->protect = protect ? 1 : 0;
   memcpy(s->chars, str, len + 1);
   memset(&s->obj, 0, sizeof(s->obj));
   s->obj.o.type = BUZZTYPE_STRING;
   s->obj.o.marker = BUZZOBJ_WHITE;
   s->obj.s.value.sid = sid;
   s->obj.s.value.str = s->chars;
   sm->ids[sid] = s;
   s->next = sm->buckets[h & (sm->nbuckets - 1)];
   sm->buckets[h & (sm->nbuckets - 1)] = s;
   ++sm->count;
   sm->bytes += sizeof(buzzstr_t) + len + 1;
   if(sm->count > sm->nbuckets) buzzstrman_rehash(sm);
   return &s->obj;
}

uint32_t buzzstrman_register(buzzstrman_t sm,
                             const char* str,
                             int protect) {
   return buzzstrman_intern(sm, str, protect)->s.value.sid;
}

/****************************************/
/****************************************/

buzzobj_t buzzstrman_obj(buzzstrman_t sm,
                         uint32_t sid) {
   if(sid >= sm->nids || !sm->ids[sid]) return NULL;
   return &sm->ids[sid]->obj;
}

const char* buzzstrman_get(buzzstrman_t sm,
                           uint32_t sid) {
   if(sid >= sm->nids || !sm->ids[sid]) return NULL;
   return sm->ids[sid]->chars;
}

int buzzstrman_owns(buzzstrman_t sm, buzzobj_t o) {
   uint32_t sid = o->s.value.sid;
   return sid < sm->nids && sm->ids[sid] && &sm->ids[sid]->obj == o;
}

size_t buzzstrman_bytes(buzzstrman_t sm) {
   return sm->bytes;
}

/****************************************/
/****************************************/

void buzzstrman_gc_clear(buzzstrman_t sm) {
   for(uint32_t i = 0; i < sm->nids; ++i)
      if(sm->ids[i]) sm->ids[i]->obj.o.marker = BUZZOBJ_WHITE;
}

void buzzstrman_gc_mark(buzzstrman_t sm,
                        uint32_t sid) {
   if(sid < sm->nids && sm->ids[sid])
      sm->ids[sid]->obj.o.marker = BUZZOBJ_BLACK;
}

void buzzstrman_gc_prune(buzzstrman_t sm) {
   for(uint32_t i = 0; i < sm->nids; ++i) {
      buzzstr_t* s = sm->ids[i];
      if(!s) continue;
      if(s->protect || s->obj.o.marker == BUZZOBJ_BLACK) {
         /* Keep it, and get it ready for the next collection */
         s->obj.o.marker = BUZZOBJ_WHITE;
         continue;
      }
      /* Unlink it from its bucket */
      buzzstr_t** p = &sm->buckets[s->hash & (sm->nbuckets - 1)];
      while(*p != s) p = &(*p)->next;
      *p = s->next;
      /* Free its id */
      if(sm->nfree == sm->freecap) {
         sm->freecap *= 2;
         sm->freeids = (uint32_t*)realloc(sm->freeids, sm->freecap * sizeof(uint32_t));
      }
      sm->freeids[sm->nfree++] = i;
      sm->ids[i] = NULL;
      sm->bytes -= sizeof(buzzstr_t) + s->len + 1;
      --sm->count;
      free(s);
   }
}

/****************************************/
/****************************************/

void buzzstrman_print(buzzstrman_t sm) {
   printf("ID -> STRING (%" PRIu32 " elements)\n", sm->count);
   for(uint32_t i = 0; i < sm->nids; ++i) {
      buzzstr_t* s = sm->ids[i];
      if(s) printf("\t[%c] %" PRIu32 " -> '%s'\n", s->protect ? '*' : ' ', i, s->chars);
   }
   printf("\n\n");
}

/****************************************/
/****************************************/
