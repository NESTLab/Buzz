#include "buzzvm_int.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/****************************************/
/****************************************/

const char *buzztype_desc[] = { "nil", "integer", "float", "string", "table", "closure", "userdata", "cell" };

/* Deepest table that a message may hold */
#define BUZZTYPE_MAX_DEPTH 100

/****************************************/
/****************************************/

/*
 * Objects made by buzzobj_new() live outside any VM: the collector never
 * sees them, and buzzobj_destroy() frees them.
 */

buzzobj_t buzzobj_new(uint16_t type) {
   buzzobj_t o;
   if(type == BUZZTYPE_TABLE) {
      buzztblobj_t* t = (buzztblobj_t*)calloc(1, sizeof(buzztblobj_t));
      buzztbl_init(&t->tbl);
      t->obj.t.value = &t->tbl.pub;
      o = &t->obj;
   }
   else if(type == BUZZTYPE_CLOSURE) {
      buzzclo_t* c = (buzzclo_t*)calloc(1, sizeof(buzzclo_t) + sizeof(buzzval_t));
      c->obj.c.value.ncaps = 1;
      c->caps[0] = buzzval_nil();
      o = &c->obj;
   }
   else {
      o = &((buzzhobj_t*)calloc(1, sizeof(buzzhobj_t)))->obj;
   }
   o->o.type = type;
   o->o.marker = BUZZOBJ_STATIC;
   return o;
}

void buzzobj_destroy(buzzobj_t* o) {
   if((*o)->o.marker == BUZZOBJ_STATIC) {
      if(buzzobj_istable(*o))
         buzztbl_free(buzztbl_int(*o));
      else if(buzzobj_isuserdata(*o) && (*o)->u.destroy)
         (*o)->u.destroy((*o)->u.value);
      free(buzzhobj_of(*o));
   }
   /* Objects of a VM belong to its collector */
   *o = NULL;
}

/****************************************/
/****************************************/

/* A value for an object, without a VM: numbers by value, the rest by pointer */
static buzzval_t buzzobj_val(const buzzobj_t o) {
   switch(o->o.type) {
      case BUZZTYPE_NIL:   return buzzval_nil();
      case BUZZTYPE_INT:   return buzzval_int(o->i.value);
      case BUZZTYPE_FLOAT: return buzzval_float(o->f.value);
      default:             return buzzval_obj(o);
   }
}

uint32_t buzzobj_hash(const buzzobj_t o) {
   switch(o->o.type) {
      case BUZZTYPE_NIL: {
         return 0;
      }
      case BUZZTYPE_INT: {
         return buzzdict_int32keyhash(&(o->i.value));
      }
      case BUZZTYPE_FLOAT: {
         buzz_float_t f = o->f.value;
         int32_t x = (f == f && f > -2147483648.0 && f < 2147483648.0) ? (int32_t)f : 0;
         return buzzdict_int32keyhash(&x);
      }
      case BUZZTYPE_STRING: {
         return buzzdict_strkeyhash(&(o->s.value.str));
      }
      case BUZZTYPE_TABLE: {
         uint32_t p = buzzobj_serial(o);
         if(!p) p = (uint32_t)(uintptr_t)o;
         return buzzdict_uint32keyhash(&p);
      }
      case BUZZTYPE_USERDATA: {
         uint32_t p = (uint32_t)(uintptr_t)(o->u.value);
         return buzzdict_uint32keyhash(&p);
      }
      case BUZZTYPE_CLOSURE: {
         uint32_t p = (uint32_t)o->c.value.ref * 2 + o->c.value.isnative;
         return buzzdict_uint32keyhash(&p);
      }
      default:
         fprintf(stderr, "[BUG] %s:%d: Hash for Buzz object type %d\n", __FILE__, __LINE__, o->o.type);
         abort();
   }
}

/****************************************/
/****************************************/

int buzzobj_eq(const buzzobj_t a,
               const buzzobj_t b) {
   /* Make sure the type is the same */
   if(a->o.type != b->o.type) return 0;
   return buzzval_eq(buzzobj_val(a), buzzobj_val(b));
}

/****************************************/
/****************************************/

int buzzobj_cmp(const buzzobj_t a,
                const buzzobj_t b) {
   int c = buzzval_cmp(buzzobj_val(a), buzzobj_val(b));
   if(c >= -1 && c <= 1) return c;
   /* NaN, or types that have no order: order by type, then by creation */
   if(a->o.type != b->o.type) return a->o.type < b->o.type ? -1 : 1;
   if(a == b) return 0;
   if(a->o.type == BUZZTYPE_FLOAT) {
      int an = a->f.value != a->f.value, bn = b->f.value != b->f.value;
      return an == bn ? 0 : (an ? 1 : -1);
   }
   return buzzobj_serial(a) < buzzobj_serial(b) ? -1 : (buzzobj_serial(a) > buzzobj_serial(b) ? 1 : 0);
}

/****************************************/
/****************************************/

int buzzobj_type(buzzvm_t vm) {
   /* Get parameter */
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   uint16_t t = buzzvm_stack_type(vm, 1);
   buzzvm_pop(vm);
   /* Return a string with the type */
   buzzvm_pushs(vm, buzzvm_string_register(vm, buzztype_desc[t], 0));
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

int buzzobj_int(struct buzzvm_s* vm) {
   /* Get float parameter and make sure it's a float */
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   buzzvm_type_assert_number(vm, 1);
   if(buzzvm_stack_type(vm, 1) == BUZZTYPE_FLOAT) {
      buzz_float_t f = buzzvm_stack_float(vm, 1);
      int32_t i;
      if(f != f) i = 0;
      else if(f >= 2147483647.0) i = INT32_MAX;
      else if(f <= -2147483648.0) i = INT32_MIN;
      else i = (int32_t)f;
      buzzvm_pop(vm);
      buzzvm_pushi(vm, i);
   }
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

int buzzobj_float(struct buzzvm_s* vm) {
   /* Get int parameter and make sure it's an int */
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   buzzvm_type_assert_number(vm, 1);
   if(buzzvm_stack_type(vm, 1) == BUZZTYPE_INT) {
      int32_t i = buzzvm_stack_int(vm, 1);
      buzzvm_pop(vm);
      buzzvm_pushf(vm, (float)i);
   }
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

int buzzobj_clone(buzzvm_t vm) {
   /* Get parameter */
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   buzzobj_t o = buzzvm_stack_at(vm, 1);
   buzzvm_pop(vm);
   /* Return a clone of the object */
   buzzvm_push(vm, buzzheap_clone(vm, o));
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

int buzzobj_size(buzzvm_t vm) {
   /* Get table parameter and make sure it's a table */
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_TABLE);
   buzzobj_t t = buzzvm_stack_at(vm, 1);
   buzzvm_pop(vm);
   buzzvm_pushi(vm, buzzdict_size(t->t.value));
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

/*
 * foreach, map, reduce and filter visit the entries the table has when they
 * start, in order. Entries removed on the way are skipped, and entries added
 * on the way are not visited.
 */

/* Gets the table and the closure of foreach(t, f) and similar; leaves them on the stack */
static int buzzobj_table_and_closure(buzzvm_t vm) {
   buzzvm_lload(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_TABLE);
   buzzvm_lload(vm, 2);
   buzzvm_type_assert(vm, 1, BUZZTYPE_CLOSURE);
   return vm->state;
}

/*
 * Calls f(key, value[, accum]) for each entry of t. t is at stack position
 * tpos, f at fpos. If result is set, it gets what fun() decides.
 */
typedef void (*buzzobj_visit_f)(buzzvm_t vm, buzzval_t key, buzzval_t value, buzzval_t ret, buzzval_t* result);

static void buzzobj_visit(buzzvm_t vm, uint32_t tpos, uint32_t fpos, int haveaccum, buzzobj_visit_f fun, buzzval_t* result) {
   buzzval_t t = buzzvm_stack_val(vm, tpos);
   buzztbl_int_t* tb = buzztbl_int(t.u.o);
   uint32_t end = buzztbl_iter_begin(tb);
   for(uint32_t i = 0; i < end && i < tb->nslots && vm->state == BUZZVM_STATE_READY; ++i) {
      buzztbl_entry_t e = tb->entries[i];
      if(e.key.type == BUZZTYPE_NIL) continue;
      /* The accumulator, if any, is on the top of the stack */
      buzzval_t accum = buzzval_nil();
      if(haveaccum) {
         accum = buzzvm_stack_val(vm, 1);
         buzzvm_pop(vm);
      }
      buzzvm_pushv(vm, buzzvm_stack_val(vm, fpos - (haveaccum ? 1 : 0)));
      buzzvm_pushv(vm, e.key);
      buzzvm_pushv(vm, e.value);
      if(haveaccum) buzzvm_pushv(vm, accum);
      if(buzzvm_closure_call(vm, haveaccum ? 3 : 2) != BUZZVM_STATE_READY) break;
      if(fun) fun(vm, e.key, e.value, buzzvm_stack_val(vm, 1), result);
      if(!haveaccum) buzzvm_pop(vm);
   }
   buzztbl_iter_end(tb);
}

int buzzobj_foreach(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 2);
   if(buzzobj_table_and_closure(vm) != BUZZVM_STATE_READY) return vm->state;
   buzzobj_visit(vm, 2, 1, 0, NULL, NULL);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   return buzzvm_ret0(vm);
}

/****************************************/
/****************************************/

static void buzzobj_map_entry(buzzvm_t vm, buzzval_t key, buzzval_t value, buzzval_t ret, buzzval_t* result) {
   buzzheap_account(vm, buzztbl_set(buzztbl_int(result->u.o), key, ret));
}

int buzzobj_map(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 2);
   if(buzzobj_table_and_closure(vm) != BUZZVM_STATE_READY) return vm->state;
   /* Create a table as the return value */
   buzzval_t r = buzzval_obj(buzzheap_newtable(vm));
   buzzvm_pushv(vm, r);
   buzzobj_visit(vm, 3, 2, 0, buzzobj_map_entry, &r);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

int buzzobj_reduce(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 3);
   if(buzzobj_table_and_closure(vm) != BUZZVM_STATE_READY) return vm->state;
   /* The accumulator goes on the top of the stack, and stays there */
   buzzvm_lload(vm, 3);
   buzzobj_visit(vm, 3, 2, 1, NULL, NULL);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

static void buzzobj_filter_entry(buzzvm_t vm, buzzval_t key, buzzval_t value, buzzval_t ret, buzzval_t* result) {
   if(buzzval_istrue(ret))
      buzzheap_account(vm, buzztbl_set(buzztbl_int(result->u.o), key, value));
}

int buzzobj_filter(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 2);
   if(buzzobj_table_and_closure(vm) != BUZZVM_STATE_READY) return vm->state;
   /* Create a table as the return value */
   buzzval_t r = buzzval_obj(buzzheap_newtable(vm));
   buzzvm_pushv(vm, r);
   buzzobj_visit(vm, 3, 2, 0, buzzobj_filter_entry, &r);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

static void buzzobj_serialize_val(buzzdarray_t buf, buzzval_t v) {
   buzzmsg_serialize_u8(buf, (uint8_t)v.type);
   switch(v.type) {
      case BUZZTYPE_NIL: {
         break;
      }
      case BUZZTYPE_INT: {
         buzzmsg_serialize_u32(buf, (uint32_t)v.u.i);
         break;
      }
      case BUZZTYPE_FLOAT: {
         buzzmsg_serialize_float(buf, (float)v.u.f);
         break;
      }
      case BUZZTYPE_STRING: {
         buzzmsg_serialize_string(buf, v.u.o->s.value.str);
         break;
      }
      case BUZZTYPE_TABLE: {
         buzztbl_int_t* t = buzztbl_int(v.u.o);
         buzzmsg_serialize_u8(buf, (uint8_t)t->pub.size);
         for(uint32_t i = 0; i < t->nslots; ++i) {
            if(t->entries[i].key.type == BUZZTYPE_NIL) continue;
            buzzobj_serialize_val(buf, t->entries[i].key);
            buzzobj_serialize_val(buf, t->entries[i].value);
         }
         break;
      }
      case BUZZTYPE_CLOSURE: {
         /*
          * Only functions without values of their own can be sent: their
          * code is all there is to them. See also D26 in the rewrite plan.
          */
         if(v.u.o->c.value.ncaps == 1) {
            buzzmsg_serialize_u8(buf, v.u.o->c.value.isnative);
            buzzmsg_serialize_u32(buf, (uint32_t)v.u.o->c.value.ref);
         }
         else {
            fprintf(stderr, "[TODO] %s:%d: can't serialize a nested closure\n", __FILE__, __LINE__);
         }
         break;
      }
      default:
         fprintf(stderr, "[TODO] %s:%d Can't serialize an object of type %s\n", __FILE__, __LINE__, buzztype_desc[v.type]);
   }
}

void buzzobj_serialize(buzzdarray_t buf,
                       const buzzobj_t data) {
   buzzobj_serialize_val(buf, buzzobj_val(data));
}

/****************************************/
/****************************************/

static int64_t buzzobj_deserialize_val(buzzval_t* data,
                                       buzzdarray_t buf,
                                       int64_t p,
                                       buzzvm_t vm,
                                       uint32_t depth) {
   uint8_t type;
   p = buzzmsg_deserialize_u8(&type, buf, p);
   if(p < 0) return -1;
   switch(type) {
      case BUZZTYPE_NIL: {
         *data = buzzval_nil();
         return p;
      }
      case BUZZTYPE_INT: {
         uint32_t x;
         p = buzzmsg_deserialize_u32(&x, buf, p);
         *data = buzzval_int((int32_t)x);
         return p;
      }
      case BUZZTYPE_FLOAT: {
         float x;
         p = buzzmsg_deserialize_float(&x, buf, p);
         *data = buzzval_float(x);
         return p;
      }
      case BUZZTYPE_STRING: {
         char* str;
         p = buzzmsg_deserialize_string(&str, buf, p);
         if(p < 0) return -1;
         *data = buzzval_obj(buzzstrman_intern(vm->strings, str, 0));
         free(str);
         return p;
      }
      case BUZZTYPE_TABLE: {
         if(depth >= BUZZTYPE_MAX_DEPTH) return -1;
         uint8_t size;
         p = buzzmsg_deserialize_u8(&size, buf, p);
         if(p < 0) return -1;
         buzzobj_t t = buzzheap_newobj(vm, BUZZTYPE_TABLE);
         *data = buzzval_obj(t);
         for(uint16_t i = 0; i < size; ++i) {
            buzzval_t k, v;
            p = buzzobj_deserialize_val(&k, buf, p, vm, depth + 1);
            if(p < 0) return -1;
            p = buzzobj_deserialize_val(&v, buf, p, vm, depth + 1);
            if(p < 0) return -1;
            if(buzztbl_checkkey(&k) != BUZZTBL_KEY_OK) return -1;
            buzzheap_account(vm, buzztbl_set(buzztbl_int(t), k, v));
         }
         return p;
      }
      case BUZZTYPE_CLOSURE: {
         uint8_t isnative;
         uint32_t ref;
         p = buzzmsg_deserialize_u8(&isnative, buf, p);
         if(p < 0) return -1;
         p = buzzmsg_deserialize_u32(&ref, buf, p);
         if(p < 0) return -1;
         buzzobj_t c = buzzheap_newclosure(vm, (int32_t)ref, isnative ? 1 : 0, 1);
         buzzheap_pin(vm, c);
         *data = buzzval_obj(c);
         return p;
      }
      default:
         return -1;
   }
}

int64_t buzzobj_deserialize(buzzobj_t* data,
                            buzzdarray_t buf,
                            uint32_t pos,
                            struct buzzvm_s* vm) {
   buzzval_t v;
   int64_t p = buzzobj_deserialize_val(&v, buf, pos, vm, 0);
   if(p < 0) {
      *data = buzzheap_newobj(vm, BUZZTYPE_NIL);
      return -1;
   }
   /* The objects go into structures that outlast the current C function */
   *data = buzzheap_keep(vm, buzzvm_val2obj(vm, v));
   return p;
}

/****************************************/
/****************************************/

#define make_buzzobj_closure_is(TYPE, UTYPE)                        \
   int buzzobj_closure_is ## TYPE(buzzvm_t vm) {                    \
      /* Make sure there's a parameter */                           \
      buzzvm_lnum_assert(vm, 1);                                    \
      /* Get parameter */                                           \
      buzzvm_lload(vm, 1);                                          \
      /* Push return value */                                       \
      buzzvm_pushi(vm, buzzvm_stack_type(vm, 1) == BUZZTYPE_ ## UTYPE); \
      /* Return it */                                               \
      return buzzvm_ret1(vm);                                       \
   }

make_buzzobj_closure_is(nil, NIL);
make_buzzobj_closure_is(int, INT);
make_buzzobj_closure_is(float, FLOAT);
make_buzzobj_closure_is(string, STRING);
make_buzzobj_closure_is(table, TABLE);
make_buzzobj_closure_is(closure, CLOSURE);
make_buzzobj_closure_is(userdata, USERDATA);

/****************************************/
/****************************************/

#define function_register_base(FNAME)                                   \
   buzzvm_pushs(vm, buzzvm_string_register(vm, #FNAME, 1));             \
   buzzvm_pushcc(vm, buzzvm_function_register(vm, buzzobj_ ## FNAME));  \
   buzzvm_gstore(vm);

#define function_register_istype(FNAME)                                 \
   buzzvm_pushs(vm, buzzvm_string_register(vm, "is" #FNAME, 1));        \
   buzzvm_pushcc(vm, buzzvm_function_register(vm, buzzobj_closure_is ## FNAME)); \
   buzzvm_gstore(vm);

int buzzobj_register(struct buzzvm_s* vm) {
   function_register_base(type);
   function_register_base(int);
   function_register_base(float);
   function_register_base(clone);
   function_register_base(size);
   function_register_base(foreach);
   function_register_base(map);
   function_register_base(reduce);
   function_register_base(filter);
   function_register_istype(nil);
   function_register_istype(int);
   function_register_istype(float);
   function_register_istype(string);
   function_register_istype(table);
   function_register_istype(closure);
   function_register_istype(userdata);
   return vm->state;
}

/****************************************/
/****************************************/
