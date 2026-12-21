#include "buzzvm_int.h"
#include <stdlib.h>
#include <math.h>

/*
 * Tables keep their entries in the order of insertion. See buzzvm_int.h.
 *
 * Keys are integers, floats and strings. A float with an integer value is
 * the same key as that integer, as in Buzz 1, so the key is turned into an
 * integer first. Two keys are the same if they have the same type and value;
 * strings are interned, so comparing their objects is enough.
 */

#define BUZZTBL_MINCAP 4

/****************************************/
/****************************************/

static inline uint32_t buzztbl_hash(buzzval_t k) {
   uint32_t h;
   switch(k.type) {
      case BUZZTYPE_INT:
         h = (uint32_t)k.u.i;
         break;
      case BUZZTYPE_FLOAT: {
         uint32_t b = 0;
         memcpy(&b, &k.u.f, sizeof(k.u.f) < sizeof(b) ? sizeof(k.u.f) : sizeof(b));
         h = b;
         break;
      }
      default: /* string */
         return buzzstr_of(k.u.o)->hash;
   }
   /* Mix the bits, so that keys that differ by a multiple of the size spread */
   h ^= h >> 16;
   h *= 0x7feb352d;
   h ^= h >> 15;
   h *= 0x846ca68b;
   h ^= h >> 16;
   return h;
}

static inline int buzztbl_samekey(buzzval_t a, buzzval_t b) {
   if(a.type != b.type) return 0;
   switch(a.type) {
      case BUZZTYPE_INT:   return a.u.i == b.u.i;
      case BUZZTYPE_FLOAT: return a.u.f == b.u.f;
      case BUZZTYPE_NIL:   return 0; /* a hole */
      default:             return a.u.o == b.u.o;
   }
}

/****************************************/
/****************************************/

void buzztbl_init(buzztbl_int_t* t) {
   memset(t, 0, sizeof(*t));
}

void buzztbl_free(buzztbl_int_t* t) {
   free(t->entries);
   free(t->index);
   t->entries = NULL;
   t->index = NULL;
}

size_t buzztbl_bytes(buzztbl_int_t* t) {
   return (size_t)t->cap * sizeof(buzztbl_entry_t) + (size_t)t->icap * sizeof(uint32_t);
}

/****************************************/
/****************************************/

int buzztbl_checkkey(buzzval_t* k) {
   switch(k->type) {
      case BUZZTYPE_INT:
      case BUZZTYPE_STRING:
         return BUZZTBL_KEY_OK;
      case BUZZTYPE_FLOAT: {
         buzz_float_t f = k->u.f;
         if(f != f) return BUZZTBL_KEY_NAN;
         if(f >= -2147483648.0 && f < 2147483648.0 && f == (buzz_float_t)(int32_t)f) {
            *k = buzzval_int((int32_t)f);
         }
         return BUZZTBL_KEY_OK;
      }
      default:
         return BUZZTBL_KEY_BAD;
   }
}

/****************************************/
/****************************************/

/* Fills the index from the entries; icap must be set and the index allocated */
static void buzztbl_reindex(buzztbl_int_t* t) {
   memset(t->index, 0, t->icap * sizeof(uint32_t));
   uint32_t mask = t->icap - 1;
   for(uint32_t i = 0; i < t->nslots; ++i) {
      if(t->entries[i].key.type == BUZZTYPE_NIL) continue;
      uint32_t s = buzztbl_hash(t->entries[i].key) & mask;
      while(t->index[s]) s = (s + 1) & mask;
      t->index[s] = i + 1;
   }
}

/* Index size for a capacity: at most half full */
static inline uint32_t buzztbl_icap_for(uint32_t cap) {
   uint32_t n = 8;
   while(n < cap * 2) n *= 2;
   return n;
}

/* Gives the table an index. Returns the bytes allocated. */
static int64_t buzztbl_make_index(buzztbl_int_t* t) {
   uint32_t old = t->icap;
   t->icap = buzztbl_icap_for(t->cap);
   free(t->index);
   t->index = (uint32_t*)malloc(t->icap * sizeof(uint32_t));
   buzztbl_reindex(t);
   return ((int64_t)t->icap - old) * (int64_t)sizeof(uint32_t);
}

/* Removes the holes, keeping the order */
static void buzztbl_compact(buzztbl_int_t* t) {
   uint32_t j = 0;
   for(uint32_t i = 0; i < t->nslots; ++i) {
      if(t->entries[i].key.type != BUZZTYPE_NIL) {
         if(i != j) t->entries[j] = t->entries[i];
         ++j;
      }
   }
   t->nslots = j;
}

/* Makes room for one more entry. Returns the bytes allocated or freed. */
static int64_t buzztbl_grow(buzztbl_int_t* t) {
   int64_t bytes = 0;
   /* Many holes and nobody iterating: compact instead of growing */
   if(t->iters == 0 && t->nslots - t->pub.size >= t->nslots / 4 && t->nslots > 0 &&
      t->nslots - t->pub.size > 0) {
      buzztbl_compact(t);
      if(t->icap) buzztbl_reindex(t);
      if(t->nslots < t->cap) return 0;
   }
   uint32_t ncap = t->cap ? t->cap * 2 : BUZZTBL_MINCAP;
   t->entries = (buzztbl_entry_t*)realloc(t->entries, ncap * sizeof(buzztbl_entry_t));
   bytes += ((int64_t)ncap - t->cap) * (int64_t)sizeof(buzztbl_entry_t);
   t->cap = ncap;
   if(t->icap && t->icap < buzztbl_icap_for(ncap)) bytes += buzztbl_make_index(t);
   return bytes;
}

/****************************************/
/****************************************/

/* Position of key k in the entries, or -1 */
static inline int64_t buzztbl_pos(buzztbl_int_t* t, buzzval_t k) {
   if(t->icap == 0) {
      /* Array: entry i has key i */
      if(k.type == BUZZTYPE_INT && k.u.i >= 0 && (uint32_t)k.u.i < t->nslots)
         return k.u.i;
      return -1;
   }
   uint32_t mask = t->icap - 1;
   uint32_t s = buzztbl_hash(k) & mask;
   while(t->index[s]) {
      uint32_t e = t->index[s] - 1;
      if(buzztbl_samekey(t->entries[e].key, k)) return e;
      s = (s + 1) & mask;
   }
   return -1;
}

buzzval_t* buzztbl_find(buzztbl_int_t* t, buzzval_t k) {
   int64_t e = buzztbl_pos(t, k);
   return e < 0 ? NULL : &t->entries[e].value;
}

/****************************************/
/****************************************/

int64_t buzztbl_set(buzztbl_int_t* t, buzzval_t k, buzzval_t v) {
   int64_t bytes = 0;
   int64_t e = buzztbl_pos(t, k);
   if(e >= 0) {
      if(v.type != BUZZTYPE_NIL) {
         t->entries[e].value = v;
         return 0;
      }
      /* Remove: the last entry of an array goes away, any other leaves a hole */
      --t->pub.size;
      if(t->icap == 0 && (uint32_t)e == t->nslots - 1) {
         --t->nslots;
         return 0;
      }
      if(t->icap == 0) bytes += buzztbl_make_index(t);
      t->entries[e].key = buzzval_nil();
      t->entries[e].value = buzzval_nil();
      if(t->pub.size == 0 && t->iters == 0) {
         /* Empty: start again as an array */
         t->nslots = 0;
         bytes -= (int64_t)t->icap * (int64_t)sizeof(uint32_t);
         free(t->index);
         t->index = NULL;
         t->icap = 0;
      }
      return bytes;
   }
   /* Not found */
   if(v.type == BUZZTYPE_NIL) return 0;
   /* Stays an array only if the key is the next position */
   if(t->icap == 0 &&
      !(k.type == BUZZTYPE_INT && (uint32_t)k.u.i == t->nslots && k.u.i >= 0)) {
      if(t->cap == 0) bytes += buzztbl_grow(t);
      bytes += buzztbl_make_index(t);
   }
   if(t->nslots == t->cap) bytes += buzztbl_grow(t);
   uint32_t pos = t->nslots++;
   t->entries[pos].key = k;
   t->entries[pos].value = v;
   ++t->pub.size;
   if(t->icap) {
      uint32_t mask = t->icap - 1;
      uint32_t s = buzztbl_hash(k) & mask;
      while(t->index[s]) s = (s + 1) & mask;
      t->index[s] = pos + 1;
   }
   return bytes;
}

/****************************************/
/****************************************/
