#include "buzzneighbors.h"
#include "buzzvm_int.h"
#include "buzzvm.h"
#include <stdlib.h>
#include <stdio.h>

/****************************************/
/****************************************/

#define POSES "poses"

/****************************************/
/****************************************/

/****************************************/
/****************************************/

#define function_register(TABLE, FNAME, FPOINTER)               \
   buzzvm_push(vm, (TABLE));                                    \
   buzzvm_pushs(vm, buzzvm_string_register(vm, (FNAME), 1));    \
   buzzvm_pushcc(vm, buzzvm_function_register(vm, (FPOINTER))); \
   buzzvm_tput(vm);

static int make_table(buzzvm_t vm, buzzobj_t* t) {
   /* Make new table */
   *t = buzzheap_newobj(vm, BUZZTYPE_TABLE);
   /* Add methods */
   function_register(*t, "get",     buzzneighbors_get);
   function_register(*t, "filter",  buzzneighbors_filter);
   function_register(*t, "kin",     buzzneighbors_kin);
   function_register(*t, "nonkin",  buzzneighbors_nonkin);
   function_register(*t, "foreach", buzzneighbors_foreach);
   function_register(*t, "map",     buzzneighbors_map);
   function_register(*t, "reduce",  buzzneighbors_reduce);
   function_register(*t, "count",   buzzneighbors_count);
   return vm->state;
}

/****************************************/
/****************************************/

int buzzneighbors_new(buzzvm_t vm) {
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   /* Make new table */
   buzzobj_t t;
   vm->state = make_table(vm, &t);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   /* Add extra methods */
   function_register(t, "broadcast", buzzneighbors_broadcast);
   function_register(t, "listen",    buzzneighbors_listen);
   function_register(t, "ignore",    buzzneighbors_ignore);
   /* Register table as global symbol */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "neighbors", 1));
   buzzvm_push(vm, t);
   buzzvm_gstore(vm);
   return vm->state;
}

/****************************************/
/****************************************/

int buzzneighbors_reset(buzzvm_t vm) {
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   /* Get "neighbors" table */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "neighbors", 1));
   buzzvm_gload(vm);
   buzzvm_type_assert(vm, 1, BUZZTYPE_TABLE);
   /* Make a new POSES table */
   buzzvm_pushs(vm, buzzvm_string_register(vm, POSES, 1));
   buzzvm_pusht(vm);
   buzzvm_tput(vm);
   return vm->state;
}

/****************************************/
/****************************************/

int buzzneighbors_add(buzzvm_t vm,
                      uint16_t robot,
                      float distance,
                      float azimuth,
                      float elevation) {
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   /* Get "neighbors" table */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "neighbors", 1));
   buzzvm_gload(vm);
   buzzvm_type_assert(vm, 1, BUZZTYPE_TABLE);
   buzzobj_t nbr = buzzvm_stack_at(vm, 1);
   /* Get POSES field */
   buzzvm_pushs(vm, buzzvm_string_register(vm, POSES, 1));
   buzzvm_tget(vm);
   if(buzzvm_stack_at(vm, 1)->o.type == BUZZTYPE_NIL) {
      /* Empty data, create a new table */
      buzzvm_pop(vm);
      buzzvm_push(vm, nbr);
      buzzvm_pushs(vm, buzzvm_string_register(vm, POSES, 1));
      buzzvm_pusht(vm);
      buzzobj_t data = buzzvm_stack_at(vm, 1);
      buzzvm_tput(vm);
      buzzvm_push(vm, data);
   }
   /* When we get here, the POSES table is on top of the stack */
   /* Push robot id */
   buzzvm_pushi(vm, robot);
   /* Create entry table */
   buzzobj_t entry = buzzheap_newobj(vm, BUZZTYPE_TABLE);
   /* Insert distance */
   buzzvm_push(vm, entry);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "distance", 1));
   buzzvm_pushf(vm, distance);
   buzzvm_tput(vm);
   /* Insert azimuth */
   buzzvm_push(vm, entry);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "azimuth", 1));
   buzzvm_pushf(vm, azimuth);
   buzzvm_tput(vm);
   /* Insert elevation */
   buzzvm_push(vm, entry);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "elevation", 1));
   buzzvm_pushf(vm, elevation);
   buzzvm_tput(vm);
   /* Save entry into data table */
   buzzvm_push(vm, entry);
   buzzvm_tput(vm);
   return vm->state;
}

/****************************************/
/****************************************/

int buzzneighbors_broadcast(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 2);
   /* Get value id argument */
   buzzvm_lload(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_STRING);
   /* Get value argument */
   buzzvm_lload(vm, 2);
   /* Queue a message with (value_id, value) */
   buzzoutmsg_queue_append_broadcast(
      vm,
      buzzvm_stack_at(vm, 2),
      buzzvm_stack_at(vm, 1));
   return buzzvm_ret0(vm);
}

/****************************************/
/****************************************/

int buzzneighbors_listen(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 2);
   /* Get value id argument */
   buzzvm_lload(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_STRING);
   /* Get listener argument */
   buzzvm_lload(vm, 2);
   buzzvm_type_assert(vm, 1, BUZZTYPE_CLOSURE);
   /* Install listener */
   uint32_t sid = buzzvm_stack_val(vm, 2).u.o->s.value.sid;
   buzzobj_t l = buzzvm_stack_val(vm, 1).u.o;
   buzzdict_set(VMI(vm)->listeners, &sid, &l);
   return buzzvm_ret0(vm);
}

/****************************************/
/****************************************/

int buzzneighbors_ignore(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 1);
   /* Get value id argument */
   buzzvm_lload(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_STRING);
   /* Remove listener */
   uint32_t sid = buzzvm_stack_val(vm, 1).u.o->s.value.sid;
   buzzdict_remove(VMI(vm)->listeners, &sid);
   return buzzvm_ret0(vm);
}

/****************************************/
/****************************************/

/*
 * Goes through the neighbors in the table data (rid -> pose), in order.
 * Entries added on the way are not visited.
 */

#define NBR_KIN     0 /* result[rid] = pose for the robots in the swarm */
#define NBR_NONKIN  1 /* result[rid] = pose for the robots not in the swarm */
#define NBR_FOREACH 2 /* f(rid, pose) */
#define NBR_MAP     3 /* result[rid] = f(rid, pose) */
#define NBR_FILTER  4 /* result[rid] = pose if f(rid, pose) */
#define NBR_REDUCE  5 /* accum = f(rid, pose, accum); accum is on top of the stack */

static void neighbors_visit(buzzvm_t vm, buzzval_t data, int mode,
                            buzzval_t closure, int32_t swarmid, buzzval_t result) {
   buzztbl_int_t* t = buzztbl_int(data.u.o);
   uint32_t end = buzztbl_iter_begin(t);
   for(uint32_t i = 0; i < end && i < t->nslots && vm->state == BUZZVM_STATE_READY; ++i) {
      buzztbl_entry_t e = t->entries[i];
      if(e.key.type == BUZZTYPE_NIL) continue;
      if(mode == NBR_KIN || mode == NBR_NONKIN) {
         int in = e.key.type == BUZZTYPE_INT &&
            buzzswarm_members_isrobotin(vm->swarmmembers, (uint16_t)e.key.u.i, (uint16_t)swarmid);
         /* kin() with no swarm known keeps everybody */
         if(mode == NBR_KIN ? (swarmid < 0 || in) : !in)
            buzzheap_account(vm, buzztbl_set(buzztbl_int(result.u.o), e.key, e.value));
         continue;
      }
      buzzval_t accum = buzzval_nil();
      if(mode == NBR_REDUCE) {
         accum = buzzvm_stack_val(vm, 1);
         buzzvm_pop(vm);
      }
      buzzvm_pushv(vm, closure);
      buzzvm_pushv(vm, e.key);
      buzzvm_pushv(vm, e.value);
      if(mode == NBR_REDUCE) buzzvm_pushv(vm, accum);
      if(buzzvm_closure_call(vm, mode == NBR_REDUCE ? 3 : 2) != BUZZVM_STATE_READY) break;
      if(mode == NBR_REDUCE) continue; /* the new accumulator stays on the stack */
      buzzval_t ret = buzzvm_stack_val(vm, 1);
      if(mode == NBR_MAP)
         buzzheap_account(vm, buzztbl_set(buzztbl_int(result.u.o), e.key, ret));
      else if(mode == NBR_FILTER && buzzval_istrue(ret))
         buzzheap_account(vm, buzztbl_set(buzztbl_int(result.u.o), e.key, e.value));
      buzzvm_pop(vm);
   }
   buzztbl_iter_end(t);
}

/* The id of the swarm whose function is running, or -1 */
static int32_t neighbors_swarmid(buzzvm_t vm) {
   buzzdarray_t ss = VMI(vm)->swarmstack;
   if(buzzdarray_isempty(ss)) return -1;
   return buzzdarray_get(ss, buzzdarray_size(ss) - 1, uint16_t);
}

/*
 * kin() and nonkin(): a neighbor table with the robots that are, or are not,
 * in the swarm whose function is running
 */
static int neighbors_kin_nonkin(buzzvm_t vm, int mode) {
   buzzvm_lnum_assert(vm, 0);
   int32_t swarmid = neighbors_swarmid(vm);
   /* Get the self table */
   buzzvm_lload(vm, 0);
   buzzvm_type_assert(vm, 1, BUZZTYPE_TABLE);
   /* Get the data table */
   buzzvm_pushs(vm, buzzvm_string_register(vm, POSES, 1));
   buzzvm_tget(vm);
   buzzval_t data = buzzvm_stack_val(vm, 1);
   /* Create a new table as return value */
   buzzobj_t t;
   vm->state = make_table(vm, &t);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   /* If data is available, filter it */
   if(data.type == BUZZTYPE_TABLE && (mode == NBR_KIN || swarmid >= 0)) {
      buzzval_t result = buzzval_obj(buzzheap_newobj(vm, BUZZTYPE_TABLE));
      neighbors_visit(vm, data, mode, buzzval_nil(), swarmid, result);
      buzzvm_tput_val(vm, buzzval_obj(t), buzzval_obj(buzzstrman_intern(vm->strings, POSES, 1)), result);
   }
   /* Return the table */
   buzzvm_push(vm, t);
   return buzzvm_ret1(vm);
}

int buzzneighbors_kin(buzzvm_t vm) {
   return neighbors_kin_nonkin(vm, NBR_KIN);
}

int buzzneighbors_nonkin(buzzvm_t vm) {
   return neighbors_kin_nonkin(vm, NBR_NONKIN);
}

/****************************************/
/****************************************/

int buzzneighbors_get(struct buzzvm_s* vm) {
   buzzvm_lnum_assert(vm, 1);
   /* Get self table */
   buzzvm_lload(vm, 0);
   /* Get data field */
   buzzvm_pushs(vm, buzzvm_string_register(vm, POSES, 1));
   buzzvm_tget(vm);
   if(buzzvm_stack_type(vm, 1) != BUZZTYPE_TABLE) {
      /* No data */
      buzzvm_pushnil(vm);
   }
   else {
      /* Get robot id */
      buzzvm_lload(vm, 1);
      /* Get data to return */
      buzzvm_tget(vm);
   }
   /* Return value */
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

/* Pushes the data table of self, and returns it */
static buzzval_t neighbors_data(buzzvm_t vm) {
   buzzvm_lload(vm, 0);
   if(vm->state != BUZZVM_STATE_READY || buzzvm_stack_type(vm, 1) != BUZZTYPE_TABLE) return buzzval_nil();
   buzzvm_pushs(vm, buzzvm_string_register(vm, POSES, 1));
   buzzvm_tget(vm);
   return vm->state == BUZZVM_STATE_READY ? buzzvm_stack_val(vm, 1) : buzzval_nil();
}

int buzzneighbors_foreach(struct buzzvm_s* vm) {
   buzzvm_lnum_assert(vm, 1);
   buzzval_t data = neighbors_data(vm);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   if(data.type == BUZZTYPE_TABLE) {
      /* Get closure */
      buzzvm_lload(vm, 1);
      buzzvm_type_assert(vm, 1, BUZZTYPE_CLOSURE);
      neighbors_visit(vm, data, NBR_FOREACH, buzzvm_stack_val(vm, 1), -1, buzzval_nil());
      if(vm->state != BUZZVM_STATE_READY) return vm->state;
   }
   return buzzvm_ret0(vm);
}

/****************************************/
/****************************************/

/* map() and filter(): a neighbor table with the results */
static int neighbors_map_filter(buzzvm_t vm, int mode) {
   buzzvm_lnum_assert(vm, 1);
   buzzval_t data = neighbors_data(vm);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   /* Create a new table as return value and put it on the stack */
   buzzobj_t t;
   vm->state = make_table(vm, &t);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   buzzvm_push(vm, t);
   /* If data is available, go through it */
   if(data.type == BUZZTYPE_TABLE) {
      /* Get closure */
      buzzvm_lload(vm, 1);
      buzzvm_type_assert(vm, 1, BUZZTYPE_CLOSURE);
      buzzval_t closure = buzzvm_stack_val(vm, 1);
      /* The results are the POSES field of t */
      buzzval_t result = buzzval_obj(buzzheap_newobj(vm, BUZZTYPE_TABLE));
      buzzvm_tput_val(vm, buzzval_obj(t), buzzval_obj(buzzstrman_intern(vm->strings, POSES, 1)), result);
      neighbors_visit(vm, data, mode, closure, -1, result);
      if(vm->state != BUZZVM_STATE_READY) return vm->state;
   }
   /* Return the table */
   buzzvm_push(vm, t);
   return buzzvm_ret1(vm);
}

int buzzneighbors_map(buzzvm_t vm) {
   return neighbors_map_filter(vm, NBR_MAP);
}

int buzzneighbors_filter(struct buzzvm_s* vm) {
   return neighbors_map_filter(vm, NBR_FILTER);
}

/****************************************/
/****************************************/

int buzzneighbors_reduce(struct buzzvm_s* vm) {
   buzzvm_lnum_assert(vm, 2);
   buzzval_t data = neighbors_data(vm);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   if(data.type == BUZZTYPE_TABLE) {
      /* Get closure */
      buzzvm_lload(vm, 1);
      buzzvm_type_assert(vm, 1, BUZZTYPE_CLOSURE);
      buzzval_t closure = buzzvm_stack_val(vm, 1);
      /* Put accumulator on the stack */
      buzzvm_lload(vm, 2);
      neighbors_visit(vm, data, NBR_REDUCE, closure, -1, buzzval_nil());
      if(vm->state != BUZZVM_STATE_READY) return vm->state;
   }
   else {
      buzzvm_lload(vm, 2);
   }
   /* The final value of the accumulator is on the stack */
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/

int buzzneighbors_count(struct buzzvm_s* vm) {
   buzzvm_lnum_assert(vm, 0);
   buzzval_t data = neighbors_data(vm);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   buzzvm_pushi(vm, data.type == BUZZTYPE_TABLE ? (int32_t)data.u.o->t.value->size : 0);
   return buzzvm_ret1(vm);
}

/****************************************/
/****************************************/
