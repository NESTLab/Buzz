#include "buzzvm_int.h"
#include "buzzvstig.h"
#include "buzzswarm.h"
#include "buzzmath.h"
#include "buzzio.h"
#include "buzzstring.h"
#include "buzzlinalg.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>

/*
 * The VM keeps three arrays: the operands of all running functions one after
 * the other, their local variables one after the other, and the frames that
 * say where each function starts in the other two. Calls allocate nothing
 * once the arrays are large enough.
 *
 * Calls, as the bytecode makes them: the stack holds self, the closure, the
 * arguments and their count. The new frame gets the values the closure
 * carries as its first local variables (the first one is self), then the
 * arguments. If the caller gave a self that is not nil (a call through
 * x.f()), it replaces the one the closure carries.
 */

/****************************************/
/****************************************/

const char *buzzvm_state_desc[] = { "no code", "ready", "done", "error", "stopped" };

const char *buzzvm_error_desc[] = { "none", "unknown instruction", "stack error", "wrong number of local variables", "pc out of range", "function id out of range", "type mismatch", "unknown string id", "unknown swarm id", "invalid bytecode" };

const char *buzzvm_instr_desc[] = {"nop", "done", "pushnil", "dup", "pop", "ret0", "ret1", "add", "sub", "mul", "div", "mod", "pow", "unm", "land", "lor", "lnot", "band", "bor", "bnot", "lshift", "rshift", "eq", "neq", "gt", "gte", "lt", "lte", "gload", "gstore", "pusht", "tput", "tget", "callc", "calls", "pushf", "pushi", "pushs", "pushcn", "pushcc", "pushl", "lload", "lstore", "lremove", "jump", "jumpz", "jumpnz", "lcell", "closure"};

static uint16_t SWARM_BROADCAST_PERIOD = 10;

#define BUZZVM_DEFAULT_MAX_DEPTH 10000
#define BUZZVM_TMPCHUNK 256

/****************************************/
/****************************************/

/*
 * Growing the arrays
 */

static void buzzvm_grow_stack(buzzvm_int_t* v, uint32_t n) {
   uint32_t cap = v->scap;
   while(v->sp + n > cap) cap *= 2;
   v->stack = (buzzval_t*)realloc(v->stack, cap * sizeof(buzzval_t));
   v->scap = cap;
}

static void buzzvm_grow_locals(buzzvm_int_t* v, uint32_t n) {
   uint32_t cap = v->lcap;
   while(v->lp + n > cap) cap *= 2;
   v->locals = (buzzval_t*)realloc(v->locals, cap * sizeof(buzzval_t));
   v->lcap = cap;
}

static void buzzvm_grow_frames(buzzvm_int_t* v) {
   v->fcap *= 2;
   v->frames = (buzzframe_t*)realloc(v->frames, v->fcap * sizeof(buzzframe_t));
}

static inline void buzzvm_pushval(buzzvm_int_t* v, buzzval_t x) {
   if(BUZZ_UNLIKELY(v->sp == v->scap)) buzzvm_grow_stack(v, 1);
   v->stack[v->sp++] = x;
}

void buzzvm_pushv(buzzvm_t vm, buzzval_t x) {
   buzzvm_pushval(VMI(vm), x);
}

static void buzzvm_setglobal(buzzvm_int_t* v, uint32_t sid, buzzval_t x) {
   if(sid >= v->gcap) {
      uint32_t cap = v->gcap ? v->gcap : 64;
      while(sid >= cap) cap *= 2;
      v->globals = (buzzval_t*)realloc(v->globals, cap * sizeof(buzzval_t));
      for(uint32_t i = v->gcap; i < cap; ++i) v->globals[i] = buzzval_nil();
      v->gcap = cap;
   }
   v->globals[sid] = x;
}

/****************************************/
/****************************************/

/*
 * Temporaries: copies of nil and numbers handed to C code, and objects
 * pinned while C code uses them
 */

static buzzobj_t buzzvm_tmp_obj(buzzvm_int_t* v) {
   uint32_t c = v->ntmp / BUZZVM_TMPCHUNK;
   if(c == v->ntmpchunks) {
      v->tmpchunks = (union buzzobj_u**)realloc(v->tmpchunks, (c + 1) * sizeof(union buzzobj_u*));
      v->tmpchunks[c] = (union buzzobj_u*)malloc(BUZZVM_TMPCHUNK * sizeof(union buzzobj_u));
      ++v->ntmpchunks;
   }
   buzzobj_t o = &v->tmpchunks[c][v->ntmp % BUZZVM_TMPCHUNK];
   ++v->ntmp;
   memset(o, 0, sizeof(*o));
   o->o.marker = BUZZOBJ_SCRATCH;
   return o;
}

/* Host code: the temporaries it got are no longer valid once the VM runs */
static inline void buzzvm_tmp_reset(buzzvm_int_t* v) {
   if(v->cdepth == 0) {
      v->ntmp = 0;
      v->npins = 0;
   }
}

buzzobj_t buzzvm_val2obj(buzzvm_t vm, buzzval_t x) {
   buzzvm_int_t* v = VMI(vm);
   switch(x.type) {
      case BUZZTYPE_NIL: {
         buzzobj_t o = buzzvm_tmp_obj(v);
         o->o.type = BUZZTYPE_NIL;
         return o;
      }
      case BUZZTYPE_INT: {
         buzzobj_t o = buzzvm_tmp_obj(v);
         o->o.type = BUZZTYPE_INT;
         o->i.value = x.u.i;
         return o;
      }
      case BUZZTYPE_FLOAT: {
         buzzobj_t o = buzzvm_tmp_obj(v);
         o->o.type = BUZZTYPE_FLOAT;
         o->f.value = x.u.f;
         return o;
      }
      default:
         buzzheap_pin(vm, x.u.o);
         return x.u.o;
   }
}

buzzval_t buzzvm_obj2val(buzzvm_t vm, buzzobj_t o) {
   switch(o->o.type) {
      case BUZZTYPE_NIL:   return buzzval_nil();
      case BUZZTYPE_INT:   return buzzval_int(o->i.value);
      case BUZZTYPE_FLOAT: return buzzval_float(o->f.value);
      case BUZZTYPE_STRING: {
         if(buzzstrman_owns(vm->strings, o)) return buzzval_obj(o);
         /* A string object made by hand: use the one of the string manager */
         const char* s = buzzstrman_get(vm->strings, o->s.value.sid);
         if(s && o->s.value.str && strcmp(s, o->s.value.str) == 0)
            return buzzval_obj(buzzstrman_obj(vm->strings, o->s.value.sid));
         if(o->s.value.str)
            return buzzval_obj(buzzstrman_intern(vm->strings, o->s.value.str, 0));
         return s ? buzzval_obj(buzzstrman_obj(vm->strings, o->s.value.sid)) : buzzval_nil();
      }
      default: return buzzval_obj(o);
   }
}

/****************************************/
/****************************************/

void buzzvm_sync_lsyms(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzframe_t* f = v->frames + v->nframes - 1;
   v->lsymsize.size = v->lp - f->lbase;
   v->lsyms.isswarm = f->isswarm;
}

buzzval_t* buzzvm_local(buzzvm_t vm, uint32_t idx) {
   buzzvm_int_t* v = VMI(vm);
   uint32_t i = v->frames[v->nframes - 1].lbase + idx;
   return i < v->lp ? v->locals + i : NULL;
}

int64_t buzzvm_stack_size(buzzvm_t vm) {
   return buzzvm_frame_size(vm);
}

buzzobj_t buzzvm_stack_get(buzzvm_t vm, int64_t idx) {
   return buzzvm_val2obj(vm, VMI(vm)->stack[VMI(vm)->sp - idx]);
}

uint16_t buzzvm_stack_type(buzzvm_t vm, int64_t idx) {
   return (uint16_t)VMI(vm)->stack[VMI(vm)->sp - idx].type;
}

int32_t buzzvm_stack_int(buzzvm_t vm, int64_t idx) {
   buzzval_t x = VMI(vm)->stack[VMI(vm)->sp - idx];
   return x.type == BUZZTYPE_INT ? x.u.i : (int32_t)x.u.f;
}

buzz_float_t buzzvm_stack_float(buzzvm_t vm, int64_t idx) {
   buzzval_t x = VMI(vm)->stack[VMI(vm)->sp - idx];
   return x.type == BUZZTYPE_FLOAT ? x.u.f : (buzz_float_t)x.u.i;
}

void buzzvm_set_max_depth(buzzvm_t vm, uint32_t depth) {
   VMI(vm)->maxdepth = depth < 2 ? 2 : depth;
}

uint32_t buzzvm_call_depth(buzzvm_t vm) {
   return VMI(vm)->nframes;
}

/****************************************/
/****************************************/

void buzzvm_globals_foreach(buzzvm_t vm,
                            void (*fun)(buzzvm_t vm, const char* name, buzzobj_t value, void* param),
                            void* param) {
   buzzvm_int_t* v = VMI(vm);
   for(uint32_t i = 0; i < v->gcap; ++i) {
      if(v->globals[i].type == BUZZTYPE_NIL) continue;
      const char* name = buzzstrman_get(vm->strings, i);
      if(name) fun(vm, name, buzzvm_val2obj(vm, v->globals[i]), param);
   }
}

/****************************************/
/****************************************/

static void buzzvm_dump_val(buzzvm_t vm, buzzval_t o) {
   switch(o.type) {
      case BUZZTYPE_NIL:      fprintf(stderr, "[nil]\n"); break;
      case BUZZTYPE_INT:      fprintf(stderr, "[int] %d\n", o.u.i); break;
      case BUZZTYPE_FLOAT:    fprintf(stderr, "[float] %f\n", (double)o.u.f); break;
      case BUZZTYPE_TABLE:    fprintf(stderr, "[table] %u elements\n", o.u.o->t.value->size); break;
      case BUZZTYPE_CLOSURE:
         fprintf(stderr, "[%s-closure] %d\n", o.u.o->c.value.isnative ? "n" : "c", o.u.o->c.value.ref);
         break;
      case BUZZTYPE_STRING:   fprintf(stderr, "[string] %u:'%s'\n", o.u.o->s.value.sid, o.u.o->s.value.str); break;
      case BUZZTYPE_USERDATA: fprintf(stderr, "[userdata] %p\n", o.u.o->u.value); break;
      default:                fprintf(stderr, "[?] type = %u\n", o.type);
   }
}

void buzzvm_dump(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   fprintf(stderr, "============================================================\n");
   fprintf(stderr, "state: %d\terror: %d\n", vm->state, vm->error);
   fprintf(stderr, "code size: %u\tpc: %d\n", vm->bcode_size, vm->pc);
   fprintf(stderr, "frames: %u\toperands: %u\tlocals: %u\n", v->nframes, v->sp, v->lp);
   for(int64_t f = (int64_t)v->nframes - 1; f >= 0; --f) {
      uint32_t send = (uint32_t)f + 1 < v->nframes ? v->frames[f+1].sbase : v->sp;
      fprintf(stderr, "===== frame: %" PRId64 " =====\n", f);
      for(int64_t j = (int64_t)send - 1; j >= (int64_t)v->frames[f].sbase; --j) {
         fprintf(stderr, "\t%" PRId64 "\t", j - v->frames[f].sbase);
         buzzvm_dump_val(vm, v->stack[j]);
      }
   }
   fprintf(stderr, "============================================================\n\n");
}

const char* buzzvm_strerror(buzzvm_t vm) {
   static const char* noerr = "No error";
   return vm->state == BUZZVM_STATE_ERROR ? vm->errormsg : noerr;
}

/****************************************/
/****************************************/

buzzvm_lsyms_t buzzvm_lsyms_new(uint8_t isswarm,
                                buzzdarray_t syms) {
   buzzvm_lsyms_t s = (buzzvm_lsyms_t)malloc(sizeof(struct buzzvm_lsyms_s));
   s->isswarm = isswarm;
   s->syms = syms;
   return s;
}

/****************************************/
/****************************************/

void buzzvm_vstig_destroy(const void* key, void* data, void* params) {
   free((void*)key);
   buzzvstig_destroy((buzzvstig_t*)data);
   free(data);
}

/****************************************/
/****************************************/

void buzzvm_process_inmsgs(buzzvm_t vm) {
   buzzvm_int_t* vi = VMI(vm);
   /* Go through the messages */
   while(!buzzinmsg_queue_isempty(vi->inmsgs)) {
      /* Make sure the VM is in the right state */
      if(vm->state != BUZZVM_STATE_READY) return;
      /* The objects made here must last until the message is handled */
      uint32_t tmark[2];
      buzzvm_tmp_enter(vm, tmark);
      /* Extract the message data */
      uint16_t rid;
      buzzmsg_payload_t msg;
      buzzinmsg_queue_extract(vm, &rid, &msg);
      /* Dispatch the message wrt its type in msg->payload[0] */
      switch(buzzmsg_payload_get(msg, 0)) {
         case BUZZMSG_BROADCAST: {
            /* Deserialize the topic */
            buzzobj_t topic;
            int64_t pos = buzzobj_deserialize(&topic, msg, 1, vm);
            if(pos < 0 || topic->o.type != BUZZTYPE_STRING) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_BROADCAST message received\n", vm->robot);
               break;
            }
            /* Make sure there's a listener to call */
            uint32_t sid = buzzvm_obj2val(vm, topic).u.o->s.value.sid;
            const buzzobj_t* l = buzzdict_get(vi->listeners, &sid, buzzobj_t);
            if(!l) {
               /* No listener, ignore message */
               break;
            }
            /* Deserialize value */
            buzzobj_t value;
            pos = buzzobj_deserialize(&value, msg, pos, vm);
            if(pos < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_BROADCAST message received\n", vm->robot);
               break;
            }
            /* Call listener */
            buzzvm_push(vm, *l);
            buzzvm_push(vm, topic);
            buzzvm_push(vm, value);
            buzzvm_pushi(vm, rid);
            buzzvm_closure_call(vm, 3);
            buzzvm_pop(vm);
            break;
         }
         case BUZZMSG_VSTIG_PUT: {
            /* Deserialize the vstig id */
            uint16_t id;
            int64_t pos = buzzmsg_deserialize_u16(&id, msg, 1);
            if(pos < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_VSTIG_PUT message received\n", vm->robot);
               break;
            }
            /* Look for virtual stigmergy */
            const buzzvstig_t* vs = buzzdict_get(vi->vstigs, &id, buzzvstig_t);
            if(!vs) break;
            /* Virtual stigmergy found */
            /* Deserialize key and value from msg */
            buzzobj_t k;          // key
            buzzvstig_elem_t v =  // value
               (buzzvstig_elem_t)malloc(sizeof(struct buzzvstig_elem_s));
            if(buzzvstig_elem_deserialize(&k, &v, msg, pos, vm) < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_VSTIG_PUT message received\n", vm->robot);
               free(v);
               break;
            }
            /* Deserialization successful */
            /* Fetch local vstig element */
            const buzzvstig_elem_t* l = buzzvstig_fetch(*vs, &k);
            if((!l)                             || /* Element not found */
               ((*l)->timestamp < v->timestamp)) { /* Local element is older */
               /* Local element must be updated */
               /* Store element */
               buzzvstig_store(*vs, &k, &v);
               buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_PUT, id, k, v);
            }
            else if(((*l)->timestamp == v->timestamp) && /* Same timestamp */
                    ((*l)->robot != v->robot)) {         /* Different robot */
               /* Conflict! */
               /* Call conflict manager */
               buzzvstig_elem_t c =
                  buzzvstig_onconflict_call(vm, *vs, k, *l, v);
               if(!c) {
                  fprintf(stderr, "[WARNING] [ROBOT %u] Error resolving PUT conflict\n", vm->robot);
                  free(v);
                  break;
               }
               /* Get rid of useless vstig element */
               free(v);
               /* Did this robot lose the conflict? */
               if((c->robot != vm->robot) &&
                  ((*l)->robot == vm->robot)) {
                  /* Yes */
                  /* Save current local entry */
                  buzzvstig_elem_t ol = buzzvstig_elem_clone(vm, *l);
                  /* Store winning value */
                  buzzvstig_store(*vs, &k, &c);
                  /* Call conflict lost manager */
                  buzzvstig_onconflictlost_call(vm, *vs, k, ol);
                  free(ol);
               }
               else {
                  /* This robot did not lose the conflict */
                  /* Just propagate the PUT message */
                  buzzvstig_store(*vs, &k, &c);
               }
               buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_PUT, id, k, c);
            }
            else {
               /* Remote element is older, ignore it */
               /* Get rid of useless vstig element */
               free(v);
            }
            break;
         }
         case BUZZMSG_VSTIG_QUERY: {
            /* Deserialize the vstig id */
            uint16_t id;
            int64_t pos = buzzmsg_deserialize_u16(&id, msg, 1);
            if(pos < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_VSTIG_QUERY message received (1)\n", vm->robot);
               break;
            }
            /* Deserialize key and value from msg */
            buzzobj_t k;         // key
            buzzvstig_elem_t v = // value
               (buzzvstig_elem_t)malloc(sizeof(struct buzzvstig_elem_s));
            if(buzzvstig_elem_deserialize(&k, &v, msg, pos, vm) < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_VSTIG_QUERY message received (2)\n", vm->robot);
               free(v);
               break;
            }
            /* Look for virtual stigmergy */
            const buzzvstig_t* vs = buzzdict_get(vi->vstigs, &id, buzzvstig_t);
            if(!vs) {
               /* Virtual stigmergy not found, simply propagate the message */
               buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_QUERY, id, k, v);
               free(v);
               break;
            }
            /* Virtual stigmergy found */
            /* Fetch local vstig element */
            const buzzvstig_elem_t* l = buzzvstig_fetch(*vs, &k);
            if(!l) {
               /* Element not found */
               if(v->data->o.type == BUZZTYPE_NIL) {
                  /* This robot knows nothing about the query, just propagate it */
                  buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_QUERY, id, k, v);
                  free(v);
               }
               else {
                  /* Store element and propagate PUT message */
                  buzzvstig_store(*vs, &k, &v);
                  buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_PUT, id, k, v);
               }
               break;
            }
            /* Element found */
            if((*l)->timestamp < v->timestamp) {
               /* Local element is older */
               /* Store element */
               buzzvstig_store(*vs, &k, &v);
               buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_PUT, id, k, v);
            }
            else if((*l)->timestamp > v->timestamp) {
               /* Local element is newer */
               /* Append a PUT message to the out message queue */
               buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_PUT, id, k, *l);
               free(v);
            }
            else if(((*l)->timestamp == v->timestamp) && /* Same timestamp */
                    ((*l)->robot != v->robot)) {         /* Different robot */
               /* Conflict! */
               /* Call conflict manager */
               buzzvstig_elem_t c =
                  buzzvstig_onconflict_call(vm, *vs, k, *l, v);
               free(v);
               /* Make sure conflict manager returned with an element to process */
               if(!c) break;
               /* Did this robot lose the conflict? */
               if((c->robot != vm->robot) &&
                  ((*l)->robot == vm->robot)) {
                  /* Yes */
                  /* Save current local entry */
                  buzzvstig_elem_t ol = buzzvstig_elem_clone(vm, *l);
                  /* Store winning value */
                  buzzvstig_store(*vs, &k, &c);
                  /* Call conflict lost manager */
                  buzzvstig_onconflictlost_call(vm, *vs, k, ol);
                  free(ol);
               }
               else {
                  /* This robot did not lose the conflict */
                  /* Just propagate the PUT message */
                  buzzvstig_store(*vs, &k, &c);
               }
               buzzoutmsg_queue_append_vstig(vm, BUZZMSG_VSTIG_PUT, id, k, c);
            }
            else {
               /* Remote element is same as local, ignore it */
               /* Get rid of useless vstig element */
               free(v);
            }
            break;
         }
         case BUZZMSG_SWARM_LIST: {
            /* Deserialize number of swarm ids */
            uint16_t nsids;
            int64_t pos = buzzmsg_deserialize_u16(&nsids, msg, 1);
            if(pos < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_SWARM_LIST message received\n", vm->robot);
               break;
            }
            if(nsids < 1) break;
            /* Deserialize swarm ids */
            buzzdarray_t sids = buzzdarray_new(nsids, sizeof(uint16_t), NULL);
            uint16_t i;
            for(i = 0; i < nsids; ++i) {
               pos = buzzmsg_deserialize_u16(buzzdarray_makeslot(sids, i), msg, pos);
               if(pos < 0) {
                  fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_SWARM_LIST message received\n", vm->robot);
                  break;
               }
            }
            /* Update the information */
            buzzswarm_members_refresh(vm->swarmmembers, rid, sids);
            break;
         }
         case BUZZMSG_SWARM_JOIN: {
            /* Deserialize swarm id */
            uint16_t sid;
            int64_t pos = buzzmsg_deserialize_u16(&sid, msg, 1);
            if(pos < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_SWARM_JOIN message received\n", vm->robot);
               break;
            }
            /* Update the information */
            buzzswarm_members_join(vm->swarmmembers, rid, sid);
            break;
         }
         case BUZZMSG_SWARM_LEAVE: {
            /* Deserialize swarm id */
            uint16_t sid;
            int64_t pos = buzzmsg_deserialize_u16(&sid, msg, 1);
            if(pos < 0) {
               fprintf(stderr, "[WARNING] [ROBOT %u] Malformed BUZZMSG_SWARM_LEAVE message received\n", vm->robot);
               break;
            }
            /* Update the information */
            buzzswarm_members_leave(vm->swarmmembers, rid, sid);
            break;
         }
      }
      /* Get rid of the message */
      buzzmsg_payload_destroy(&msg);
      buzzvm_tmp_leave(vm, tmark);
   }
   /* Update swarm membership */
   buzzswarm_members_update(vm->swarmmembers);
}

/****************************************/
/****************************************/

void buzzvm_process_outmsgs(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   /* Must broadcast swarm list message? */
   if(v->swarmbroadcast > 0)
      --v->swarmbroadcast;
   if(v->swarmbroadcast == 0 &&
      !buzzdict_isempty(vm->swarms)) {
      v->swarmbroadcast = SWARM_BROADCAST_PERIOD;
      buzzoutmsg_queue_append_swarm_list(vm, vm->swarms);
   }
}

/****************************************/
/****************************************/

static void buzzvm_push_frame(buzzvm_int_t* v, int32_t retpc, buzzobj_t closure, uint8_t isswarm, uint8_t isc) {
   if(v->nframes == v->fcap) buzzvm_grow_frames(v);
   buzzframe_t* f = v->frames + v->nframes++;
   f->retpc = retpc;
   f->sbase = v->sp;
   f->lbase = v->lp;
   f->closure = closure;
   f->tmpmark = v->ntmp;
   f->pinmark = v->npins;
   f->isswarm = isswarm;
   f->isc = isc;
}

buzzvm_t buzzvm_new(uint16_t robot) {
   /* calloc() takes care of zeroing everything */
   buzzvm_int_t* v = (buzzvm_int_t*)calloc(1, sizeof(buzzvm_int_t));
   buzzvm_t vm = &v->pub;
   /* Operands, local variables, frames */
   v->scap = 64;
   v->stack = (buzzval_t*)malloc(v->scap * sizeof(buzzval_t));
   v->lcap = 64;
   v->locals = (buzzval_t*)malloc(v->lcap * sizeof(buzzval_t));
   v->fcap = 16;
   v->frames = (buzzframe_t*)malloc(v->fcap * sizeof(buzzframe_t));
   v->maxdepth = BUZZVM_DEFAULT_MAX_DEPTH;
   /* The frame of the global code */
   buzzvm_push_frame(v, -1, NULL, 0, 0);
   /* What buzzvm_lnum() reads */
   v->lsymsize.elem_size = sizeof(buzzobj_t);
   v->lsyms.syms = &v->lsymsize;
   vm->lsyms = &v->lsyms;
   /* Strings */
   vm->strings = buzzstrman_new();
   /* Heap */
   v->threshold = 64 * 1024;
   /* Function list */
   v->flcap = 32;
   v->flist = (buzzvm_funp*)malloc(v->flcap * sizeof(buzzvm_funp));
   /* Create swarm list */
   vm->swarms = buzzdict_new(10,
                             sizeof(uint16_t),
                             sizeof(uint8_t),
                             buzzdict_uint16keyhash,
                             buzzdict_uint16keycmp,
                             NULL);
   /* Create swarm stack */
   v->swarmstack = buzzdarray_new(10,
                                  sizeof(uint16_t),
                                  NULL);
   /* Create swarm member structure */
   vm->swarmmembers = buzzswarm_members_new();
   v->swarmbroadcast = SWARM_BROADCAST_PERIOD;
   /* Create message queues */
   v->inmsgs = buzzinmsg_queue_new();
   v->outmsgs = buzzoutmsg_queue_new();
   /* Create virtual stigmergy */
   v->vstigs = buzzdict_new(10,
                            sizeof(uint16_t),
                            sizeof(buzzvstig_t),
                            buzzdict_uint16keyhash,
                            buzzdict_uint16keycmp,
                            buzzvm_vstig_destroy);
   /* Create neighbor value listeners */
   v->listeners = buzzdict_new(10,
                               sizeof(uint32_t),
                               sizeof(buzzobj_t),
                               buzzdict_uint32keyhash,
                               buzzdict_uint32keycmp,
                               NULL);
   /* Take care of the robot id */
   vm->robot = robot;
   /* Initialize empty random number generator (buzzvm_math takes care of creating it) */
   v->rngstate = NULL;
   v->rngidx = 0;
   /* Return new vm */
   return vm;
}

/****************************************/
/****************************************/

void buzzvm_destroy(buzzvm_t* vm) {
   buzzvm_int_t* v = VMI(*vm);
   /* Get rid of the rng state */
   free(v->rngstate);
   /* Get rid of the swarm and message structures */
   buzzdict_destroy(&(*vm)->swarms);
   buzzdarray_destroy(&v->swarmstack);
   buzzswarm_members_destroy(&((*vm)->swarmmembers));
   buzzinmsg_queue_destroy(&v->inmsgs);
   buzzoutmsg_queue_destroy(&v->outmsgs);
   buzzdict_destroy(&v->vstigs);
   buzzdict_destroy(&v->listeners);
   /* Get rid of the heap, the strings and the arrays */
   buzzheap_free_all(*vm);
   buzzbcode_free(&v->bc);
   buzzstrman_destroy(&(*vm)->strings);
   free(v->stack);
   free(v->locals);
   free(v->frames);
   free(v->globals);
   free(v->flist);
   free(v->pins);
   free(v->gray);
   for(uint32_t i = 0; i < v->ntmpchunks; ++i) free(v->tmpchunks[i]);
   free(v->tmpchunks);
   /* Get rid of the error message */
   free((*vm)->errormsg);
   free(v);
   *vm = NULL;
}

/****************************************/
/****************************************/

void buzzvm_seterror(buzzvm_t vm,
                     buzzvm_error errcode,
                     const char* errmsg,
                     ...) {
   /* Set error state */
   vm->state = BUZZVM_STATE_ERROR;
   vm->error = errcode;
   /* Get rid of old error message */
   if(vm->errormsg) free(vm->errormsg);
   vm->errormsg = NULL;
   /* Was a custom message passed? */
   if(errmsg) {
      /* Yes, use it */
      /* Compose user-defined error message */
      char* msg = NULL;
      va_list al;
      va_start(al, errmsg);
      if(vasprintf(&msg, errmsg, al) < 0) msg = NULL;
      va_end(al);
      /* Concatenate error description and user defined message */
      if(asprintf(&vm->errormsg,
                  "%s: %s",
                  buzzvm_error_desc[vm->error],
                  msg ? msg : "") < 0)
         vm->errormsg = NULL;
      /* Get rid of user-defined error message */
      free(msg);
   }
   else {
      /* No, use the default error description */
      vm->errormsg = strdup(buzzvm_error_desc[vm->error]);
   }
}

/****************************************/
/****************************************/

int buzzvm_set_bcode(buzzvm_t vm,
                     const uint8_t* bcode,
                     uint32_t bcode_size) {
   buzzvm_int_t* v = VMI(vm);
   /* Read and check the bytecode: header, fingerprint, function table, code */
   char err[256];
   buzzbcode_free(&v->bc);
   if(!buzzbcode_read(&v->bc, bcode, bcode_size, err, sizeof(err))) {
      buzzvm_seterror(vm, BUZZVM_ERROR_BCODE, "%s", err);
      return vm->state;
   }
   /* Register the strings: the id of string i is i */
   const uint8_t* code = v->bc.code;
   uint32_t i = sizeof(uint16_t);
   for(uint32_t c = 0; c < v->bc.nstrings; ++c) {
      buzzvm_string_register(vm, (const char*)(code + i), 1);
      i += (uint32_t)strlen((const char*)(code + i)) + 1;
   }
   bcode = code;
   bcode_size = v->bc.code_size;
   /* Initialize VM state */
   vm->state = BUZZVM_STATE_READY;
   vm->error = BUZZVM_ERROR_NONE;
   /* Initialize bytecode data */
   vm->bcode_size = bcode_size;
   vm->bcode = bcode;
   /* Set program counter */
   vm->pc = i;
   vm->oldpc = vm->pc;
   /*
    * Register function definitions
    * Stop when you find a 'nop'
    */
   while(vm->pc >= 0 && (uint32_t)vm->pc < vm->bcode_size && vm->bcode[vm->pc] != BUZZVM_INSTR_NOP)
      if(buzzvm_step(vm) != BUZZVM_STATE_READY) return vm->state;
   if(buzzvm_step(vm) != BUZZVM_STATE_READY) return vm->state;
   /* Initialize empty neighbors */
   buzzneighbors_new(vm);
   /* Register robot id */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "id", 1));
   buzzvm_pushi(vm, vm->robot);
   buzzvm_gstore(vm);
   /* Register basic functions */
   buzzobj_register(vm);
   /* Register stigmergy methods */
   buzzvstig_register(vm);
   /* Register swarm methods */
   buzzswarm_register(vm);
   /* Register math methods */
   buzzmath_register(vm);
   /* Register io methods */
   buzzio_register(vm);
   /* Register string methods */
   buzzstring_register(vm);
   /* Register linear algebra methods */
   buzzlinalg_register(vm);
   /* All done */
   return vm->state;
}

uint64_t buzzvm_fingerprint(buzzvm_t vm) {
   return VMI(vm)->bc.checked ? VMI(vm)->bc.fingerprint : 0;
}

/****************************************/
/****************************************/

/*
 * Comparisons
 */

static int buzzval_strnum_cmp(const char* s, buzzval_t n, int swap) {
   char str[64];
   if(n.type == BUZZTYPE_INT) snprintf(str, sizeof(str), "%d", n.u.i);
   else snprintf(str, sizeof(str), "%f", (double)n.u.f);
   int c = strcmp(s, str);
   c = (c > 0) - (c < 0);
   return swap ? -c : c;
}

int buzzval_cmp(buzzval_t a, buzzval_t b) {
   /* Nil is smaller than anything else */
   if(a.type == BUZZTYPE_NIL) return b.type == BUZZTYPE_NIL ? 0 : -1;
   if(b.type == BUZZTYPE_NIL) return 1;
   /* Numbers */
   if(a.type == BUZZTYPE_INT && b.type == BUZZTYPE_INT)
      return (a.u.i > b.u.i) - (a.u.i < b.u.i);
   if((a.type == BUZZTYPE_INT || a.type == BUZZTYPE_FLOAT) &&
      (b.type == BUZZTYPE_INT || b.type == BUZZTYPE_FLOAT)) {
      buzz_float_t x = a.type == BUZZTYPE_INT ? (buzz_float_t)a.u.i : a.u.f;
      buzz_float_t y = b.type == BUZZTYPE_INT ? (buzz_float_t)b.u.i : b.u.f;
      if(x < y) return -1;
      if(x > y) return 1;
      if(x == y) return 0;
      return BUZZCMP_UNORDERED;
   }
   /* Strings, and strings with numbers as in Buzz 1 */
   if(a.type == BUZZTYPE_STRING && b.type == BUZZTYPE_STRING) {
      if(a.u.o == b.u.o) return 0;
      int c = strcmp(a.u.o->s.value.str, b.u.o->s.value.str);
      return (c > 0) - (c < 0);
   }
   if(a.type == BUZZTYPE_STRING && (b.type == BUZZTYPE_INT || b.type == BUZZTYPE_FLOAT))
      return buzzval_strnum_cmp(a.u.o->s.value.str, b, 0);
   if(b.type == BUZZTYPE_STRING && (a.type == BUZZTYPE_INT || a.type == BUZZTYPE_FLOAT))
      return buzzval_strnum_cmp(b.u.o->s.value.str, a, 1);
   /* A table is greater than anything that is not a table; tables are in order of creation */
   if(a.type == BUZZTYPE_TABLE && b.type == BUZZTYPE_TABLE) {
      uint32_t x = buzzobj_serial(a.u.o), y = buzzobj_serial(b.u.o);
      if(a.u.o == b.u.o) return 0;
      return x < y ? -1 : 1;
   }
   if(a.type == BUZZTYPE_TABLE) return 1;
   if(b.type == BUZZTYPE_TABLE) return -1;
   /* User data, in order of creation */
   if(a.type == BUZZTYPE_USERDATA && b.type == BUZZTYPE_USERDATA) {
      if(a.u.o == b.u.o || a.u.o->u.value == b.u.o->u.value) return 0;
      return buzzobj_serial(a.u.o) < buzzobj_serial(b.u.o) ? -1 : 1;
   }
   /* Closures are equal or different, not smaller or greater */
   if(a.type == BUZZTYPE_CLOSURE && b.type == BUZZTYPE_CLOSURE && buzzval_eq(a, b)) return 0;
   return BUZZCMP_NONE;
}

int buzzval_eq(buzzval_t a, buzzval_t b) {
   if(a.type == BUZZTYPE_CLOSURE && b.type == BUZZTYPE_CLOSURE) {
      if(a.u.o == b.u.o) return 1;
      if(a.u.o->c.value.ref != b.u.o->c.value.ref ||
         a.u.o->c.value.isnative != b.u.o->c.value.isnative ||
         a.u.o->c.value.ncaps != b.u.o->c.value.ncaps) return 0;
      buzzclo_t* x = buzzclo_of(a.u.o);
      buzzclo_t* y = buzzclo_of(b.u.o);
      for(uint32_t i = 0; i < a.u.o->c.value.ncaps; ++i) {
         buzzval_t p = x->caps[i], q = y->caps[i];
         if(p.type != q.type) return 0;
         if(p.type == BUZZTYPE_CLOSURE || p.type == BUZZTYPE_CELL) { if(p.u.o != q.u.o) return 0; }
         else if(!buzzval_eq(p, q)) return 0;
      }
      return 1;
   }
   return buzzval_cmp(a, b) == 0;
}

/****************************************/
/****************************************/

/*
 * Tables
 */

static int buzzvm_badkey(buzzvm_t vm, buzzval_t* k) {
   int r = buzztbl_checkkey(k);
   if(BUZZ_LIKELY(r == BUZZTBL_KEY_OK)) return 0;
   if(r == BUZZTBL_KEY_NAN)
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "NaN can't be used as table key");
   else
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "a %s value can't be used as table key", buzztype_desc[k->type]);
   return 1;
}

int buzzvm_tget_val(buzzvm_t vm, buzzval_t t, buzzval_t k, buzzval_t* res) {
   if(BUZZ_UNLIKELY(t.type != BUZZTYPE_TABLE)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected table, got %s", buzztype_desc[t.type]);
      return 0;
   }
   if(buzzvm_badkey(vm, &k)) return 0;
   buzzval_t* x = buzztbl_find(buzztbl_int(t.u.o), k);
   *res = x ? *x : buzzval_nil();
   return 1;
}

int buzzvm_tput_val(buzzvm_t vm, buzzval_t t, buzzval_t k, buzzval_t v) {
   if(BUZZ_UNLIKELY(t.type != BUZZTYPE_TABLE)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected table, got %s", buzztype_desc[t.type]);
      return 0;
   }
   if(buzzvm_badkey(vm, &k)) return 0;
   if(v.type == BUZZTYPE_CLOSURE) {
      /* A function stored in a table gets the table as self */
      buzzobj_t c = v.u.o;
      if(buzzclo_of(c)->caps[0].type != BUZZTYPE_TABLE || buzzclo_of(c)->caps[0].u.o != t.u.o) {
         buzzobj_t x = buzzheap_copyclosure(vm, c);
         buzzclo_of(x)->caps[0] = t;
         v = buzzval_obj(x);
      }
   }
   buzzheap_account(vm, buzztbl_set(buzztbl_int(t.u.o), k, v));
   return 1;
}

/****************************************/
/****************************************/

/*
 * Arithmetic. Integers wrap around on overflow, as unsigned C integers do.
 */

#define ISNUM(T) ((T) == BUZZTYPE_INT || (T) == BUZZTYPE_FLOAT)
#define TOF(V) ((V).type == BUZZTYPE_INT ? (buzz_float_t)(V).u.i : (V).u.f)

static void buzzvm_err_operands(buzzvm_t vm, const char* op, buzzval_t a, buzzval_t b) {
   buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "'%s' needs numbers, got %s and %s",
                   op, buzztype_desc[a.type], buzztype_desc[b.type]);
}

/* Computes a OP b into *a. Returns 0 on error. */
static inline int buzzvm_arith(buzzvm_t vm, int op, buzzval_t* a, buzzval_t b) {
   static const char* names[] = { [BUZZVM_INSTR_ADD] = "+", [BUZZVM_INSTR_SUB] = "-",
                                  [BUZZVM_INSTR_MUL] = "*", [BUZZVM_INSTR_DIV] = "/",
                                  [BUZZVM_INSTR_MOD] = "%", [BUZZVM_INSTR_POW] = "^" };
   if(a->type == BUZZTYPE_INT && b.type == BUZZTYPE_INT) {
      int32_t x = a->u.i, y = b.u.i;
      switch(op) {
         case BUZZVM_INSTR_ADD: a->u.i = (int32_t)((uint32_t)x + (uint32_t)y); return 1;
         case BUZZVM_INSTR_SUB: a->u.i = (int32_t)((uint32_t)x - (uint32_t)y); return 1;
         case BUZZVM_INSTR_MUL: a->u.i = (int32_t)((uint32_t)x * (uint32_t)y); return 1;
         case BUZZVM_INSTR_DIV:
            if(y == 0) { buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "integer division by zero"); return 0; }
            a->u.i = (y == -1) ? (int32_t)(0u - (uint32_t)x) : x / y;
            return 1;
         case BUZZVM_INSTR_MOD: {
            if(y == 0) { buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "integer remainder of a division by zero"); return 0; }
            int32_t r = (y == -1) ? 0 : x % y;
            /* The result has the sign of the divisor */
            if(r != 0 && ((r < 0) != (y < 0))) r += y;
            a->u.i = r;
            return 1;
         }
         case BUZZVM_INSTR_POW:
            *a = buzzval_float((buzz_float_t)pow((double)x, (double)y));
            return 1;
      }
   }
   if(!ISNUM(a->type) || !ISNUM(b.type)) {
      buzzvm_err_operands(vm, names[op], *a, b);
      return 0;
   }
   buzz_float_t x = TOF(*a), y = TOF(b), r;
   switch(op) {
      case BUZZVM_INSTR_ADD: r = x + y; break;
      case BUZZVM_INSTR_SUB: r = x - y; break;
      case BUZZVM_INSTR_MUL: r = x * y; break;
      case BUZZVM_INSTR_DIV: r = x / y; break;
      case BUZZVM_INSTR_MOD:
         r = (buzz_float_t)fmod(x, y);
         if(r != 0 && ((r < 0) != (y < 0))) r += y;
         break;
      default: r = (buzz_float_t)pow(x, y); break;
   }
   *a = buzzval_float(r);
   return 1;
}

/* Bitwise operations; integers only */
static inline int buzzvm_bitwise(buzzvm_t vm, int op, buzzval_t* a, buzzval_t b) {
   if(a->type != BUZZTYPE_INT || b.type != BUZZTYPE_INT) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected integers, got %s and %s",
                      buzztype_desc[a->type], buzztype_desc[b.type]);
      return 0;
   }
   uint32_t x = (uint32_t)a->u.i, n = (uint32_t)b.u.i & 31;
   switch(op) {
      case BUZZVM_INSTR_BAND:   a->u.i = (int32_t)(x & (uint32_t)b.u.i); break;
      case BUZZVM_INSTR_BOR:    a->u.i = (int32_t)(x | (uint32_t)b.u.i); break;
      case BUZZVM_INSTR_LSHIFT: a->u.i = (int32_t)(x << n); break;
      default: /* arithmetic shift to the right */
         a->u.i = a->u.i < 0 ? (int32_t)~(~x >> n) : (int32_t)(x >> n);
         break;
   }
   return 1;
}

/* Comparisons into *a. Returns 0 on error. */
static inline int buzzvm_compare(buzzvm_t vm, int op, buzzval_t* a, buzzval_t b) {
   int r;
   if(a->type == BUZZTYPE_INT && b.type == BUZZTYPE_INT) {
      int32_t x = a->u.i, y = b.u.i;
      switch(op) {
         case BUZZVM_INSTR_EQ:  r = x == y; break;
         case BUZZVM_INSTR_NEQ: r = x != y; break;
         case BUZZVM_INSTR_GT:  r = x > y;  break;
         case BUZZVM_INSTR_GTE: r = x >= y; break;
         case BUZZVM_INSTR_LT:  r = x < y;  break;
         default:               r = x <= y; break;
      }
      *a = buzzval_int(r);
      return 1;
   }
   if(op == BUZZVM_INSTR_EQ || op == BUZZVM_INSTR_NEQ) {
      r = buzzval_eq(*a, b);
      *a = buzzval_int(op == BUZZVM_INSTR_EQ ? r : !r);
      return 1;
   }
   /* Functions are equal or different, never smaller or greater */
   int c = (a->type == BUZZTYPE_CLOSURE || b.type == BUZZTYPE_CLOSURE) ? BUZZCMP_NONE : buzzval_cmp(*a, b);
   if(c == BUZZCMP_NONE) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "can't compare %s and %s",
                      buzztype_desc[a->type], buzztype_desc[b.type]);
      return 0;
   }
   if(c == BUZZCMP_UNORDERED) r = 0;
   else switch(op) {
         case BUZZVM_INSTR_GT:  r = c > 0;  break;
         case BUZZVM_INSTR_GTE: r = c >= 0; break;
         case BUZZVM_INSTR_LT:  r = c < 0;  break;
         default:               r = c <= 0; break;
      }
   *a = buzzval_int(r);
   return 1;
}

/****************************************/
/****************************************/

/*
 * Calls and returns
 */

/* Pops the frame of the current function and pushes its return value */
static buzzvm_state buzzvm_return(buzzvm_t vm, int hasval) {
   buzzvm_int_t* v = VMI(vm);
   if(v->nframes < 2) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "return outside of a function");
      return vm->state;
   }
   buzzframe_t* f = v->frames + v->nframes - 1;
   buzzval_t ret = buzzval_nil();
   if(hasval) {
      if(v->sp <= f->sbase) {
         buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "no value to return");
         return vm->state;
      }
      ret = v->stack[v->sp - 1];
   }
   if(f->isswarm && !buzzdarray_isempty(v->swarmstack))
      buzzdarray_pop(v->swarmstack);
   v->sp = f->sbase;
   v->lp = f->lbase;
   vm->oldpc = vm->pc;
   vm->pc = f->retpc;
   --v->nframes;
   v->stack[v->sp++] = ret; /* the frame took at least the closure from the stack */
   buzzvm_sync_lsyms(vm);
   return vm->state;
}

buzzvm_state buzzvm_ret0(buzzvm_t vm) {
   return buzzvm_return(vm, 0);
}

buzzvm_state buzzvm_ret1(buzzvm_t vm) {
   return buzzvm_return(vm, 1);
}

/*
 * Calls a closure. The stack holds self, the closure and argc arguments (the
 * count is already popped). A Buzz function gets its frame and pc = its
 * address; a C function runs to the end.
 */
static buzzvm_state buzzvm_do_call(buzzvm_t vm, uint32_t argc, int isswrm, int32_t retpc) {
   buzzvm_int_t* v = VMI(vm);
   buzzframe_t* cur = v->frames + v->nframes - 1;
   if(BUZZ_UNLIKELY(v->sp - cur->sbase < argc + 2)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "a call needs self, the function and %u arguments", argc);
      return vm->state;
   }
   buzzval_t cv = v->stack[v->sp - argc - 1];
   if(BUZZ_UNLIKELY(cv.type != BUZZTYPE_CLOSURE)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected closure, got %s", buzztype_desc[cv.type]);
      return vm->state;
   }
   buzzobj_t c = cv.u.o;
   int isnative = c->c.value.isnative;
   if(BUZZ_UNLIKELY(!isnative && (c->c.value.ref < 0 || (uint32_t)c->c.value.ref >= v->nfuncs))) {
      buzzvm_seterror(vm, BUZZVM_ERROR_FLIST, NULL);
      return vm->state;
   }
   /* Buzz code starts at an instruction that was checked at load time */
   if(BUZZ_UNLIKELY(isnative && !buzzvm_checked(v, c->c.value.ref))) {
      buzzvm_seterror(vm, BUZZVM_ERROR_PC, NULL);
      return vm->state;
   }
   if(BUZZ_UNLIKELY(v->nframes >= v->maxdepth)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK,
                      "more than %u nested calls: is there an infinite recursion? (depth limit)",
                      v->maxdepth);
      return vm->state;
   }
   /* Local variables: the values of the closure, then the arguments */
   buzzclo_t* cl = buzzclo_of(c);
   uint32_t ncaps = c->c.value.ncaps;
   /* A function of the function table drops the arguments past its parameters */
   uint32_t nargs = argc;
   if(cl->fn != BUZZCLO_NOFN) {
      const buzzbcode_fun_t* fn = v->bc.funs + cl->fn;
      if(nargs > fn->nparams) nargs = fn->nparams;
      if(BUZZ_UNLIKELY(v->sp + fn->maxstack > v->scap)) buzzvm_grow_stack(v, fn->maxstack);
   }
   if(BUZZ_UNLIKELY(v->lp + ncaps + nargs > v->lcap)) buzzvm_grow_locals(v, ncaps + nargs);
   uint32_t lbase = v->lp;
   memcpy(v->locals + lbase, cl->caps, ncaps * sizeof(buzzval_t));
   memcpy(v->locals + lbase + ncaps, v->stack + v->sp - argc, nargs * sizeof(buzzval_t));
   buzzval_t self = v->stack[v->sp - argc - 2];
   if(self.type != BUZZTYPE_NIL && ncaps > 0) v->locals[lbase] = self;
   /* Take self, the closure and the arguments from the stack */
   v->sp -= argc + 2;
   buzzvm_push_frame(v, retpc, c, (uint8_t)isswrm, (uint8_t)!isnative);
   v->lp += ncaps + nargs;
   if(isnative) {
      vm->oldpc = vm->pc;
      vm->pc = c->c.value.ref;
      return vm->state;
   }
   /* C function */
   uint32_t frame = v->nframes - 1;
   uint32_t tmark = v->ntmp, pmark = v->npins;
   buzzvm_sync_lsyms(vm);
   vm->pc = retpc;
   ++v->cdepth;
   v->flist[c->c.value.ref](vm);
   --v->cdepth;
   /* A C function that did not return gets nil as return value */
   if(vm->state == BUZZVM_STATE_READY && v->nframes > frame &&
      v->frames[frame].isc && v->frames[frame].closure == c && v->frames[frame].lbase == lbase)
      buzzvm_ret0(vm);
   v->ntmp = tmark;
   v->npins = pmark;
   if(v->bytes + buzzstrman_bytes(vm->strings) > v->threshold) v->gcpending = 1;
   return vm->state;
}

buzzvm_state buzzvm_call(buzzvm_t vm, int isswrm) {
   buzzvm_int_t* v = VMI(vm);
   if(BUZZ_UNLIKELY(buzzvm_frame_size(vm) < 1 || v->stack[v->sp - 1].type != BUZZTYPE_INT)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "a call needs the number of arguments on the stack");
      return vm->state;
   }
   int32_t argc = v->stack[--v->sp].u.i;
   if(argc < 0) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "negative number of arguments");
      return vm->state;
   }
   return buzzvm_do_call(vm, (uint32_t)argc, isswrm, vm->pc);
}

/****************************************/
/****************************************/

/*
 * The interpreter
 */

#define BUZZVM_FOREVER UINT64_MAX

static buzzvm_state buzzvm_exec(buzzvm_t vm, uint32_t base, uint64_t budget) {
   buzzvm_int_t* v = VMI(vm);
   const uint8_t* code = vm->bcode;
   const uint32_t size = vm->bcode_size;
   int32_t pc = vm->pc;
   uint32_t sbase = v->frames[v->nframes - 1].sbase;
   uint32_t arg;

#define NEED(N) if(BUZZ_UNLIKELY(v->sp - sbase < (uint32_t)(N))) { \
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "%s needs %u values on the stack", \
                      buzzvm_instr_desc[code[pc]], (unsigned)(N)); goto out; }
#define TOP(I) (v->stack[v->sp - (I)])
#define PUSH(X) do { buzzval_t x_ = (X); \
      if(BUZZ_UNLIKELY(v->sp == v->scap)) buzzvm_grow_stack(v, 1); \
      v->stack[v->sp++] = x_; } while(0)
/* The check at load time makes sure that arguments are there and jumps land on instructions */
#define ARG() memcpy(&arg, code + pc + 1, 4)
#define JUMPTO(A) (pc = (int32_t)(A))
/* Where the code continues after a return or a C function, which may have moved it */
#define CHECKPC() if(BUZZ_UNLIKELY(!buzzvm_checked(v, pc))) { \
      buzzvm_seterror(vm, BUZZVM_ERROR_PC, NULL); goto out; }
#define FAILIF(C) if(BUZZ_UNLIKELY(C)) goto out

   (void)size;
   if(vm->state == BUZZVM_STATE_READY && !buzzvm_checked(v, pc)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_PC, NULL);
      return vm->state;
   }
   while(vm->state == BUZZVM_STATE_READY && budget-- > 0) {
      if(BUZZ_UNLIKELY(v->gcpending)) {
         vm->pc = pc;
         buzzheap_collect(vm);
      }
      vm->oldpc = pc;
      switch(code[pc]) {
         case BUZZVM_INSTR_NOP:
            ++pc;
            break;
         case BUZZVM_INSTR_DONE:
            vm->state = BUZZVM_STATE_DONE;
            goto out;
         case BUZZVM_INSTR_PUSHNIL:
            PUSH(buzzval_nil());
            ++pc;
            break;
         case BUZZVM_INSTR_DUP:
            NEED(1);
            PUSH(TOP(1));
            ++pc;
            break;
         case BUZZVM_INSTR_POP:
            NEED(1);
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_RET0:
         case BUZZVM_INSTR_RET1:
            vm->pc = pc;
            if(buzzvm_return(vm, code[pc] == BUZZVM_INSTR_RET1) != BUZZVM_STATE_READY) goto out;
            pc = vm->pc;
            sbase = v->frames[v->nframes - 1].sbase;
            if(v->nframes <= base) goto out;
            CHECKPC();
            break;
         case BUZZVM_INSTR_ADD:
            NEED(2);
            if(BUZZ_LIKELY(TOP(2).type == BUZZTYPE_INT && TOP(1).type == BUZZTYPE_INT))
               TOP(2).u.i = (int32_t)((uint32_t)TOP(2).u.i + (uint32_t)TOP(1).u.i);
            else FAILIF(!buzzvm_arith(vm, BUZZVM_INSTR_ADD, &TOP(2), TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_SUB:
            NEED(2);
            if(BUZZ_LIKELY(TOP(2).type == BUZZTYPE_INT && TOP(1).type == BUZZTYPE_INT))
               TOP(2).u.i = (int32_t)((uint32_t)TOP(2).u.i - (uint32_t)TOP(1).u.i);
            else FAILIF(!buzzvm_arith(vm, BUZZVM_INSTR_SUB, &TOP(2), TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_MUL:
         case BUZZVM_INSTR_DIV:
         case BUZZVM_INSTR_MOD:
         case BUZZVM_INSTR_POW:
            NEED(2);
            FAILIF(!buzzvm_arith(vm, code[pc], &TOP(2), TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_UNM:
            NEED(1);
            if(TOP(1).type == BUZZTYPE_INT) TOP(1).u.i = (int32_t)(0u - (uint32_t)TOP(1).u.i);
            else if(TOP(1).type == BUZZTYPE_FLOAT) TOP(1).u.f = -TOP(1).u.f;
            else {
               buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "'-' needs a number, got %s", buzztype_desc[TOP(1).type]);
               goto out;
            }
            ++pc;
            break;
         case BUZZVM_INSTR_LAND:
            NEED(2);
            TOP(2) = buzzval_int(buzzval_istrue(TOP(2)) && buzzval_istrue(TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_LOR:
            NEED(2);
            TOP(2) = buzzval_int(buzzval_istrue(TOP(2)) || buzzval_istrue(TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_LNOT:
            NEED(1);
            TOP(1) = buzzval_int(!buzzval_istrue(TOP(1)));
            ++pc;
            break;
         case BUZZVM_INSTR_BAND:
         case BUZZVM_INSTR_BOR:
         case BUZZVM_INSTR_LSHIFT:
         case BUZZVM_INSTR_RSHIFT:
            NEED(2);
            FAILIF(!buzzvm_bitwise(vm, code[pc], &TOP(2), TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_BNOT:
            NEED(1);
            if(TOP(1).type != BUZZTYPE_INT) {
               buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected integer, got %s", buzztype_desc[TOP(1).type]);
               goto out;
            }
            TOP(1).u.i = ~TOP(1).u.i;
            ++pc;
            break;
         case BUZZVM_INSTR_EQ:
         case BUZZVM_INSTR_NEQ:
         case BUZZVM_INSTR_GT:
         case BUZZVM_INSTR_GTE:
         case BUZZVM_INSTR_LT:
         case BUZZVM_INSTR_LTE:
            NEED(2);
            FAILIF(!buzzvm_compare(vm, code[pc], &TOP(2), TOP(1)));
            --v->sp;
            ++pc;
            break;
         case BUZZVM_INSTR_GLOAD: {
            NEED(1);
            if(BUZZ_UNLIKELY(TOP(1).type != BUZZTYPE_STRING)) {
               buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected string, got %s", buzztype_desc[TOP(1).type]);
               goto out;
            }
            uint32_t sid = TOP(1).u.o->s.value.sid;
            TOP(1) = sid < v->gcap ? v->globals[sid] : buzzval_nil();
            ++pc;
            break;
         }
         case BUZZVM_INSTR_GSTORE: {
            NEED(2);
            if(BUZZ_UNLIKELY(TOP(2).type != BUZZTYPE_STRING)) {
               buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "expected string, got %s", buzztype_desc[TOP(2).type]);
               goto out;
            }
            uint32_t sid = TOP(2).u.o->s.value.sid;
            if(BUZZ_LIKELY(sid < v->gcap)) v->globals[sid] = TOP(1);
            else buzzvm_setglobal(v, sid, TOP(1));
            v->sp -= 2;
            ++pc;
            break;
         }
         case BUZZVM_INSTR_PUSHT:
            PUSH(buzzval_obj(buzzheap_newtable(vm)));
            ++pc;
            break;
         case BUZZVM_INSTR_TPUT:
            NEED(3);
            if(!buzzvm_tput_val(vm, TOP(3), TOP(2), TOP(1))) goto out;
            v->sp -= 3;
            ++pc;
            break;
         case BUZZVM_INSTR_TGET: {
            NEED(2);
            buzzval_t t = TOP(2), k = TOP(1), r;
            if(BUZZ_LIKELY(t.type == BUZZTYPE_TABLE)) {
               buzztbl_int_t* tb = buzztbl_int(t.u.o);
               if(tb->icap == 0 && k.type == BUZZTYPE_INT) {
                  /* An array */
                  r = (k.u.i >= 0 && (uint32_t)k.u.i < tb->nslots) ? tb->entries[k.u.i].value : buzzval_nil();
                  TOP(2) = r;
                  --v->sp;
                  ++pc;
                  break;
               }
            }
            if(!buzzvm_tget_val(vm, t, k, &r)) goto out;
            TOP(2) = r;
            --v->sp;
            ++pc;
            break;
         }
         case BUZZVM_INSTR_CALLC:
         case BUZZVM_INSTR_CALLS: {
            int isswarm = code[pc] == BUZZVM_INSTR_CALLS;
            NEED(1);
            if(BUZZ_UNLIKELY(TOP(1).type != BUZZTYPE_INT || TOP(1).u.i < 0)) {
               buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "a call needs the number of arguments on the stack");
               goto out;
            }
            uint32_t argc = (uint32_t)TOP(1).u.i;
            --v->sp;
            vm->pc = pc + 1;
            if(buzzvm_do_call(vm, argc, isswarm, pc + 1) != BUZZVM_STATE_READY) goto out;
            /* A Buzz function: jump to it. A C function: it ran, go on. */
            pc = vm->pc;
            sbase = v->frames[v->nframes - 1].sbase;
            if(v->nframes <= base) goto out;
            CHECKPC();
            break;
         }
         case BUZZVM_INSTR_PUSHF: {
            ARG();
            float f;
            memcpy(&f, &arg, 4);
            PUSH(buzzval_float(f));
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_PUSHI:
            ARG();
            PUSH(buzzval_int((int32_t)arg));
            pc += 5;
            break;
         case BUZZVM_INSTR_PUSHS: {
            ARG();
            buzzobj_t s = buzzstrman_obj(vm->strings, arg);
            if(BUZZ_UNLIKELY(!s)) {
               buzzvm_seterror(vm, BUZZVM_ERROR_STRING, "id read = %" PRIu32, arg);
               goto out;
            }
            PUSH(buzzval_obj(s));
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_PUSHCN:
         case BUZZVM_INSTR_PUSHCC:
            ARG();
            PUSH(buzzval_obj(buzzheap_newclosure(vm, (int32_t)arg, code[pc] == BUZZVM_INSTR_PUSHCN, 1)));
            pc += 5;
            break;
         case BUZZVM_INSTR_PUSHL: {
            ARG();
            /* A lambda gets a copy of the local variables of its parent */
            uint32_t lbase = v->frames[v->nframes - 1].lbase;
            uint32_t n = v->lp - lbase;
            buzzobj_t c = buzzheap_newclosure(vm, (int32_t)arg, 1, n ? n : 1);
            if(n) memcpy(buzzclo_of(c)->caps, v->locals + lbase, n * sizeof(buzzval_t));
            PUSH(buzzval_obj(c));
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_LLOAD: {
            ARG();
            uint64_t i = (uint64_t)v->frames[v->nframes - 1].lbase + arg;
            /* A missing argument is nil; a shared variable gives its value */
            PUSH(i < v->lp ? buzzval_deref(v->locals[i]) : buzzval_nil());
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_LSTORE:
         case BUZZVM_INSTR_LCELL: {
            ARG();
            NEED(1);
            uint64_t i = (uint64_t)v->frames[v->nframes - 1].lbase + arg;
            if(BUZZ_UNLIKELY(i >= v->lp)) {
               /* The slots in between are nil: they are missing arguments */
               if(i - v->lp > 1000000) {
                  buzzvm_seterror(vm, BUZZVM_ERROR_LNUM, "local variable %" PRIu32 " out of range", arg);
                  goto out;
               }
               uint32_t n = (uint32_t)(i + 1 - v->lp);
               if(v->lp + n > v->lcap) buzzvm_grow_locals(v, n);
               while(v->lp <= i) v->locals[v->lp++] = buzzval_nil();
            }
            if(code[pc] == BUZZVM_INSTR_LCELL)
               /* A new shared variable */
               v->locals[i] = buzzval_obj(buzzheap_newcell(vm, TOP(1)));
            else if(BUZZ_UNLIKELY(v->locals[i].type == BUZZTYPE_CELL))
               buzzcell_of(v->locals[i].u.o)->val = TOP(1);
            else
               v->locals[i] = TOP(1);
            --v->sp;
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_CLOSURE: {
            ARG();
            /* self and the captures, from the local slots of the function that runs */
            const buzzbcode_fun_t* fn = v->bc.funs + arg;
            buzzobj_t c = buzzheap_newclosure(vm, (int32_t)fn->entry, 1, 1u + fn->ncaps);
            buzzclo_t* cl = buzzclo_of(c);
            cl->fn = arg;
            uint32_t lbase = v->frames[v->nframes - 1].lbase;
            if(lbase < v->lp) cl->caps[0] = v->locals[lbase];
            for(uint32_t k = 0; k < fn->ncaps; ++k) {
               uint32_t i = lbase + fn->caps[k];
               if(i < v->lp) cl->caps[k + 1] = v->locals[i];
            }
            PUSH(buzzval_obj(c));
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_LREMOVE: {
            ARG();
            uint32_t n = v->lp - v->frames[v->nframes - 1].lbase;
            if(arg > n) {
               buzzvm_seterror(vm, BUZZVM_ERROR_LNUM, "not enough local symbols in stack");
               goto out;
            }
            v->lp -= arg;
            pc += 5;
            break;
         }
         case BUZZVM_INSTR_JUMP:
            ARG();
            JUMPTO(arg);
            break;
         case BUZZVM_INSTR_JUMPZ:
            ARG();
            NEED(1);
            if(!buzzval_istrue(TOP(1))) { --v->sp; JUMPTO(arg); }
            else { --v->sp; pc += 5; }
            break;
         case BUZZVM_INSTR_JUMPNZ:
            ARG();
            NEED(1);
            if(buzzval_istrue(TOP(1))) { --v->sp; JUMPTO(arg); }
            else { --v->sp; pc += 5; }
            break;
         default:
            buzzvm_seterror(vm, BUZZVM_ERROR_INSTR, NULL);
            goto out;
      }
   }
  out:
   vm->pc = pc;
   return vm->state;
#undef NEED
#undef TOP
#undef PUSH
#undef ARG
#undef JUMPTO
#undef CHECKPC
#undef FAILIF
}

buzzvm_state buzzvm_run(buzzvm_t vm, uint32_t base) {
   return buzzvm_exec(vm, base, BUZZVM_FOREVER);
}

buzzvm_state buzzvm_step(buzzvm_t vm) {
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   buzzvm_tmp_reset(VMI(vm));
   return buzzvm_exec(vm, 0, 1);
}

buzzvm_state buzzvm_execute_script(buzzvm_t vm) {
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   buzzvm_tmp_reset(VMI(vm));
   return buzzvm_exec(vm, 0, BUZZVM_FOREVER);
}

/****************************************/
/****************************************/

buzzvm_state buzzvm_closure_call(buzzvm_t vm,
                                 uint32_t argc) {
   buzzvm_int_t* v = VMI(vm);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   if(buzzvm_frame_size(vm) < (int64_t)argc + 1) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "closure call: expected the closure and %u arguments", argc);
      return vm->state;
   }
   buzzvm_tmp_reset(v);
   /* Insert nil as self right before the closure */
   if(v->sp == v->scap) buzzvm_grow_stack(v, 1);
   memmove(v->stack + v->sp - argc, v->stack + v->sp - argc - 1, (argc + 1) * sizeof(buzzval_t));
   v->stack[v->sp - argc - 1] = buzzval_nil();
   ++v->sp;
   /* Call the closure and run until it returns */
   uint32_t base = v->nframes;
   if(buzzvm_do_call(vm, argc, 0, vm->pc) != BUZZVM_STATE_READY) return vm->state;
   if(v->nframes > base) buzzvm_exec(vm, base, BUZZVM_FOREVER);
   return vm->state;
}

/****************************************/
/****************************************/

buzzvm_state buzzvm_function_call(buzzvm_t vm,
                                  const char* fname,
                                  uint32_t argc) {
   buzzvm_int_t* v = VMI(vm);
   /* Reset the VM state if it's DONE */
   if(vm->state == BUZZVM_STATE_DONE)
      vm->state = BUZZVM_STATE_READY;
   /* Don't continue if the VM has an error */
   if(vm->state != BUZZVM_STATE_READY)
      return vm->state;
   if(buzzvm_frame_size(vm) < (int64_t)argc) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "function '%s()': expected %u arguments on the stack", fname, argc);
      return vm->state;
   }
   /* Get the function */
   uint32_t sid = buzzvm_string_register(vm, fname, 0);
   buzzval_t c = sid < v->gcap ? v->globals[sid] : buzzval_nil();
   if(c.type == BUZZTYPE_NIL) {
      buzzvm_seterror(vm,
                      BUZZVM_ERROR_TYPE,
                      "cannot find function '%s()'",
                      fname);
      return vm->state;
   }
   if(c.type != BUZZTYPE_CLOSURE) {
      buzzvm_seterror(vm,
                      BUZZVM_ERROR_TYPE,
                      "function '%s()': expected closure, got %s",
                      fname,
                      buzztype_desc[c.type]);
      return vm->state;
   }
   /* Put the closure before the arguments */
   if(v->sp == v->scap) buzzvm_grow_stack(v, 1);
   memmove(v->stack + v->sp - argc + 1, v->stack + v->sp - argc, argc * sizeof(buzzval_t));
   v->stack[v->sp - argc] = c;
   ++v->sp;
   /* Call the closure */
   return buzzvm_closure_call(vm, argc);
}

/****************************************/
/****************************************/

uint32_t buzzvm_function_register(buzzvm_t vm,
                                  buzzvm_funp funp) {
   buzzvm_int_t* v = VMI(vm);
   /* Look for function pointer to avoid duplicates */
   for(uint32_t i = 0; i < v->nfuncs; ++i)
      if(v->flist[i] == funp) return i;
   if(v->nfuncs == v->flcap) {
      v->flcap *= 2;
      v->flist = (buzzvm_funp*)realloc(v->flist, v->flcap * sizeof(buzzvm_funp));
   }
   v->flist[v->nfuncs] = funp;
   return v->nfuncs++;
}

/****************************************/
/****************************************/

/*
 * The stack API
 */

#define buzzvm_api_need(vm, N)                                          \
   if(BUZZ_UNLIKELY(buzzvm_frame_size(vm) < (N))) {                     \
      buzzvm_seterror((vm), BUZZVM_ERROR_STACK, "stack idx %u out of bounds", (unsigned)(N)); \
      return (vm)->state;                                               \
   }

buzzvm_state buzzvm_pop(buzzvm_t vm) {
   if(buzzvm_frame_size(vm) < 1) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "empty stack");
      return vm->state;
   }
   --VMI(vm)->sp;
   return vm->state;
}

buzzvm_state buzzvm_dup(buzzvm_t vm) {
   if(buzzvm_frame_size(vm) < 1) {
      buzzvm_seterror(vm, BUZZVM_ERROR_STACK, "empty stack");
      return vm->state;
   }
   buzzvm_pushval(VMI(vm), VMI(vm)->stack[VMI(vm)->sp - 1]);
   return vm->state;
}

buzzvm_state buzzvm_push(buzzvm_t vm, buzzobj_t v) {
   buzzvm_pushval(VMI(vm), buzzvm_obj2val(vm, v));
   return vm->state;
}

buzzvm_state buzzvm_pushu(buzzvm_t vm, void* v) {
   buzzobj_t o = &((buzzhobj_t*)buzzheap_alloc(vm, BUZZTYPE_USERDATA, sizeof(buzzhobj_t)))->obj;
   o->u.value = v;
   buzzvm_pushval(VMI(vm), buzzval_obj(o));
   return vm->state;
}

buzzvm_state buzzvm_pushnil(buzzvm_t vm) {
   buzzvm_pushval(VMI(vm), buzzval_nil());
   return vm->state;
}

buzzvm_state buzzvm_pushc(buzzvm_t vm, int32_t rfrnc, int32_t nat) {
   buzzvm_pushval(VMI(vm), buzzval_obj(buzzheap_newclosure(vm, rfrnc, nat ? 1 : 0, 1)));
   return vm->state;
}

buzzvm_state buzzvm_pushi(buzzvm_t vm, int32_t v) {
   buzzvm_pushval(VMI(vm), buzzval_int(v));
   return vm->state;
}

buzzvm_state buzzvm_pushf(buzzvm_t vm, float v) {
   buzzvm_pushval(VMI(vm), buzzval_float(v));
   return vm->state;
}

buzzvm_state buzzvm_pushs(buzzvm_t vm, uint32_t strid) {
   buzzobj_t s = buzzstrman_obj(vm->strings, strid);
   if(!s) {
      buzzvm_seterror(vm,
                      BUZZVM_ERROR_STRING,
                      "id read = %" PRIu32,
                      strid);
      return vm->state;
   }
   buzzvm_pushval(VMI(vm), buzzval_obj(s));
   return vm->state;
}

buzzvm_state buzzvm_pushl(buzzvm_t vm, int32_t addr) {
   buzzvm_int_t* v = VMI(vm);
   uint32_t lbase = v->frames[v->nframes - 1].lbase;
   uint32_t n = v->lp - lbase;
   buzzobj_t c = buzzheap_newclosure(vm, addr, 1, n ? n : 1);
   if(n) memcpy(buzzclo_of(c)->caps, v->locals + lbase, n * sizeof(buzzval_t));
   buzzvm_pushval(v, buzzval_obj(c));
   return vm->state;
}

buzzvm_state buzzvm_tput(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 3);
   buzzval_t t = v->stack[v->sp - 3], k = v->stack[v->sp - 2], x = v->stack[v->sp - 1];
   v->sp -= 3;
   buzzvm_tput_val(vm, t, k, x);
   return vm->state;
}

buzzvm_state buzzvm_tget(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 2);
   buzzval_t t = v->stack[v->sp - 2], k = v->stack[v->sp - 1], r;
   v->sp -= 2;
   if(!buzzvm_tget_val(vm, t, k, &r)) return vm->state;
   v->stack[v->sp++] = r;
   return vm->state;
}

buzzvm_state buzzvm_gload(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_STRING);
   uint32_t sid = v->stack[v->sp - 1].u.o->s.value.sid;
   v->stack[v->sp - 1] = sid < v->gcap ? v->globals[sid] : buzzval_nil();
   return vm->state;
}

buzzvm_state buzzvm_gstore(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 2);
   buzzvm_type_assert(vm, 2, BUZZTYPE_STRING);
   uint32_t sid = v->stack[v->sp - 2].u.o->s.value.sid;
   buzzvm_setglobal(v, sid, v->stack[v->sp - 1]);
   v->sp -= 2;
   return vm->state;
}

#define buzzvm_api_binop(NAME, FUN, OP)                                 \
   buzzvm_state NAME(buzzvm_t vm) {                                     \
      buzzvm_int_t* v = VMI(vm);                                        \
      buzzvm_api_need(vm, 2);                                           \
      if(FUN(vm, OP, v->stack + v->sp - 2, v->stack[v->sp - 1])) --v->sp; \
      return vm->state;                                                 \
   }

buzzvm_api_binop(buzzvm_add, buzzvm_arith, BUZZVM_INSTR_ADD)
buzzvm_api_binop(buzzvm_sub, buzzvm_arith, BUZZVM_INSTR_SUB)
buzzvm_api_binop(buzzvm_mul, buzzvm_arith, BUZZVM_INSTR_MUL)
buzzvm_api_binop(buzzvm_div, buzzvm_arith, BUZZVM_INSTR_DIV)
buzzvm_api_binop(buzzvm_mod, buzzvm_arith, BUZZVM_INSTR_MOD)
buzzvm_api_binop(buzzvm_pow, buzzvm_arith, BUZZVM_INSTR_POW)
buzzvm_api_binop(buzzvm_band, buzzvm_bitwise, BUZZVM_INSTR_BAND)
buzzvm_api_binop(buzzvm_bor, buzzvm_bitwise, BUZZVM_INSTR_BOR)
buzzvm_api_binop(buzzvm_lshift, buzzvm_bitwise, BUZZVM_INSTR_LSHIFT)
buzzvm_api_binop(buzzvm_rshift, buzzvm_bitwise, BUZZVM_INSTR_RSHIFT)
buzzvm_api_binop(buzzvm_eq, buzzvm_compare, BUZZVM_INSTR_EQ)
buzzvm_api_binop(buzzvm_neq, buzzvm_compare, BUZZVM_INSTR_NEQ)
buzzvm_api_binop(buzzvm_gt, buzzvm_compare, BUZZVM_INSTR_GT)
buzzvm_api_binop(buzzvm_gte, buzzvm_compare, BUZZVM_INSTR_GTE)
buzzvm_api_binop(buzzvm_lt, buzzvm_compare, BUZZVM_INSTR_LT)
buzzvm_api_binop(buzzvm_lte, buzzvm_compare, BUZZVM_INSTR_LTE)

buzzvm_state buzzvm_unm(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 1);
   buzzval_t* x = v->stack + v->sp - 1;
   if(x->type == BUZZTYPE_INT) x->u.i = (int32_t)(0u - (uint32_t)x->u.i);
   else if(x->type == BUZZTYPE_FLOAT) x->u.f = -x->u.f;
   else buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "'-' needs a number, got %s", buzztype_desc[x->type]);
   return vm->state;
}

buzzvm_state buzzvm_land(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 2);
   v->stack[v->sp - 2] = buzzval_int(buzzval_istrue(v->stack[v->sp - 2]) && buzzval_istrue(v->stack[v->sp - 1]));
   --v->sp;
   return vm->state;
}

buzzvm_state buzzvm_lor(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 2);
   v->stack[v->sp - 2] = buzzval_int(buzzval_istrue(v->stack[v->sp - 2]) || buzzval_istrue(v->stack[v->sp - 1]));
   --v->sp;
   return vm->state;
}

buzzvm_state buzzvm_lnot(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 1);
   v->stack[v->sp - 1] = buzzval_int(!buzzval_istrue(v->stack[v->sp - 1]));
   return vm->state;
}

buzzvm_state buzzvm_bnot(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_INT);
   v->stack[v->sp - 1].u.i = ~v->stack[v->sp - 1].u.i;
   return vm->state;
}

buzzvm_state buzzvm_lload(buzzvm_t vm, uint32_t idx) {
   buzzval_t* x = buzzvm_local(vm, idx);
   if(!x) {
      buzzvm_seterror(vm,
                      BUZZVM_ERROR_LNUM,
                      "not enough local symbols in stack (maybe you called a function with an insufficient number of parameters?)"
         );
      return vm->state;
   }
   buzzvm_pushval(VMI(vm), buzzval_deref(*x));
   return vm->state;
}

buzzvm_state buzzvm_lstore(buzzvm_t vm, uint32_t idx) {
   buzzvm_int_t* v = VMI(vm);
   buzzvm_api_need(vm, 1);
   buzzval_t x = v->stack[--v->sp];
   uint32_t i = v->frames[v->nframes - 1].lbase + idx;
   if(i >= v->lp) {
      /* Past the end, the slots in between are nil: they are missing arguments */
      if(i + 1 - v->lp + v->lp > v->lcap) buzzvm_grow_locals(v, i + 1 - v->lp);
      while(v->lp <= i) v->locals[v->lp++] = buzzval_nil();
   }
   if(v->locals[i].type == BUZZTYPE_CELL) buzzcell_of(v->locals[i].u.o)->val = x;
   else v->locals[i] = x;
   buzzvm_sync_lsyms(vm);
   return vm->state;
}

buzzvm_state buzzvm_lremove(buzzvm_t vm, uint32_t num) {
   buzzvm_int_t* v = VMI(vm);
   uint32_t n = v->lp - v->frames[v->nframes - 1].lbase;
   if(num > n) {
      buzzvm_seterror(vm,
                      BUZZVM_ERROR_LNUM,
                      "not enough local symbols in stack"
         );
      return vm->state;
   }
   v->lp -= num;
   buzzvm_sync_lsyms(vm);
   return vm->state;
}

/****************************************/
/****************************************/
