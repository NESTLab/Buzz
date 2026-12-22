#ifndef BUZZVM_INT_H
#define BUZZVM_INT_H

/*
 * The inside of the VM: values, heap objects, tables, strings and the private
 * part of struct buzzvm_s. Only the files of libbuzz include this header; it
 * is not installed.
 *
 * Values
 *   A value is 16 bytes: a type and an int, a float or a pointer. Nil and
 *   numbers are stored in the value itself. Strings, tables, closures and user
 *   data are heap objects, and the value points to their union buzzobj_u, so a
 *   buzzobj_t for them is the pointer itself. For nil and numbers, the C API
 *   hands out copies in a scratch area (see "Temporaries" below).
 *
 * Heap objects
 *   Every heap object starts with a buzzgc_t header, followed by the public
 *   union buzzobj_u, then data that depends on the type (the entries of a
 *   table, the values a closure carries). Strings are an exception: the
 *   string manager owns them (struct buzzstr_s).
 *
 * Determinism
 *   Nothing a script can see depends on addresses: tables are visited in the
 *   order of insertion, and objects are ordered by their serial number.
 */

#include "buzzvm.h"
#include "buzzbcode.h"
#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__) || defined(__clang__)
#  define BUZZ_LIKELY(x)   __builtin_expect(!!(x), 1)
#  define BUZZ_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#  define BUZZ_LIKELY(x)   (x)
#  define BUZZ_UNLIKELY(x) (x)
#endif

/****************************************/
/* Values                               */
/****************************************/

typedef struct buzzval_s {
   uint32_t type;     /* BUZZTYPE_* */
   union {
      int32_t      i;
      buzz_float_t f;
      buzzobj_t    o; /* heap object or interned string */
   } u;
} buzzval_t;

static inline buzzval_t buzzval_nil() { buzzval_t v; v.type = BUZZTYPE_NIL; v.u.o = NULL; return v; }
static inline buzzval_t buzzval_int(int32_t i) { buzzval_t v; v.type = BUZZTYPE_INT; v.u.o = NULL; v.u.i = i; return v; }
static inline buzzval_t buzzval_float(buzz_float_t f) { buzzval_t v; v.type = BUZZTYPE_FLOAT; v.u.o = NULL; v.u.f = f; return v; }
static inline buzzval_t buzzval_obj(buzzobj_t o) { buzzval_t v; v.type = o->o.type; v.u.o = o; return v; }

/* nil, 0 and 0.0 are false (D2) */
static inline int buzzval_istrue(buzzval_t v) {
   return !(v.type == BUZZTYPE_NIL ||
            (v.type == BUZZTYPE_INT && v.u.i == 0) ||
            (v.type == BUZZTYPE_FLOAT && v.u.f == 0));
}

/****************************************/
/* Heap objects                         */
/****************************************/

/* Values of the marker of an object */
#define BUZZOBJ_WHITE   0      /* not reached (yet) by the collector */
#define BUZZOBJ_BLACK   1      /* reached */
#define BUZZOBJ_STATIC  0xFFFE /* outside any heap, made by buzzobj_new() */
#define BUZZOBJ_SCRATCH 0xFFFF /* a copy of a number or nil, see buzzvm_tmp_obj() */

typedef struct buzzgc_s {
   struct buzzgc_s* next; /* next object of the heap */
   uint32_t serial;       /* order of creation: compares tables and user data */
   uint32_t size;         /* bytes, for the collector */
} buzzgc_t;

typedef struct buzzhobj_s {
   buzzgc_t gc;
   union buzzobj_u obj;
} buzzhobj_t;

#define buzzhobj_of(OBJ) ((buzzhobj_t*)((char*)(OBJ) - offsetof(buzzhobj_t, obj)))

/* A closure: the code and the values it carries. caps[0] is self. */
typedef struct buzzclo_s {
   buzzgc_t gc;
   union buzzobj_u obj;
   uint32_t fn;       /* its function in the function table, or BUZZCLO_NOFN */
   buzzval_t caps[];
} buzzclo_t;

#define buzzclo_of(OBJ) ((buzzclo_t*)((char*)(OBJ) - offsetof(buzzclo_t, obj)))

/* A closure that is not in the function table: C functions, and bytecode of version 1 */
#define BUZZCLO_NOFN UINT32_MAX

/*
 * A cell: a local variable that closures share (D1). Cells are only in local slots and in
 * the captures of closures; lload and buzzvm_lload() give their value, so scripts and C code
 * never see them.
 */
#define BUZZTYPE_CELL 7

typedef struct buzzcell_s {
   buzzgc_t gc;
   union buzzobj_u obj; /* type BUZZTYPE_CELL */
   buzzval_t val;
} buzzcell_t;

#define buzzcell_of(OBJ) ((buzzcell_t*)((char*)(OBJ) - offsetof(buzzcell_t, obj)))

/* The value of a local slot: a cell gives the value it holds */
static inline buzzval_t buzzval_deref(buzzval_t v) {
   return BUZZ_UNLIKELY(v.type == BUZZTYPE_CELL) ? buzzcell_of(v.u.o)->val : v;
}

/****************************************/
/* Tables                               */
/****************************************/

/*
 * Entries are kept in the order of insertion; a removed entry stays as a hole
 * (key nil) until the table is compacted. The index is an open-addressing
 * hash table of entry positions + 1 (0 = free slot). A table whose entry i has
 * key i, for all i, has no index at all ("array").
 */
typedef struct buzztbl_entry_s {
   buzzval_t key;
   buzzval_t value;
} buzztbl_entry_t;

typedef struct buzztbl_int_s {
   struct buzztbl_s pub;     /* pub.size: number of entries */
   uint32_t nslots;          /* entries used, holes included */
   uint32_t cap;             /* capacity of entries */
   uint32_t icap;            /* slots in index (power of 2), 0 = array */
   uint32_t iters;           /* iterations running: no compaction */
   buzztbl_entry_t* entries;
   uint32_t* index;
} buzztbl_int_t;

typedef struct buzztblobj_s {
   buzzgc_t gc;
   union buzzobj_u obj;
   buzztbl_int_t tbl;
} buzztblobj_t;

#define buzztbl_int(OBJ) (&((buzztblobj_t*)((char*)(OBJ) - offsetof(buzztblobj_t, obj)))->tbl)

/* Result of buzztbl_checkkey() */
#define BUZZTBL_KEY_OK  0
#define BUZZTBL_KEY_BAD 1 /* type that can't be a key */
#define BUZZTBL_KEY_NAN 2

extern void buzztbl_init(buzztbl_int_t* t);
extern void buzztbl_free(buzztbl_int_t* t);
/* Normalizes a key (an integral float becomes an int) and says if it can be one */
extern int buzztbl_checkkey(buzzval_t* k);
/* The value for k (already checked), or NULL */
extern buzzval_t* buzztbl_find(buzztbl_int_t* t, buzzval_t k);
/* Sets k to v (k checked); v nil removes k. Returns the bytes allocated or freed. */
extern int64_t buzztbl_set(buzztbl_int_t* t, buzzval_t k, buzzval_t v);
/* Bytes used by the entries and the index, for the collector */
extern size_t buzztbl_bytes(buzztbl_int_t* t);

/* Iteration: entries present at the start, in order; holes are skipped */
static inline uint32_t buzztbl_iter_begin(buzztbl_int_t* t) { ++t->iters; return t->nslots; }
static inline void buzztbl_iter_end(buzztbl_int_t* t) { --t->iters; }

/****************************************/
/* Strings                              */
/****************************************/

typedef struct buzzstr_s {
   struct buzzstr_s* next; /* next string in the same bucket */
   uint32_t hash;
   uint32_t len;
   uint8_t protect;
   union buzzobj_u obj;    /* type STRING, s.value.sid, s.value.str = chars */
   char chars[];
} buzzstr_t;

#define buzzstr_of(OBJ) ((buzzstr_t*)((char*)(OBJ) - offsetof(buzzstr_t, obj)))

extern uint32_t buzzstr_hash(const char* s, size_t len);
/* The string object for an id, or NULL */
extern buzzobj_t buzzstrman_obj(buzzstrman_t sm, uint32_t sid);
/* The interned string object for a C string, created if needed */
extern buzzobj_t buzzstrman_intern(buzzstrman_t sm, const char* str, int protect);
/* Bytes the string manager uses */
extern size_t buzzstrman_bytes(buzzstrman_t sm);
/* 1 if o is a string object owned by sm */
extern int buzzstrman_owns(buzzstrman_t sm, buzzobj_t o);

/****************************************/
/* The private part of the VM           */
/****************************************/

typedef struct buzzframe_s {
   int32_t retpc;     /* where to go on return; -1 when called from C */
   uint32_t sbase;    /* first operand of the frame */
   uint32_t lbase;    /* first local variable of the frame */
   buzzobj_t closure; /* function being run, NULL for the global code */
   uint32_t tmpmark;  /* temporaries of a C function, freed on return */
   uint32_t pinmark;
   uint8_t isswarm;
   uint8_t isc;       /* 1 for a C function */
} buzzframe_t;

typedef struct buzzvm_int_s {
   struct buzzvm_s pub;
   /* Operands, local variables and frames */
   buzzval_t* stack;
   uint32_t sp, scap;
   buzzval_t* locals;
   uint32_t lp, lcap;
   buzzframe_t* frames;
   uint32_t nframes, fcap;
   uint32_t maxdepth;
   /* What buzzvm_lnum() reads: vm->lsyms->syms->size */
   struct buzzvm_lsyms_s lsyms;
   struct buzzdarray_s lsymsize;
   /* Global variables, indexed by the id of their name */
   buzzval_t* globals;
   uint32_t gcap;
   /* Heap */
   buzzgc_t* objs;
   size_t bytes;      /* bytes of the heap objects and their data */
   size_t threshold;  /* collect when bytes goes past it */
   uint32_t serial;
   uint8_t gcpending;
   buzzobj_t* gray;   /* marked objects still to scan */
   uint32_t ngray, graycap;
   /* Temporaries handed to C code: copies of numbers, and pinned objects */
   union buzzobj_u** tmpchunks;
   uint32_t ntmpchunks, ntmp;
   buzzobj_t* pins;
   uint32_t npins, pincap;
   uint32_t cdepth;   /* C functions and library code running */
   /* The bytecode, as buzzbcode_read() checked it */
   buzzbcode_t bc;
   /* Registered C functions */
   buzzvm_funp* flist;
   uint32_t nfuncs, flcap;
   /* Swarms and messages */
   buzzdarray_t swarmstack;
   uint16_t swarmbroadcast;
   buzzinmsg_queue_t inmsgs;
   buzzoutmsg_queue_t outmsgs;
   buzzdict_t vstigs;
   buzzdict_t listeners;  /* uint32_t string id -> buzzobj_t closure */
   /* Random numbers */
   int32_t* rngstate;
   uint32_t rngidx;
} buzzvm_int_t;

#define VMI(VM) ((buzzvm_int_t*)(VM))

/* 1 if an instruction checked at load time starts at pc */
static inline int buzzvm_checked(buzzvm_int_t* v, int32_t pc) {
   return pc >= 0 && (uint32_t)pc < v->bc.code_size && v->bc.checked &&
          ((v->bc.checked[(uint32_t)pc >> 3] >> ((uint32_t)pc & 7)) & 1);
}

/* Values <-> objects */
extern buzzobj_t buzzvm_val2obj(buzzvm_t vm, buzzval_t v);
extern buzzval_t buzzvm_obj2val(buzzvm_t vm, buzzobj_t o);

/* Stack, for library code */
extern void buzzvm_pushv(buzzvm_t vm, buzzval_t v);
static inline buzzval_t buzzvm_stack_val(buzzvm_t vm, uint32_t idx) { return VMI(vm)->stack[VMI(vm)->sp - idx]; }
static inline uint32_t buzzvm_frame_size(buzzvm_t vm) {
   buzzvm_int_t* v = VMI(vm);
   return v->sp - v->frames[v->nframes - 1].sbase;
}

/*
 * Library code that hands objects to C code, or runs closures while it holds
 * objects, opens a scope: the copies and pinned objects it gets stay valid
 * until it leaves the scope.
 */
static inline void buzzvm_tmp_enter(buzzvm_t vm, uint32_t* mark) {
   mark[0] = VMI(vm)->ntmp;
   mark[1] = VMI(vm)->npins;
   ++VMI(vm)->cdepth;
}
static inline void buzzvm_tmp_leave(buzzvm_t vm, const uint32_t* mark) {
   VMI(vm)->ntmp = mark[0];
   VMI(vm)->npins = mark[1];
   --VMI(vm)->cdepth;
}

/* Heap */
/* Keeps an object alive until the current C function returns */
extern void buzzheap_pin(buzzvm_t vm, buzzobj_t o);
extern void* buzzheap_alloc(buzzvm_t vm, uint16_t type, size_t size);
/* A closure; one of Buzz code gets its function of the table, if its entry is one */
extern buzzobj_t buzzheap_newclosure(buzzvm_t vm, int32_t ref, uint8_t isnative, uint32_t ncaps);
/* A copy of a closure, sharing its captures */
extern buzzobj_t buzzheap_copyclosure(buzzvm_t vm, buzzobj_t c);
extern buzzobj_t buzzheap_newcell(buzzvm_t vm, buzzval_t v);
extern buzzobj_t buzzheap_newtable(buzzvm_t vm);
/* Keeps a value beyond the current C function: boxes nil and numbers */
extern buzzobj_t buzzheap_keep(buzzvm_t vm, buzzobj_t o);
extern void buzzheap_mark_val(buzzvm_t vm, buzzval_t v);
extern void buzzheap_collect(buzzvm_t vm);
extern void buzzheap_free_all(buzzvm_t vm);
/* Tells the collector that a table changed size */
static inline void buzzheap_account(buzzvm_t vm, int64_t bytes) {
   buzzvm_int_t* v = VMI(vm);
   v->bytes += bytes;
   if(v->bytes > v->threshold) v->gcpending = 1;
}

/*
 * Tables, as the VM uses them: errors are set in the VM. They return 1 on
 * success and 0 on error, whatever the state of the VM was before.
 */
extern int buzzvm_tget_val(buzzvm_t vm, buzzval_t t, buzzval_t k, buzzval_t* v);
extern int buzzvm_tput_val(buzzvm_t vm, buzzval_t t, buzzval_t k, buzzval_t v);

/* Comparisons. buzzval_cmp() returns -1, 0, 1 or one of these. */
#define BUZZCMP_UNORDERED 2 /* NaN */
#define BUZZCMP_NONE      3 /* the types can't be ordered */
extern int buzzval_cmp(buzzval_t a, buzzval_t b);
extern int buzzval_eq(buzzval_t a, buzzval_t b);

/* Order of heap objects that don't compare by value */
static inline uint32_t buzzobj_serial(buzzobj_t o) {
   return o->o.marker == BUZZOBJ_STATIC || o->o.marker == BUZZOBJ_SCRATCH ? 0 : buzzhobj_of(o)->gc.serial;
}

/* Calls: runs the VM until the frame count is back to base */
extern buzzvm_state buzzvm_run(buzzvm_t vm, uint32_t base);
/* Sets lsyms->syms->size to the local count of the current frame */
extern void buzzvm_sync_lsyms(buzzvm_t vm);
/* The value of local variable idx of the current frame, or NULL */
extern buzzval_t* buzzvm_local(buzzvm_t vm, uint32_t idx);

#ifdef __cplusplus
}
#endif

#endif
