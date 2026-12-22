#include "buzzc_int.h"
#include <buzz/buzzvm.h>
#include <buzz/buzzasm.h>
#include <buzz/buzzbcode.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/*
 * Code generation.
 *
 * Layout of the code part of the bytecode (see buzzbcode.h for the header):
 *
 *   string table
 *   registration of the functions of the global scope: pushs name, closure n, gstore
 *   nop                      buzzvm_set_bcode() runs the code up to here
 *   the global code, then done
 *   the functions
 *
 * Each instruction takes the position of the part of the script it comes from: an operation
 * that fails points to its operator, a call to the name of the function.
 *
 * Closures are made with 'closure n', where n is the position of the function in the function
 * table; the table lists the slots the closure captures (D1). A captured variable that changes
 * after the capture lives in a cell: 'lcell' creates it, 'lload' and 'lstore' go through it.
 *
 * With --target=classic, the bytecode is that of Buzz 1, without header: the functions of the
 * global scope are made with 'pushcn entry', and the others with 'pushl entry', which copies all
 * the local slots of the function that runs. Default parameter values need the VM to give nil
 * for missing arguments: see buzzc_gen_defaults().
 */

/****************************************/
/****************************************/

struct buzzc_gen_s {
   buzzc_t c;
   /* The function being generated, NULL for the global code */
   buzzc_fun_t fun;
   /* Functions waiting to be generated, in the order of the function table */
   BUZZC_VEC(buzzc_fun_t) pending;
   /* Where break and continue go in the innermost loop */
   uint32_t lbreak;
   uint32_t lcontinue;
};
typedef struct buzzc_gen_s* buzzc_gen_t;

static void buzzc_gen_expr(buzzc_gen_t g, buzzc_node_t n);
static void buzzc_gen_stat(buzzc_gen_t g, buzzc_node_t n);

/****************************************/
/****************************************/

static void buzzc_emit(buzzc_gen_t g, uint8_t op, buzzc_pos_t pos) {
   struct buzzc_instr_s in;
   memset(&in, 0, sizeof(in));
   in.op = op;
   in.argkind = BUZZC_ARG_NONE;
   in.pos = pos;
   buzzc_vec_push(g->c, g->c->code, in);
}

static void buzzc_emit_i(buzzc_gen_t g, uint8_t op, int32_t arg, buzzc_pos_t pos) {
   buzzc_emit(g, op, pos);
   g->c->code.data[g->c->code.size - 1].argkind = BUZZC_ARG_INT;
   g->c->code.data[g->c->code.size - 1].arg.i = arg;
}

static void buzzc_emit_f(buzzc_gen_t g, float arg, buzzc_pos_t pos) {
   buzzc_emit(g, BUZZVM_INSTR_PUSHF, pos);
   g->c->code.data[g->c->code.size - 1].argkind = BUZZC_ARG_FLOAT;
   g->c->code.data[g->c->code.size - 1].arg.f = arg;
}

static void buzzc_emit_l(buzzc_gen_t g, uint8_t op, uint32_t label, buzzc_pos_t pos) {
   buzzc_emit(g, op, pos);
   g->c->code.data[g->c->code.size - 1].argkind = BUZZC_ARG_LABEL;
   g->c->code.data[g->c->code.size - 1].arg.label = label;
}

static uint32_t buzzc_label(buzzc_gen_t g) {
   return g->c->nlabels++;
}

static void buzzc_place(buzzc_gen_t g, uint32_t label) {
   buzzc_emit(g, BUZZC_OP_LABEL, buzzc_nopos);
   g->c->code.data[g->c->code.size - 1].argkind = BUZZC_ARG_LABEL;
   g->c->code.data[g->c->code.size - 1].arg.label = label;
}

static void buzzc_emit_string(buzzc_gen_t g, const char* s, uint32_t len, buzzc_pos_t pos) {
   buzzc_emit_i(g, BUZZVM_INSTR_PUSHS, (int32_t)buzzc_string_id(g->c, s, len), pos);
}

/*
 * Integers and numbers. The resolver checked that integers fit in 32 bits; 0x80000000 and
 * above are negative, as in C.
 */
static int32_t buzzc_int_value(buzzc_node_t n) {
   return (int32_t)(uint32_t)buzzc_int_literal(n->str, n->len);
}

static float buzzc_float_value(buzzc_node_t n) {
   return buzzc_float_literal(n->str, n->len);
}

/*
 * A function is generated after the code that creates it.
 */
static uint32_t buzzc_function_label(buzzc_gen_t g, buzzc_fun_t f) {
   if(!f->lab_entry) {
      f->lab_entry = buzzc_label(g);
      f->lab_end = buzzc_label(g);
      f->index = g->pending.size;
      buzzc_vec_push(g->c, g->pending, f);
   }
   return f->lab_entry;
}

/*
 * Pushes a closure of a function: pushl or pushcn with --target=classic, closure otherwise.
 * 'global' is 1 for the registration of a function of the global scope.
 */
static void buzzc_emit_closure(buzzc_gen_t g, buzzc_fun_t f, int global, buzzc_pos_t pos) {
   uint32_t entry = buzzc_function_label(g, f);
   if(g->c->classic) buzzc_emit_l(g, global ? BUZZVM_INSTR_PUSHCN : BUZZVM_INSTR_PUSHL, entry, pos);
   else buzzc_emit_i(g, BUZZVM_INSTR_CLOSURE, (int32_t)f->index, pos);
}

/*
 * The slot of a variable in function f: its own, or the one of its capture.
 */
static uint32_t buzzc_slot_in(buzzc_t c, buzzc_fun_t f, buzzc_sym_t s) {
   if(c->classic || s->fun == f) return s->slot;
   for(uint32_t i = 0; i < f->captures.size; ++i)
      if(f->captures.data[i] == s) return i + 1;
   buzzc_error(c, s->pos, "internal error: '%.*s' is not captured", (int)s->len, s->name);
   return 0;
}

static uint32_t buzzc_slot(buzzc_gen_t g, buzzc_sym_t s) {
   return buzzc_slot_in(g->c, g->fun, s);
}

static void buzzc_emit_load(buzzc_gen_t g, buzzc_sym_t s, buzzc_pos_t pos) {
   buzzc_emit_i(g, BUZZVM_INSTR_LLOAD, (int32_t)buzzc_slot(g, s), pos);
}

/* Stores the value on the stack into a variable; a cell keeps it */
static void buzzc_emit_store(buzzc_gen_t g, buzzc_sym_t s, buzzc_pos_t pos) {
   buzzc_emit_i(g, BUZZVM_INSTR_LSTORE, (int32_t)buzzc_slot(g, s), pos);
}

/* The first store into a variable of the current function: a shared one gets a new cell */
static void buzzc_emit_declare(buzzc_gen_t g, buzzc_sym_t s, buzzc_pos_t pos) {
   buzzc_emit_i(g, s->cell ? BUZZVM_INSTR_LCELL : BUZZVM_INSTR_LSTORE, (int32_t)s->slot, pos);
}

/****************************************/
/****************************************/

/*
 * Conditions: jump to a label when the condition is false (or true), without computing its
 * value. 'and' and 'or' stop as soon as the result is known.
 */
static void buzzc_jump_true(buzzc_gen_t g, buzzc_node_t n, uint32_t label);

static void buzzc_jump_false(buzzc_gen_t g, buzzc_node_t n, uint32_t label) {
   if(n->kind == BUZZC_N_AND) {
      buzzc_jump_false(g, n->a, label);
      buzzc_jump_false(g, n->b, label);
   }
   else if(n->kind == BUZZC_N_OR) {
      uint32_t ltrue = buzzc_label(g);
      buzzc_jump_true(g, n->a, ltrue);
      buzzc_jump_false(g, n->b, label);
      buzzc_place(g, ltrue);
   }
   else if(n->kind == BUZZC_N_UNARY && n->op == BUZZC_TOK_NOT) {
      buzzc_jump_true(g, n->a, label);
   }
   else {
      buzzc_gen_expr(g, n);
      buzzc_emit_l(g, BUZZVM_INSTR_JUMPZ, label, n->pos);
   }
}

static void buzzc_jump_true(buzzc_gen_t g, buzzc_node_t n, uint32_t label) {
   if(n->kind == BUZZC_N_OR) {
      buzzc_jump_true(g, n->a, label);
      buzzc_jump_true(g, n->b, label);
   }
   else if(n->kind == BUZZC_N_AND) {
      uint32_t lfalse = buzzc_label(g);
      buzzc_jump_false(g, n->a, lfalse);
      buzzc_jump_true(g, n->b, label);
      buzzc_place(g, lfalse);
   }
   else if(n->kind == BUZZC_N_UNARY && n->op == BUZZC_TOK_NOT) {
      buzzc_jump_false(g, n->a, label);
   }
   else {
      buzzc_gen_expr(g, n);
      buzzc_emit_l(g, BUZZVM_INSTR_JUMPNZ, label, n->pos);
   }
}

/****************************************/
/****************************************/

static uint8_t buzzc_binop(buzzc_tok_e op) {
   switch(op) {
      case BUZZC_TOK_PLUS:    return BUZZVM_INSTR_ADD;
      case BUZZC_TOK_MINUS:   return BUZZVM_INSTR_SUB;
      case BUZZC_TOK_STAR:    return BUZZVM_INSTR_MUL;
      case BUZZC_TOK_SLASH:   return BUZZVM_INSTR_DIV;
      case BUZZC_TOK_PERCENT: return BUZZVM_INSTR_MOD;
      case BUZZC_TOK_CARET:   return BUZZVM_INSTR_POW;
      case BUZZC_TOK_AMP:     return BUZZVM_INSTR_BAND;
      case BUZZC_TOK_PIPE:    return BUZZVM_INSTR_BOR;
      case BUZZC_TOK_SHL:     return BUZZVM_INSTR_LSHIFT;
      case BUZZC_TOK_SHR:     return BUZZVM_INSTR_RSHIFT;
      case BUZZC_TOK_EQ:      return BUZZVM_INSTR_EQ;
      case BUZZC_TOK_NEQ:     return BUZZVM_INSTR_NEQ;
      case BUZZC_TOK_LT:      return BUZZVM_INSTR_LT;
      case BUZZC_TOK_LTE:     return BUZZVM_INSTR_LTE;
      case BUZZC_TOK_GT:      return BUZZVM_INSTR_GT;
      case BUZZC_TOK_GTE:     return BUZZVM_INSTR_GTE;
      default:                return BUZZVM_INSTR_NOP;
   }
}

/*
 * A call. The VM expects, from the bottom: a value it drops (the table of a method, or nil),
 * the function, the arguments, their count.
 */
static void buzzc_gen_call(buzzc_gen_t g, buzzc_node_t n) {
   buzzc_node_t f = n->a;
   if(f->kind == BUZZC_N_MEMBER) {
      buzzc_gen_expr(g, f->a);
      buzzc_emit(g, BUZZVM_INSTR_DUP, n->pos);
      buzzc_emit_string(g, f->str, f->len, f->pos);
      buzzc_emit(g, BUZZVM_INSTR_TGET, f->pos);
   }
   else if(f->kind == BUZZC_N_INDEX) {
      buzzc_gen_expr(g, f->a);
      buzzc_emit(g, BUZZVM_INSTR_DUP, n->pos);
      buzzc_gen_expr(g, f->b);
      buzzc_emit(g, BUZZVM_INSTR_TGET, f->pos);
   }
   else {
      buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
      buzzc_gen_expr(g, f);
   }
   for(uint32_t i = 0; i < n->nlist; ++i)
      buzzc_gen_expr(g, n->list[i]);
   buzzc_emit_i(g, BUZZVM_INSTR_PUSHI, (int32_t)n->nlist, n->pos);
   buzzc_emit(g, BUZZVM_INSTR_CALLC, n->pos);
}

static void buzzc_gen_expr(buzzc_gen_t g, buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_NIL:
         buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
         break;
      case BUZZC_N_INT:
         buzzc_emit_i(g, BUZZVM_INSTR_PUSHI, buzzc_int_value(n), n->pos);
         break;
      case BUZZC_N_FLOAT:
         buzzc_emit_f(g, buzzc_float_value(n), n->pos);
         break;
      case BUZZC_N_STRING:
         buzzc_emit_string(g, n->str, n->len, n->pos);
         break;
      case BUZZC_N_NAME:
         if(n->sym) {
            buzzc_emit_load(g, n->sym, n->pos);
         }
         else {
            buzzc_emit_string(g, n->str, n->len, n->pos);
            buzzc_emit(g, BUZZVM_INSTR_GLOAD, n->pos);
         }
         break;
      case BUZZC_N_UNARY:
         if(n->op == BUZZC_TOK_MINUS && n->a->kind == BUZZC_N_INT) {
            /* -5 is a constant */
            buzzc_emit_i(g, BUZZVM_INSTR_PUSHI,
                         (int32_t)(0u - (uint32_t)buzzc_int_value(n->a)), n->pos);
         }
         else if(n->op == BUZZC_TOK_MINUS && n->a->kind == BUZZC_N_FLOAT) {
            buzzc_emit_f(g, -buzzc_float_value(n->a), n->pos);
         }
         else {
            buzzc_gen_expr(g, n->a);
            if(n->op == BUZZC_TOK_MINUS) buzzc_emit(g, BUZZVM_INSTR_UNM, n->pos);
            else if(n->op == BUZZC_TOK_BANG) buzzc_emit(g, BUZZVM_INSTR_BNOT, n->pos);
            else if(n->op == BUZZC_TOK_NOT) buzzc_emit(g, BUZZVM_INSTR_LNOT, n->pos);
            /* Unary + does nothing */
         }
         break;
      case BUZZC_N_BINARY:
         buzzc_gen_expr(g, n->a);
         buzzc_gen_expr(g, n->b);
         buzzc_emit(g, buzzc_binop(n->op), n->pos);
         break;
      case BUZZC_N_AND:
      case BUZZC_N_OR: {
         /* The value is 1 or 0 */
         uint32_t lshort = buzzc_label(g);
         uint32_t lend = buzzc_label(g);
         if(n->kind == BUZZC_N_AND) buzzc_jump_false(g, n, lshort);
         else                       buzzc_jump_true(g, n, lshort);
         buzzc_emit_i(g, BUZZVM_INSTR_PUSHI, n->kind == BUZZC_N_AND ? 1 : 0, n->pos);
         buzzc_emit_l(g, BUZZVM_INSTR_JUMP, lend, n->pos);
         buzzc_place(g, lshort);
         buzzc_emit_i(g, BUZZVM_INSTR_PUSHI, n->kind == BUZZC_N_AND ? 0 : 1, n->pos);
         buzzc_place(g, lend);
         break;
      }
      case BUZZC_N_MEMBER:
         buzzc_gen_expr(g, n->a);
         buzzc_emit_string(g, n->str, n->len, n->pos);
         buzzc_emit(g, BUZZVM_INSTR_TGET, n->pos);
         break;
      case BUZZC_N_INDEX:
         buzzc_gen_expr(g, n->a);
         buzzc_gen_expr(g, n->b);
         buzzc_emit(g, BUZZVM_INSTR_TGET, n->pos);
         break;
      case BUZZC_N_CALL:
         buzzc_gen_call(g, n);
         break;
      case BUZZC_N_TABLE:
         buzzc_emit(g, BUZZVM_INSTR_PUSHT, n->pos);
         for(uint32_t i = 0; i + 1 < n->nlist; i += 2) {
            buzzc_node_t k = n->list[i];
            buzzc_emit(g, BUZZVM_INSTR_DUP, k->pos);
            buzzc_gen_expr(g, k);
            buzzc_gen_expr(g, n->list[i+1]);
            buzzc_emit(g, BUZZVM_INSTR_TPUT, k->pos);
         }
         break;
      case BUZZC_N_ARRAY:
         buzzc_emit(g, BUZZVM_INSTR_PUSHT, n->pos);
         for(uint32_t i = 0; i < n->nlist; ++i) {
            buzzc_node_t v = n->list[i];
            buzzc_emit(g, BUZZVM_INSTR_DUP, v->pos);
            buzzc_emit_i(g, BUZZVM_INSTR_PUSHI, (int32_t)i, v->pos);
            buzzc_gen_expr(g, v);
            buzzc_emit(g, BUZZVM_INSTR_TPUT, v->pos);
         }
         break;
      case BUZZC_N_COND: {
         uint32_t lelse = buzzc_label(g);
         uint32_t lend = buzzc_label(g);
         buzzc_jump_false(g, n->a, lelse);
         buzzc_gen_expr(g, n->b);
         buzzc_emit_l(g, BUZZVM_INSTR_JUMP, lend, n->pos);
         buzzc_place(g, lelse);
         buzzc_gen_expr(g, n->c);
         buzzc_place(g, lend);
         break;
      }
      case BUZZC_N_COALESCE: {
         /* Keep the value if it is not nil, otherwise compute the other one */
         uint32_t lend = buzzc_label(g);
         buzzc_gen_expr(g, n->a);
         buzzc_emit(g, BUZZVM_INSTR_DUP, n->pos);
         buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
         buzzc_emit(g, BUZZVM_INSTR_NEQ, n->pos);
         buzzc_emit_l(g, BUZZVM_INSTR_JUMPNZ, lend, n->pos);
         buzzc_emit(g, BUZZVM_INSTR_POP, n->pos);
         buzzc_gen_expr(g, n->b);
         buzzc_place(g, lend);
         break;
      }
      case BUZZC_N_FUNCTION:
         buzzc_emit_closure(g, n->fun, 0, n->pos);
         break;
      default:
         buzzc_error(g->c, n->pos, "internal error: can't generate expression %d", n->kind);
         break;
   }
}

/****************************************/
/****************************************/

/*
 * A block: its statements, then the removal of its variables. The variables exist up to the
 * label placed before the removal.
 */
static void buzzc_gen_block(buzzc_gen_t g, buzzc_node_t b) {
   for(uint32_t i = 0; i < b->nlist; ++i)
      buzzc_gen_stat(g, b->list[i]);
   if(b->scope && b->scope->syms.size > 0) {
      uint32_t lend = buzzc_label(g);
      buzzc_place(g, lend);
      for(uint32_t i = 0; i < b->scope->syms.size; ++i)
         b->scope->syms.data[i]->lab_to = lend;
      buzzc_emit_i(g, BUZZVM_INSTR_LREMOVE, (int32_t)b->scope->syms.size, b->endpos);
   }
}

/*
 * Temporaries of an assignment (see buzzc_declare_temps() in the resolver): local slots in a
 * function, hidden global variables "$1" and "$2" outside functions.
 */
static void buzzc_tmp_name(char* buf, uint32_t i) {
   buf[0] = '$';
   buf[1] = (char)('1' + i);
   buf[2] = 0;
}

static void buzzc_tmp_store_begin(buzzc_gen_t g, buzzc_node_t n, uint32_t i) {
   if(n->tmp[i]) return;
   char name[3];
   buzzc_tmp_name(name, i);
   buzzc_emit_string(g, name, 2, n->pos);
}

static void buzzc_tmp_store_end(buzzc_gen_t g, buzzc_node_t n, uint32_t i) {
   if(n->tmp[i]) buzzc_emit_store(g, n->tmp[i], n->pos);
   else buzzc_emit(g, BUZZVM_INSTR_GSTORE, n->pos);
}

static void buzzc_tmp_load(buzzc_gen_t g, buzzc_node_t n, uint32_t i) {
   if(n->tmp[i]) {
      buzzc_emit_load(g, n->tmp[i], n->pos);
      return;
   }
   char name[3];
   buzzc_tmp_name(name, i);
   buzzc_emit_string(g, name, 2, n->pos);
   buzzc_emit(g, BUZZVM_INSTR_GLOAD, n->pos);
}

/* Creates the local temporaries, before anything is computed */
static void buzzc_tmp_create(buzzc_gen_t g, buzzc_node_t n) {
   for(uint32_t i = 0; i < n->ntmp; ++i) {
      if(!n->tmp[i]) continue;
      buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
      buzzc_emit_declare(g, n->tmp[i], n->pos);
   }
}

/* Removes the local temporaries, and forgets the values of the global ones */
static void buzzc_tmp_release(buzzc_gen_t g, buzzc_node_t n) {
   if(n->ntmp == 0) return;
   if(n->tmp[0]) {
      buzzc_emit_i(g, BUZZVM_INSTR_LREMOVE, (int32_t)n->ntmp, n->pos);
      return;
   }
   for(uint32_t i = 0; i < n->ntmp; ++i) {
      char name[3];
      buzzc_tmp_name(name, i);
      buzzc_emit_string(g, name, 2, n->pos);
      buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
      buzzc_emit(g, BUZZVM_INSTR_GSTORE, n->pos);
   }
}

/*
 * t.k op= v and t[k] op= v. The table and the key are needed twice, by tget and by tput; those
 * that can't be computed twice are kept in temporaries.
 */
static void buzzc_gen_compound(buzzc_gen_t g, buzzc_node_t n) {
   buzzc_node_t t = n->a;
   buzzc_tmp_create(g, n);
   int tt = -1, kt = -1;
   uint32_t ntmp = 0;
   if(!buzzc_is_pure(t->a)) {
      tt = (int)ntmp++;
      buzzc_tmp_store_begin(g, n, (uint32_t)tt);
      buzzc_gen_expr(g, t->a);
      buzzc_tmp_store_end(g, n, (uint32_t)tt);
   }
   if(t->kind == BUZZC_N_INDEX && !buzzc_is_pure(t->b)) {
      kt = (int)ntmp++;
      buzzc_tmp_store_begin(g, n, (uint32_t)kt);
      buzzc_gen_expr(g, t->b);
      buzzc_tmp_store_end(g, n, (uint32_t)kt);
   }
   for(int copy = 0; copy < 2; ++copy) {
      if(tt >= 0) buzzc_tmp_load(g, n, (uint32_t)tt);
      else buzzc_gen_expr(g, t->a);
      if(t->kind == BUZZC_N_MEMBER) buzzc_emit_string(g, t->str, t->len, t->pos);
      else if(kt >= 0) buzzc_tmp_load(g, n, (uint32_t)kt);
      else buzzc_gen_expr(g, t->b);
   }
   buzzc_emit(g, BUZZVM_INSTR_TGET, t->pos);
   buzzc_gen_expr(g, n->b);
   buzzc_emit(g, buzzc_binop(n->op), n->pos);
   buzzc_emit(g, BUZZVM_INSTR_TPUT, t->pos);
   buzzc_tmp_release(g, n);
}

/*
 * The key of a variable of var {a, b} = ... (its name) or var [a, b] = ... (its position).
 */
static void buzzc_gen_destruct_key(buzzc_gen_t g, buzzc_node_t n, uint32_t i) {
   buzzc_node_t v = n->list[i];
   if(n->op == BUZZC_TOK_LBRACE) buzzc_emit_string(g, v->str, v->len, v->pos);
   else buzzc_emit_i(g, BUZZVM_INSTR_PUSHI, (int32_t)i, v->pos);
}

static void buzzc_gen_destruct(buzzc_gen_t g, buzzc_node_t n) {
   if(n->list[0]->sym) {
      /* Local variables: each slot is created, in order, by its first store */
      buzzc_gen_expr(g, n->a);
      for(uint32_t i = 0; i < n->nlist; ++i) {
         buzzc_node_t v = n->list[i];
         if(i + 1 < n->nlist) buzzc_emit(g, BUZZVM_INSTR_DUP, v->pos);
         buzzc_gen_destruct_key(g, n, i);
         buzzc_emit(g, BUZZVM_INSTR_TGET, v->pos);
         buzzc_emit_declare(g, v->sym, v->pos);
      }
      uint32_t from = buzzc_label(g);
      buzzc_place(g, from);
      for(uint32_t i = 0; i < n->nlist; ++i) n->list[i]->sym->lab_from = from;
      return;
   }
   /* Global variables: gstore wants the name under the value */
   if(n->ntmp) {
      buzzc_tmp_store_begin(g, n, 0);
      buzzc_gen_expr(g, n->a);
      buzzc_tmp_store_end(g, n, 0);
   }
   for(uint32_t i = 0; i < n->nlist; ++i) {
      buzzc_node_t v = n->list[i];
      buzzc_emit_string(g, v->str, v->len, v->pos);
      if(n->ntmp) buzzc_tmp_load(g, n, 0);
      else buzzc_gen_expr(g, n->a);
      buzzc_gen_destruct_key(g, n, i);
      buzzc_emit(g, BUZZVM_INSTR_TGET, v->pos);
      buzzc_emit(g, BUZZVM_INSTR_GSTORE, v->pos);
   }
   buzzc_tmp_release(g, n);
}

/*
 * The body of a loop: break and continue go to the given labels.
 */
static void buzzc_gen_loop_body(buzzc_gen_t g, buzzc_node_t body, uint32_t lbreak, uint32_t lcontinue) {
   uint32_t ob = g->lbreak, oc = g->lcontinue;
   g->lbreak = lbreak;
   g->lcontinue = lcontinue;
   buzzc_gen_block(g, body);
   g->lbreak = ob;
   g->lcontinue = oc;
}

static void buzzc_gen_stat(buzzc_gen_t g, buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_VAR:
         if(n->sym) {
            /* The slot exists before the value is computed, as the value may refer to it */
            buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
            buzzc_emit_declare(g, n->sym, n->pos);
            n->sym->lab_from = buzzc_label(g);
            buzzc_place(g, n->sym->lab_from);
            if(n->a) {
               buzzc_gen_expr(g, n->a);
               buzzc_emit_store(g, n->sym, n->pos);
            }
         }
         else {
            buzzc_emit_string(g, n->str, n->len, n->pos);
            if(n->a) buzzc_gen_expr(g, n->a);
            else buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
            buzzc_emit(g, BUZZVM_INSTR_GSTORE, n->pos);
         }
         break;
      case BUZZC_N_DESTRUCT:
         buzzc_gen_destruct(g, n);
         break;
      case BUZZC_N_FUNDEF:
         if(n->sym) {
            /* A local function: like 'var name = function...' */
            buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, n->pos);
            buzzc_emit_declare(g, n->sym, n->pos);
            n->sym->lab_from = buzzc_label(g);
            buzzc_place(g, n->sym->lab_from);
            buzzc_emit_closure(g, n->a->fun, 0, n->pos);
            buzzc_emit_store(g, n->sym, n->pos);
         }
         /* Functions of the global scope are registered before the global code runs */
         break;
      case BUZZC_N_IF: {
         uint32_t lelse = buzzc_label(g);
         buzzc_jump_false(g, n->a, lelse);
         buzzc_gen_block(g, n->b);
         if(n->c) {
            uint32_t lend = buzzc_label(g);
            buzzc_emit_l(g, BUZZVM_INSTR_JUMP, lend, n->pos);
            buzzc_place(g, lelse);
            buzzc_gen_block(g, n->c);
            buzzc_place(g, lend);
         }
         else buzzc_place(g, lelse);
         break;
      }
      case BUZZC_N_WHILE: {
         uint32_t lstart = buzzc_label(g);
         uint32_t lend = buzzc_label(g);
         buzzc_place(g, lstart);
         buzzc_jump_false(g, n->a, lend);
         buzzc_gen_loop_body(g, n->b, lend, lstart);
         buzzc_emit_l(g, BUZZVM_INSTR_JUMP, lstart, n->pos);
         buzzc_place(g, lend);
         break;
      }
      case BUZZC_N_FOR: {
         buzzc_gen_stat(g, n->a);
         uint32_t lcond = buzzc_label(g);
         uint32_t lnext = buzzc_label(g);
         uint32_t lend = buzzc_label(g);
         buzzc_place(g, lcond);
         buzzc_jump_false(g, n->b, lend);
         buzzc_gen_loop_body(g, n->d, lend, lnext);
         buzzc_place(g, lnext);
         /* A shared variable of for(var ...) is a new one at each iteration */
         if(n->scope) {
            for(uint32_t i = 0; i < n->scope->syms.size; ++i) {
               buzzc_sym_t s = n->scope->syms.data[i];
               if(!s->cell) continue;
               buzzc_emit_load(g, s, n->pos);
               buzzc_emit_declare(g, s, n->pos);
            }
         }
         buzzc_gen_stat(g, n->c);
         buzzc_emit_l(g, BUZZVM_INSTR_JUMP, lcond, n->pos);
         buzzc_place(g, lend);
         /* The variable of for(var ...) */
         if(n->scope && n->scope->syms.size > 0) {
            uint32_t lgone = buzzc_label(g);
            buzzc_place(g, lgone);
            for(uint32_t i = 0; i < n->scope->syms.size; ++i)
               n->scope->syms.data[i]->lab_to = lgone;
            buzzc_emit_i(g, BUZZVM_INSTR_LREMOVE, (int32_t)n->scope->syms.size, n->endpos);
         }
         break;
      }
      case BUZZC_N_BREAK:
      case BUZZC_N_CONTINUE:
         if(n->count > 0) buzzc_emit_i(g, BUZZVM_INSTR_LREMOVE, (int32_t)n->count, n->pos);
         buzzc_emit_l(g, BUZZVM_INSTR_JUMP,
                      n->kind == BUZZC_N_BREAK ? g->lbreak : g->lcontinue, n->pos);
         break;
      case BUZZC_N_RETURN:
         if(n->a) {
            buzzc_gen_expr(g, n->a);
            buzzc_emit(g, BUZZVM_INSTR_RET1, n->pos);
         }
         else buzzc_emit(g, BUZZVM_INSTR_RET0, n->pos);
         break;
      case BUZZC_N_ASSIGN: {
         buzzc_node_t t = n->a;
         if(n->op && t->kind != BUZZC_N_NAME) {
            buzzc_gen_compound(g, n);
         }
         else if(t->kind == BUZZC_N_NAME && t->sym) {
            if(n->op) buzzc_emit_load(g, t->sym, t->pos);
            buzzc_gen_expr(g, n->b);
            if(n->op) buzzc_emit(g, buzzc_binop(n->op), n->pos);
            buzzc_emit_store(g, t->sym, t->pos);
         }
         else if(t->kind == BUZZC_N_NAME) {
            buzzc_emit_string(g, t->str, t->len, t->pos);
            if(n->op) {
               buzzc_emit_string(g, t->str, t->len, t->pos);
               buzzc_emit(g, BUZZVM_INSTR_GLOAD, t->pos);
            }
            buzzc_gen_expr(g, n->b);
            if(n->op) buzzc_emit(g, buzzc_binop(n->op), n->pos);
            buzzc_emit(g, BUZZVM_INSTR_GSTORE, t->pos);
         }
         else {
            buzzc_gen_expr(g, t->a);
            if(t->kind == BUZZC_N_MEMBER) buzzc_emit_string(g, t->str, t->len, t->pos);
            else buzzc_gen_expr(g, t->b);
            buzzc_gen_expr(g, n->b);
            buzzc_emit(g, BUZZVM_INSTR_TPUT, t->pos);
         }
         break;
      }
      case BUZZC_N_CALLSTAT:
         buzzc_gen_call(g, n->a);
         buzzc_emit(g, BUZZVM_INSTR_POP, n->pos);
         break;
      case BUZZC_N_BLOCK:
         buzzc_gen_block(g, n);
         break;
      case BUZZC_N_INCLUDE:
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_gen_stat(g, n->list[i]);
         break;
      default:
         buzzc_error(g->c, n->pos, "internal error: can't generate statement %d", n->kind);
         break;
   }
}

/****************************************/
/****************************************/

/*
 * Default values of parameters: a parameter that is nil, because the argument is missing or is
 * nil, gets its default value. First, all the parameters get a slot, in case the closures that the
 * default values create copy the activation record. Today's VM gives nil for a missing argument
 * and creates the slots up to the one it stores; before Buzz 2 it stopped with "not enough local
 * symbols" instead.
 */
static void buzzc_gen_defaults(buzzc_gen_t g, buzzc_node_t fn) {
   uint32_t first = fn->nlist;
   while(first > 0 && fn->list[first-1]->a) --first;
   if(first == fn->nlist) return;
   buzzc_node_t last = fn->list[fn->nlist - 1];
   buzzc_emit_load(g, last->sym, last->pos);
   buzzc_emit_store(g, last->sym, last->pos);
   for(uint32_t i = first; i < fn->nlist; ++i) {
      buzzc_node_t p = fn->list[i];
      uint32_t lskip = buzzc_label(g);
      buzzc_emit_load(g, p->sym, p->pos);
      buzzc_emit(g, BUZZVM_INSTR_PUSHNIL, p->pos);
      buzzc_emit(g, BUZZVM_INSTR_NEQ, p->pos);
      buzzc_emit_l(g, BUZZVM_INSTR_JUMPNZ, lskip, p->pos);
      buzzc_gen_expr(g, p->a);
      buzzc_emit_store(g, p->sym, p->pos);
      buzzc_place(g, lskip);
   }
}

static void buzzc_gen_function(buzzc_gen_t g, buzzc_fun_t f) {
   buzzc_node_t fn = f->node;
   g->fun = f;
   buzzc_place(g, f->lab_entry);
   /* Parameters that closures share get a cell holding the argument */
   for(uint32_t i = 0; i < fn->nlist; ++i) {
      buzzc_sym_t p = fn->list[i]->sym;
      if(!p->cell) continue;
      buzzc_emit_load(g, p, fn->list[i]->pos);
      buzzc_emit_declare(g, p, fn->list[i]->pos);
   }
   buzzc_gen_defaults(g, fn);
   buzzc_node_t body = fn->a;
   for(uint32_t i = 0; i < body->nlist; ++i)
      buzzc_gen_stat(g, body->list[i]);
   buzzc_emit(g, BUZZVM_INSTR_RET0, fn->endpos);
   buzzc_place(g, f->lab_end);
   /* Debug information: the function, its own variables, and those it inherits */
   struct buzzc_dbgfun_s df = {
      .name = fn->str ? buzzc_strndup(g->c, fn->str, fn->len) : "<lambda>",
      .lab_entry = f->lab_entry,
      .lab_end = f->lab_end
   };
   buzzc_vec_push(g->c, g->c->dbgfuns, df);
   /* With --target=classic, all the variables of the enclosing functions are copied */
   if(g->c->classic) {
      for(uint32_t i = 0; i < f->inherited.size; ++i) {
         buzzc_sym_t s = f->inherited.data[i];
         struct buzzc_dbglocal_s dl = {
            .name = buzzc_strndup(g->c, s->name, s->len), .slot = s->slot,
            .lab_from = f->lab_entry, .lab_to = f->lab_end
         };
         buzzc_vec_push(g->c, g->c->dbglocals, dl);
      }
   }
   else {
      for(uint32_t i = 0; i < f->captures.size; ++i) {
         buzzc_sym_t s = f->captures.data[i];
         struct buzzc_dbglocal_s dl = {
            .name = buzzc_strndup(g->c, s->name, s->len), .slot = i + 1,
            .lab_from = f->lab_entry, .lab_to = f->lab_end
         };
         buzzc_vec_push(g->c, g->c->dbglocals, dl);
      }
   }
   for(uint32_t i = 0; i < f->locals.size; ++i) {
      buzzc_sym_t s = f->locals.data[i];
      if(s->kind == 2) continue;
      struct buzzc_dbglocal_s dl = {
         .name = buzzc_strndup(g->c, s->name, s->len), .slot = s->slot,
         /* Parameters exist from the start; variables of the body until the end */
         .lab_from = s->lab_from ? s->lab_from : f->lab_entry,
         .lab_to = s->lab_to ? s->lab_to : f->lab_end
      };
      buzzc_vec_push(g->c, g->c->dbglocals, dl);
   }
}

/*
 * The functions of the global scope, in the order of the script, included files too.
 */
static void buzzc_register_functions(buzzc_gen_t g, buzzc_node_t* stats, uint32_t n) {
   for(uint32_t i = 0; i < n; ++i) {
      buzzc_node_t s = stats[i];
      if(s->kind == BUZZC_N_FUNDEF) {
         buzzc_emit_string(g, s->str, s->len, s->pos);
         buzzc_emit_closure(g, s->a->fun, 1, s->pos);
         buzzc_emit(g, BUZZVM_INSTR_GSTORE, s->pos);
      }
      else if(s->kind == BUZZC_N_INCLUDE) {
         buzzc_register_functions(g, s->list, s->nlist);
      }
   }
}

/*
 * Numbers the strings in the order they appear in the script, as the compiler before Buzz 2
 * did. The VM orders table keys by string id, so this keeps foreach visiting tables in the
 * same order as before.
 */
static void buzzc_number_strings(buzzc_t c, buzzc_node_t n) {
   if(!n) return;
   switch(n->kind) {
      case BUZZC_N_STRING:
         buzzc_string_id(c, n->str, n->len);
         break;
      case BUZZC_N_NAME:
         if(!n->sym) buzzc_string_id(c, n->str, n->len);
         break;
      case BUZZC_N_MEMBER:
         buzzc_number_strings(c, n->a);
         buzzc_string_id(c, n->str, n->len);
         break;
      case BUZZC_N_VAR:
         if(!n->sym) buzzc_string_id(c, n->str, n->len);
         buzzc_number_strings(c, n->a);
         break;
      case BUZZC_N_DESTRUCT:
         buzzc_number_strings(c, n->a);
         for(uint32_t i = 0; i < n->nlist; ++i)
            if(!n->list[i]->sym || n->op == BUZZC_TOK_LBRACE)
               buzzc_string_id(c, n->list[i]->str, n->list[i]->len);
         break;
      case BUZZC_N_FUNDEF:
         if(!n->sym) buzzc_string_id(c, n->str, n->len);
         buzzc_number_strings(c, n->a);
         break;
      case BUZZC_N_CALL:
      case BUZZC_N_TABLE:
      case BUZZC_N_ARRAY:
      case BUZZC_N_BLOCK:
      case BUZZC_N_INCLUDE:
         buzzc_number_strings(c, n->a);
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_number_strings(c, n->list[i]);
         break;
      case BUZZC_N_FUNCTION:
         /* The parameters are names of local variables: only their default values have strings */
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_number_strings(c, n->list[i]->a);
         buzzc_number_strings(c, n->a);
         break;
      default:
         buzzc_number_strings(c, n->a);
         buzzc_number_strings(c, n->b);
         buzzc_number_strings(c, n->c);
         buzzc_number_strings(c, n->d);
         break;
   }
}

int buzzc_generate(buzzc_t c, buzzc_node_t script) {
   struct buzzc_gen_s g;
   memset(&g, 0, sizeof(g));
   g.c = c;
   uint32_t errors = c->nerrors;
   buzzc_number_strings(c, script);
   /* Label 0 means 'no label' */
   c->nlabels = 1;
   /* Function registration */
   buzzc_register_functions(&g, script->list, script->nlist);
   buzzc_emit(&g, BUZZVM_INSTR_NOP, buzzc_nopos);
   /* Global code */
   uint32_t lstart = buzzc_label(&g);
   uint32_t lend = buzzc_label(&g);
   buzzc_place(&g, lstart);
   for(uint32_t i = 0; i < script->nlist; ++i)
      buzzc_gen_stat(&g, script->list[i]);
   buzzc_emit(&g, BUZZVM_INSTR_DONE, script->endpos);
   buzzc_place(&g, lend);
   struct buzzc_dbgfun_s df = { .name = "<script>", .lab_entry = lstart, .lab_end = lend };
   buzzc_vec_push(c, c->dbgfuns, df);
   /* Functions, including those created while generating others */
   for(uint32_t i = 0; i < g.pending.size; ++i)
      buzzc_gen_function(&g, g.pending.data[i]);
   buzzc_vec_free(c->funs);
   c->funs.data = g.pending.data;
   c->funs.size = g.pending.size;
   c->funs.cap = g.pending.cap;
   return c->nerrors == errors;
}

/****************************************/
/****************************************/

/*
 * Bytecode: the string table, then the code with labels replaced by offsets.
 */
int buzzc_assemble(buzzc_t c) {
   if(c->strings.size > UINT16_MAX) {
      buzzc_error(c, buzzc_nopos, "the script uses %u strings and names, more than the %u "
                  "the bytecode can hold", c->strings.size, UINT16_MAX);
      return 0;
   }
   /* Offsets of the labels */
   uint64_t size = sizeof(uint16_t);
   for(uint32_t i = 0; i < c->strings.size; ++i) size += c->strings.data[i].len + 1;
   uint32_t* labels = (uint32_t*)buzzc_alloc(c, c->nlabels * sizeof(uint32_t));
   for(uint32_t i = 0; i < c->code.size; ++i) {
      struct buzzc_instr_s* in = &c->code.data[i];
      if(in->op == BUZZC_OP_LABEL) labels[in->arg.label] = (uint32_t)size;
      else size += in->argkind == BUZZC_ARG_NONE ? 1 : 5;
   }
   if(size > INT32_MAX) {
      buzzc_error(c, buzzc_nopos, "the bytecode is too large");
      return 0;
   }
   /* Write the bytecode */
   c->bcode = (uint8_t*)buzzc_xrealloc(c, NULL, size);
   c->bcode_size = (uint32_t)size;
   uint8_t* p = c->bcode;
   uint16_t nstr = (uint16_t)c->strings.size;
   memcpy(p, &nstr, sizeof(nstr));
   p += sizeof(nstr);
   for(uint32_t i = 0; i < c->strings.size; ++i) {
      memcpy(p, c->strings.data[i].str, c->strings.data[i].len + 1);
      p += c->strings.data[i].len + 1;
   }
   c->dbg = buzzdebug_new();
   for(uint32_t i = 0; i < c->code.size; ++i) {
      struct buzzc_instr_s* in = &c->code.data[i];
      if(in->op == BUZZC_OP_LABEL) continue;
      int32_t off = (int32_t)(p - c->bcode);
      if(in->pos.file != BUZZC_NOFILE)
         buzzdebug_info_set(c->dbg, off, in->pos.line, in->pos.col,
                            c->files.data[in->pos.file].path);
      *p++ = in->op;
      if(in->argkind == BUZZC_ARG_INT) {
         memcpy(p, &in->arg.i, 4);
         p += 4;
      }
      else if(in->argkind == BUZZC_ARG_FLOAT) {
         memcpy(p, &in->arg.f, 4);
         p += 4;
      }
      else if(in->argkind == BUZZC_ARG_LABEL) {
         int32_t target = (int32_t)labels[in->arg.label];
         memcpy(p, &target, 4);
         p += 4;
      }
   }
   /* Functions and variables */
   for(uint32_t i = 0; i < c->dbgfuns.size; ++i) {
      struct buzzc_dbgfun_s* f = &c->dbgfuns.data[i];
      buzzdebug_function_add(c->dbg, f->name,
                             (int32_t)labels[f->lab_entry], (int32_t)labels[f->lab_end]);
   }
   for(uint32_t i = 0; i < c->dbglocals.size; ++i) {
      struct buzzc_dbglocal_s* l = &c->dbglocals.data[i];
      buzzdebug_local_add(c->dbg, l->name, l->slot,
                          (int32_t)labels[l->lab_from], (int32_t)labels[l->lab_to]);
   }
   /* Header and function table */
   if(!c->classic) {
      buzzbcode_fun_t* funs = (buzzbcode_fun_t*)buzzc_alloc(c, (c->funs.size + 1) * sizeof(buzzbcode_fun_t));
      for(uint32_t i = 0; i < c->funs.size; ++i) {
         buzzc_fun_t f = c->funs.data[i];
         if(f->nlocals > UINT16_MAX || f->node->nlist > UINT16_MAX) {
            buzzc_error(c, f->node->pos, "this function has more than %u local variables", UINT16_MAX);
            return 0;
         }
         funs[i].entry = labels[f->lab_entry];
         funs[i].nparams = (uint16_t)f->node->nlist;
         funs[i].nlocals = (uint16_t)f->nlocals;
         funs[i].ncaps = (uint16_t)f->captures.size;
         funs[i].caps = (uint16_t*)buzzc_alloc(c, (f->captures.size + 1) * sizeof(uint16_t));
         for(uint32_t k = 0; k < f->captures.size; ++k)
            funs[i].caps[k] = (uint16_t)buzzc_slot_in(c, f->parent, f->captures.data[k]);
      }
      uint8_t* out;
      uint32_t outsize;
      char err[256];
      if(!buzzbcode_write(c->bcode, c->bcode_size, funs, c->funs.size, &out, &outsize, err, sizeof(err))) {
         buzzc_error(c, buzzc_nopos, "internal error: the bytecode is not valid: %s", err);
         return 0;
      }
      free(c->bcode);
      c->bcode = out;
      c->bcode_size = outsize;
   }
   c->dbg->fingerprint = buzzdebug_fingerprint_bcode(c->bcode, c->bcode_size);
   return 1;
}

/****************************************/
/****************************************/

int buzzc_asm_write(buzzc_t c, FILE* f) {
   /* Version 2 has a function table: see the end */
   if(!c->classic) fprintf(f, ".version %d\n\n", BUZZBCODE_VERSION);
   /* Strings */
   fprintf(f, "!%u\n", c->strings.size);
   for(uint32_t i = 0; i < c->strings.size; ++i) {
      buzz_asm_quote(f, c->strings.data[i].str, c->strings.data[i].len);
      fputc('\n', f);
   }
   fputc('\n', f);
   /* Code */
   for(uint32_t i = 0; i < c->code.size; ++i) {
      struct buzzc_instr_s* in = &c->code.data[i];
      if(in->op == BUZZC_OP_LABEL) {
         for(uint32_t j = 0; j < c->dbgfuns.size; ++j)
            if(c->dbgfuns.data[j].lab_entry == in->arg.label)
               fprintf(f, "\n# %s\n", c->dbgfuns.data[j].name);
         fprintf(f, "@L%u\n", in->arg.label);
         continue;
      }
      fprintf(f, "\t%s", buzzvm_instr_desc[in->op]);
      if(in->argkind == BUZZC_ARG_INT) fprintf(f, " %d", in->arg.i);
      else if(in->argkind == BUZZC_ARG_FLOAT) fprintf(f, " %.9g", (double)in->arg.f);
      else if(in->argkind == BUZZC_ARG_LABEL) fprintf(f, " @L%u", in->arg.label);
      if(in->pos.file != BUZZC_NOFILE)
         fprintf(f, "\t|%u,%u,%s", in->pos.line, in->pos.col, c->files.data[in->pos.file].path);
      fputc('\n', f);
   }
   /* Debug information */
   fputc('\n', f);
   for(uint32_t i = 0; i < c->dbgfuns.size; ++i)
      fprintf(f, ".function %s @L%u @L%u\n", c->dbgfuns.data[i].name,
              c->dbgfuns.data[i].lab_entry, c->dbgfuns.data[i].lab_end);
   for(uint32_t i = 0; i < c->dbglocals.size; ++i)
      fprintf(f, ".local %s %u @L%u @L%u\n", c->dbglocals.data[i].name, c->dbglocals.data[i].slot,
              c->dbglocals.data[i].lab_from, c->dbglocals.data[i].lab_to);
   /* Function table: entry, parameters, local slots, then the slots of the captures */
   if(!c->classic) {
      fputc('\n', f);
      for(uint32_t i = 0; i < c->funs.size; ++i) {
         buzzc_fun_t fn = c->funs.data[i];
         fprintf(f, ".fun @L%u %u %u", fn->lab_entry, fn->node->nlist, fn->nlocals);
         for(uint32_t k = 0; k < fn->captures.size; ++k)
            fprintf(f, " %u", buzzc_slot_in(c, fn->parent, fn->captures.data[k]));
         fputc('\n', f);
      }
   }
   return !ferror(f);
}
