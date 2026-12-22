#include "buzzheap.h"
#include "buzzvm_int.h"
#include <stdio.h>
#include <stdlib.h>

/*
 * Heap objects are in a linked list. The collector marks what the roots
 * reach, with a list of objects still to scan instead of recursion, then
 * frees the rest. It runs when the bytes allocated since the last collection
 * pass a threshold, and only between two instructions (see buzzvm_run()).
 */

/* Collect when the heap is this big, at least */
#define BUZZHEAP_MIN_THRESHOLD (64 * 1024)

/****************************************/
/****************************************/

void buzzheap_pin(buzzvm_t vm, buzzobj_t o) {
   buzzvm_int_t* v = VMI(vm);
   if(v->npins == v->pincap) {
      v->pincap = v->pincap ? v->pincap * 2 : 64;
      v->pins = (buzzobj_t*)realloc(v->pins, v->pincap * sizeof(buzzobj_t));
   }
   v->pins[v->npins++] = o;
}

void* buzzheap_alloc(buzzvm_t vm,
                     uint16_t type,
                     size_t size) {
   buzzvm_int_t* v = VMI(vm);
   buzzhobj_t* h = (buzzhobj_t*)calloc(1, size);
   h->gc.next = v->objs;
   h->gc.serial = ++v->serial;
   h->gc.size = (uint32_t)size;
   h->obj.o.type = type;
   h->obj.o.marker = BUZZOBJ_WHITE;
   v->objs = &h->gc;
   buzzheap_account(vm, size);
   return h;
}

buzzobj_t buzzheap_newtable(buzzvm_t vm) {
   buzztblobj_t* t = (buzztblobj_t*)buzzheap_alloc(vm, BUZZTYPE_TABLE, sizeof(buzztblobj_t));
   buzztbl_init(&t->tbl);
   t->obj.t.value = &t->tbl.pub;
   return &t->obj;
}

buzzobj_t buzzheap_newclosure(buzzvm_t vm,
                              int32_t ref,
                              uint8_t isnative,
                              uint32_t ncaps) {
   buzzclo_t* c = (buzzclo_t*)buzzheap_alloc(vm, BUZZTYPE_CLOSURE,
                                             sizeof(buzzclo_t) + ncaps * sizeof(buzzval_t));
   c->obj.c.value.ref = ref;
   c->obj.c.value.isnative = isnative;
   c->obj.c.value.ncaps = ncaps;
   c->fn = BUZZCLO_NOFN;
   if(isnative) {
      buzzvm_int_t* v = VMI(vm);
      for(uint32_t f = 0; f < v->bc.nfuns; ++f) {
         if(v->bc.funs[f].entry == (uint32_t)ref) {
            c->fn = f;
            break;
         }
      }
   }
   for(uint32_t i = 0; i < ncaps; ++i) c->caps[i] = buzzval_nil();
   return &c->obj;
}

buzzobj_t buzzheap_copyclosure(buzzvm_t vm,
                               buzzobj_t o) {
   uint32_t ncaps = o->c.value.ncaps;
   buzzclo_t* c = (buzzclo_t*)buzzheap_alloc(vm, BUZZTYPE_CLOSURE,
                                             sizeof(buzzclo_t) + ncaps * sizeof(buzzval_t));
   c->obj.c.value = o->c.value;
   c->fn = buzzclo_of(o)->fn;
   memcpy(c->caps, buzzclo_of(o)->caps, ncaps * sizeof(buzzval_t));
   return &c->obj;
}

buzzobj_t buzzheap_newcell(buzzvm_t vm,
                           buzzval_t v) {
   buzzcell_t* c = (buzzcell_t*)buzzheap_alloc(vm, BUZZTYPE_CELL, sizeof(buzzcell_t));
   c->val = v;
   return &c->obj;
}

buzzobj_t buzzheap_newobj(buzzvm_t vm,
                          uint16_t type) {
   buzzobj_t o;
   switch(type) {
      case BUZZTYPE_TABLE:
         o = buzzheap_newtable(vm);
         break;
      case BUZZTYPE_CLOSURE:
         o = buzzheap_newclosure(vm, 0, 0, 1);
         break;
      case BUZZTYPE_NIL:
      case BUZZTYPE_INT:
      case BUZZTYPE_FLOAT:
      case BUZZTYPE_STRING:
      case BUZZTYPE_USERDATA:
         o = &((buzzhobj_t*)buzzheap_alloc(vm, type, sizeof(buzzhobj_t)))->obj;
         break;
      default:
         fprintf(stderr, "[BUG] %s:%d: buzzheap_newobj() with type %u\n", __FILE__, __LINE__, type);
         abort();
   }
   buzzheap_pin(vm, o);
   return o;
}

buzzobj_t buzzheap_keep(buzzvm_t vm,
                        buzzobj_t o) {
   if(o->o.marker != BUZZOBJ_SCRATCH) return o;
   buzzobj_t x = buzzheap_newobj(vm, o->o.type);
   if(o->o.type == BUZZTYPE_INT) x->i.value = o->i.value;
   else if(o->o.type == BUZZTYPE_FLOAT) x->f.value = o->f.value;
   return x;
}

/****************************************/
/****************************************/

/*
 * Cloning. A map from original tables to their clones makes each table be
 * cloned once, which handles shared tables and cycles; a list of the tables
 * still to fill replaces recursion.
 */

struct clonemap_s {
   buzzobj_t* keys;
   buzzobj_t* vals;
   uint32_t cap, n;
};

static inline uint32_t clonemap_slot(buzzobj_t o, uint32_t mask) {
   uintptr_t p = (uintptr_t)o;
   p ^= p >> 17;
   p *= 0x9E3779B97F4A7C15ull;
   return (uint32_t)(p >> 32) & mask;
}

static buzzobj_t clonemap_get(struct clonemap_s* m, buzzobj_t k) {
   uint32_t s = clonemap_slot(k, m->cap - 1);
   while(m->keys[s]) {
      if(m->keys[s] == k) return m->vals[s];
      s = (s + 1) & (m->cap - 1);
   }
   return NULL;
}

static void clonemap_put(struct clonemap_s* m, buzzobj_t k, buzzobj_t v) {
   if(2 * (m->n + 1) > m->cap) {
      struct clonemap_s n = { calloc(m->cap * 2, sizeof(buzzobj_t)), calloc(m->cap * 2, sizeof(buzzobj_t)), m->cap * 2, 0 };
      for(uint32_t i = 0; i < m->cap; ++i)
         if(m->keys[i]) clonemap_put(&n, m->keys[i], m->vals[i]);
      free(m->keys);
      free(m->vals);
      *m = n;
   }
   uint32_t s = clonemap_slot(k, m->cap - 1);
   while(m->keys[s]) s = (s + 1) & (m->cap - 1);
   m->keys[s] = k;
   m->vals[s] = v;
   ++m->n;
}

struct clonework_s {
   buzzobj_t* src;
   uint32_t n, cap;
};

static buzzobj_t buzzheap_clone_closure(buzzvm_t vm, buzzobj_t o, struct clonemap_s* m) {
   /* The captured variables are shared, as with any copy of a function */
   buzzobj_t x = buzzheap_copyclosure(vm, o);
   buzzclo_t* cx = buzzclo_of(x);
   /* A method of a table being cloned works on the clone */
   if(m && cx->caps[0].type == BUZZTYPE_TABLE) {
      buzzobj_t t = clonemap_get(m, cx->caps[0].u.o);
      if(t) cx->caps[0] = buzzval_obj(t);
   }
   return x;
}

static buzzobj_t buzzheap_clone_userdata(buzzvm_t vm, buzzobj_t o) {
   buzzobj_t x = &((buzzhobj_t*)buzzheap_alloc(vm, BUZZTYPE_USERDATA, sizeof(buzzhobj_t)))->obj;
   x->u.destroy = o->u.destroy;
   x->u.clone   = o->u.clone;
   x->u.value   = o->u.clone ? o->u.clone(o->u.value) : o->u.value;
   return x;
}

/* Clone of a value inside a table */
static buzzval_t buzzheap_clone_val(buzzvm_t vm, buzzval_t v,
                                    struct clonemap_s* m, struct clonework_s* w) {
   switch(v.type) {
      case BUZZTYPE_TABLE: {
         buzzobj_t x = clonemap_get(m, v.u.o);
         if(!x) {
            x = buzzheap_newtable(vm);
            clonemap_put(m, v.u.o, x);
            if(w->n == w->cap) {
               w->cap = w->cap ? w->cap * 2 : 16;
               w->src = (buzzobj_t*)realloc(w->src, w->cap * sizeof(buzzobj_t));
            }
            w->src[w->n++] = v.u.o;
         }
         return buzzval_obj(x);
      }
      case BUZZTYPE_CLOSURE:
         return buzzval_obj(buzzheap_clone_closure(vm, v.u.o, m));
      case BUZZTYPE_USERDATA:
         return buzzval_obj(buzzheap_clone_userdata(vm, v.u.o));
      default:
         return v;
   }
}

buzzobj_t buzzheap_clone(buzzvm_t vm,
                         const buzzobj_t o) {
   switch(o->o.type) {
      case BUZZTYPE_NIL:
      case BUZZTYPE_INT:
      case BUZZTYPE_FLOAT: {
         buzzobj_t x = buzzheap_newobj(vm, o->o.type);
         if(o->o.type == BUZZTYPE_INT) x->i.value = o->i.value;
         else if(o->o.type == BUZZTYPE_FLOAT) x->f.value = o->f.value;
         return x;
      }
      case BUZZTYPE_STRING: {
         buzzobj_t s = buzzstrman_obj(vm->strings, o->s.value.sid);
         return s ? s : buzzstrman_intern(vm->strings, o->s.value.str, 0);
      }
      case BUZZTYPE_USERDATA: {
         buzzobj_t x = buzzheap_clone_userdata(vm, o);
         buzzheap_pin(vm, x);
         return x;
      }
      case BUZZTYPE_CLOSURE: {
         buzzobj_t x = buzzheap_clone_closure(vm, o, NULL);
         buzzheap_pin(vm, x);
         return x;
      }
      case BUZZTYPE_TABLE: {
         struct clonemap_s m = { calloc(16, sizeof(buzzobj_t)), calloc(16, sizeof(buzzobj_t)), 16, 0 };
         struct clonework_s w = { NULL, 0, 0 };
         buzzval_t root = buzzheap_clone_val(vm, buzzval_obj(o), &m, &w);
         buzzheap_pin(vm, root.u.o);
         while(w.n > 0) {
            buzzobj_t src = w.src[--w.n];
            buzzobj_t dst = clonemap_get(&m, src);
            buzztbl_int_t* st = buzztbl_int(src);
            buzztbl_int_t* dt = buzztbl_int(dst);
            uint32_t end = buzztbl_iter_begin(st);
            for(uint32_t i = 0; i < end && i < st->nslots; ++i) {
               if(st->entries[i].key.type == BUZZTYPE_NIL) continue;
               buzzval_t k = st->entries[i].key;
               buzzval_t v = buzzheap_clone_val(vm, st->entries[i].value, &m, &w);
               buzzheap_account(vm, buzztbl_set(dt, k, v));
            }
            buzztbl_iter_end(st);
         }
         free(w.src);
         free(m.keys);
         free(m.vals);
         return root.u.o;
      }
      default:
         fprintf(stderr, "[BUG] %s:%d: Clone for Buzz object type %d\n", __FILE__, __LINE__, o->o.type);
         abort();
   }
}

/****************************************/
/****************************************/

/*
 * Marking. Gray objects (marked, not scanned yet) wait in a list.
 */

static inline void buzzheap_gray(buzzvm_t vm, buzzobj_t o) {
   buzzvm_int_t* v = VMI(vm);
   if(v->ngray == v->graycap) {
      v->graycap = v->graycap ? v->graycap * 2 : 256;
      v->gray = (buzzobj_t*)realloc(v->gray, v->graycap * sizeof(buzzobj_t));
   }
   v->gray[v->ngray++] = o;
}

void buzzheap_obj_mark(buzzobj_t o,
                       buzzvm_t vm) {
   if(!o) return;
   uint16_t m = o->o.marker;
   if(m == BUZZOBJ_BLACK || m == BUZZOBJ_SCRATCH || m == BUZZOBJ_STATIC) return;
   if(o->o.type == BUZZTYPE_STRING) {
      if(buzzstrman_owns(vm->strings, o)) {
         o->o.marker = BUZZOBJ_BLACK;
         return;
      }
      /* A string object made with buzzheap_newobj(): keep its string too */
      buzzstrman_gc_mark(vm->strings, o->s.value.sid);
   }
   o->o.marker = BUZZOBJ_BLACK;
   if(o->o.type == BUZZTYPE_TABLE || o->o.type == BUZZTYPE_CLOSURE || o->o.type == BUZZTYPE_CELL)
      buzzheap_gray(vm, o);
}

void buzzheap_mark_val(buzzvm_t vm, buzzval_t v) {
   if(v.type >= BUZZTYPE_STRING) buzzheap_obj_mark(v.u.o, vm);
}

static void buzzheap_scan(buzzvm_t vm, buzzobj_t o) {
   if(o->o.type == BUZZTYPE_TABLE) {
      buzztbl_int_t* t = buzztbl_int(o);
      for(uint32_t i = 0; i < t->nslots; ++i) {
         buzzheap_mark_val(vm, t->entries[i].key);
         buzzheap_mark_val(vm, t->entries[i].value);
      }
   }
   else if(o->o.type == BUZZTYPE_CELL) {
      buzzheap_mark_val(vm, buzzcell_of(o)->val);
   }
   else {
      buzzclo_t* c = buzzclo_of(o);
      for(uint32_t i = 0; i < o->c.value.ncaps; ++i)
         buzzheap_mark_val(vm, c->caps[i]);
   }
}

void buzzheap_darrayobj_mark(uint32_t pos, void* data, void* params) {
   buzzheap_obj_mark(*(buzzobj_t*)data, (buzzvm_t)params);
}

void buzzheap_dictobj_mark(const void* key, void* data, void* params) {
   buzzheap_obj_mark(*(buzzobj_t*)key, params);
   buzzheap_obj_mark(*(buzzobj_t*)data, params);
}

void buzzheap_vstigobj_mark(const void* key, void* data, void* params) {
   buzzheap_obj_mark((*(buzzobj_t*)key), params);
   buzzheap_obj_mark((*(buzzvstig_elem_t*)data)->data, params);
}

static void buzzheap_vstig_mark(const void* key, void* data, void* params) {
   buzzvstig_t vstig = *(buzzvstig_t*)data;
   buzzheap_obj_mark(vstig->onconflict, params);
   buzzheap_obj_mark(vstig->onconflictlost, params);
   buzzvstig_foreach_elem(vstig, buzzheap_vstigobj_mark, params);
}

static void buzzheap_listener_mark(const void* key, void* data, void* params) {
   buzzstrman_gc_mark(((buzzvm_t)params)->strings, *(uint32_t*)key);
   buzzheap_obj_mark(*(buzzobj_t*)data, params);
}

/****************************************/
/****************************************/

static void buzzheap_free_obj(buzzgc_t* g) {
   buzzhobj_t* h = (buzzhobj_t*)g;
   if(h->obj.o.type == BUZZTYPE_TABLE)
      buzztbl_free(buzztbl_int(&h->obj));
   else if(h->obj.o.type == BUZZTYPE_USERDATA && h->obj.u.destroy)
      h->obj.u.destroy(h->obj.u.value);
   free(h);
}

void buzzheap_collect(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   uint32_t i;
   /* Roots: operands, local variables, running functions */
   for(i = 0; i < v->sp; ++i) buzzheap_mark_val(vm, v->stack[i]);
   for(i = 0; i < v->lp; ++i) buzzheap_mark_val(vm, v->locals[i]);
   for(i = 0; i < v->nframes; ++i) buzzheap_obj_mark(v->frames[i].closure, vm);
   /* Global variables and their names */
   for(i = 0; i < v->gcap; ++i) {
      if(v->globals[i].type != BUZZTYPE_NIL) {
         buzzstrman_gc_mark(vm->strings, i);
         buzzheap_mark_val(vm, v->globals[i]);
      }
   }
   /* Objects handed to C code */
   for(i = 0; i < v->npins; ++i) buzzheap_obj_mark(v->pins[i], vm);
   /* Swarm data */
   buzzdict_foreach(v->vstigs, buzzheap_vstig_mark, vm);
   buzzdict_foreach(v->listeners, buzzheap_listener_mark, vm);
   buzzoutmsg_gc(vm);
   /* Scan what was reached */
   while(v->ngray > 0) buzzheap_scan(vm, v->gray[--v->ngray]);
   /* Free the rest */
   buzzgc_t** p = &v->objs;
   size_t bytes = 0;
   while(*p) {
      buzzgc_t* g = *p;
      buzzhobj_t* h = (buzzhobj_t*)g;
      if(h->obj.o.marker == BUZZOBJ_BLACK) {
         h->obj.o.marker = BUZZOBJ_WHITE;
         bytes += g->size;
         if(h->obj.o.type == BUZZTYPE_TABLE) bytes += buzztbl_bytes(buzztbl_int(&h->obj));
         p = &g->next;
      }
      else {
         *p = g->next;
         buzzheap_free_obj(g);
      }
   }
   buzzstrman_gc_prune(vm->strings);
   /* Next collection */
   v->bytes = bytes;
   size_t live = bytes + buzzstrman_bytes(vm->strings);
   v->threshold = 2 * live > BUZZHEAP_MIN_THRESHOLD ? 2 * live : BUZZHEAP_MIN_THRESHOLD;
   v->gcpending = 0;
}

void buzzheap_gc(struct buzzvm_s* vm) {
   buzzvm_int_t* v = VMI(vm);
   if(v->gcpending || v->bytes + buzzstrman_bytes(vm->strings) > v->threshold)
      buzzheap_collect(vm);
}

void buzzheap_free_all(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   while(v->objs) {
      buzzgc_t* g = v->objs;
      v->objs = g->next;
      buzzheap_free_obj(g);
   }
   v->bytes = 0;
}

/****************************************/
/****************************************/
