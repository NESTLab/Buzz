#include "buzzc_int.h"
#include <string.h>

/*
 * The resolver decides what each name refers to.
 *
 * Today's VM keeps the local variables of a call in one array, the activation record:
 *
 *   slot 0       self
 *   slot 1..n    parameters
 *   then         variables declared with 'var', in order; a block removes its own at its end
 *
 * A closure made inside a function copies the whole array of its parent, and its parameters
 * come after the copy. So, inside a nested function, the variables of the enclosing functions
 * keep their slots, and the new ones continue the numbering.
 *
 * Names that are not local are global, also in functions. In the global scope, 'var' declares
 * a global variable, also inside blocks.
 */

/****************************************/
/****************************************/

struct buzzc_resolver_s {
   buzzc_t c;
   /* The function being resolved; NULL in the global scope */
   buzzc_fun_t fun;
   /* The innermost scope; NULL in the global scope */
   buzzc_scope_t scope;
   /* Blocks entered in the global scope */
   uint32_t globalblocks;
};
typedef struct buzzc_resolver_s* buzzc_resolver_t;

static void buzzc_resolve_stat(buzzc_resolver_t r, buzzc_node_t n);
static void buzzc_resolve_expr(buzzc_resolver_t r, buzzc_node_t n);

/****************************************/
/****************************************/

static int buzzc_name_eq(const char* a, uint32_t alen, const char* b, uint32_t blen) {
   return alen == blen && memcmp(a, b, alen) == 0;
}

static buzzc_scope_t buzzc_scope_push(buzzc_resolver_t r) {
   buzzc_scope_t s = (buzzc_scope_t)buzzc_alloc(r->c, sizeof(struct buzzc_scope_s));
   s->parent = r->scope;
   s->fun = r->fun;
   r->scope = s;
   return s;
}

/*
 * Leaves a scope; its slots become free again, as its block removes them at its end.
 */
static void buzzc_scope_pop(buzzc_resolver_t r) {
   buzzc_scope_t s = r->scope;
   r->fun->nslots -= s->syms.size;
   r->scope = s->parent;
}

/*
 * Declares a local variable in the current scope.
 */
static buzzc_sym_t buzzc_declare(buzzc_resolver_t r, const char* name, uint32_t len, buzzc_pos_t pos) {
   buzzc_sym_t sym = (buzzc_sym_t)buzzc_alloc(r->c, sizeof(struct buzzc_sym_s));
   sym->name = name;
   sym->len = len;
   sym->slot = r->fun->nslots++;
   sym->fun = r->fun;
   sym->pos = pos;
   buzzc_avec_push(r->c, r->scope->syms, sym);
   buzzc_avec_push(r->c, r->fun->locals, sym);
   return sym;
}

/*
 * Looks for a local variable, from the innermost scope outwards, through the enclosing
 * functions. Returns NULL for a global name.
 */
static buzzc_sym_t buzzc_lookup(buzzc_resolver_t r, const char* name, uint32_t len) {
   for(buzzc_scope_t s = r->scope; s; s = s->parent) {
      for(uint32_t i = s->syms.size; i > 0; --i) {
         buzzc_sym_t sym = s->syms.data[i-1];
         if(buzzc_name_eq(sym->name, sym->len, name, len)) return sym;
      }
   }
   return NULL;
}

/*
 * Records that the current function uses a variable of an enclosing function.
 */
static void buzzc_capture(buzzc_resolver_t r, buzzc_sym_t sym) {
   sym->captured = 1;
   for(buzzc_fun_t f = r->fun; f && f != sym->fun; f = f->parent) {
      uint32_t i;
      for(i = 0; i < f->captures.size; ++i)
         if(f->captures.data[i] == sym) break;
      if(i == f->captures.size) buzzc_avec_push(r->c, f->captures, sym);
   }
}

/*
 * Resolves a use of a name.
 */
static void buzzc_resolve_name(buzzc_resolver_t r, buzzc_node_t n, int assigned) {
   buzzc_sym_t sym = buzzc_lookup(r, n->str, n->len);
   n->sym = sym;
   if(!sym) return;
   if(assigned) sym->assigned = 1;
   if(sym->fun != r->fun) buzzc_capture(r, sym);
}

/****************************************/
/****************************************/

static void buzzc_resolve_function(buzzc_resolver_t r, buzzc_node_t fn) {
   buzzc_fun_t f = (buzzc_fun_t)buzzc_alloc(r->c, sizeof(struct buzzc_fun_s));
   f->node = fn;
   f->parent = r->fun;
   fn->fun = f;
   /* The variables of the enclosing functions that are visible inside, for the debugger */
   for(buzzc_scope_t s = r->scope; s; s = s->parent) {
      for(uint32_t i = s->syms.size; i > 0; --i) {
         buzzc_sym_t sym = s->syms.data[i-1];
         uint32_t j;
         for(j = 0; j < f->inherited.size; ++j)
            if(buzzc_name_eq(f->inherited.data[j]->name, f->inherited.data[j]->len,
                             sym->name, sym->len)) break;
         if(j == f->inherited.size) buzzc_avec_push(r->c, f->inherited, sym);
      }
   }
   /* Enter the function */
   buzzc_fun_t oldfun = r->fun;
   buzzc_scope_t oldscope = r->scope;
   uint32_t oldblocks = r->globalblocks;
   f->base = oldfun ? oldfun->nslots : 0;
   f->nslots = f->base;
   r->fun = f;
   if(!oldfun) r->scope = NULL;
   buzzc_scope_t s = buzzc_scope_push(r);
   /* A function of the global scope starts with self; nested ones inherit their parent's */
   if(!oldfun) buzzc_declare(r, "self", 4, fn->pos);
   uint32_t first = s->syms.size;
   /* Parameters */
   for(uint32_t i = 0; i < fn->nlist; ++i) {
      buzzc_node_t p = fn->list[i];
      for(uint32_t j = first; j < s->syms.size; ++j) {
         if(buzzc_name_eq(s->syms.data[j]->name, s->syms.data[j]->len, p->str, p->len)) {
            buzzc_error(r->c, p->pos, "the parameter '%.*s' appears twice", (int)p->len, p->str);
            break;
         }
      }
      p->sym = buzzc_declare(r, p->str, p->len, p->pos);
   }
   /* The body shares the scope of the parameters */
   buzzc_node_t body = fn->a;
   body->scope = s;
   for(uint32_t i = 0; i < body->nlist; ++i)
      buzzc_resolve_stat(r, body->list[i]);
   /* Leave the function */
   r->fun = oldfun;
   r->scope = oldscope;
   r->globalblocks = oldblocks;
}

/****************************************/
/****************************************/

static void buzzc_resolve_expr(buzzc_resolver_t r, buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_NIL:
      case BUZZC_N_INT:
      case BUZZC_N_FLOAT:
      case BUZZC_N_STRING:
         break;
      case BUZZC_N_NAME:
         buzzc_resolve_name(r, n, 0);
         break;
      case BUZZC_N_UNARY:
      case BUZZC_N_MEMBER:
         buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_BINARY:
      case BUZZC_N_AND:
      case BUZZC_N_OR:
      case BUZZC_N_INDEX:
         buzzc_resolve_expr(r, n->a);
         buzzc_resolve_expr(r, n->b);
         break;
      case BUZZC_N_CALL:
         buzzc_resolve_expr(r, n->a);
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_resolve_expr(r, n->list[i]);
         break;
      case BUZZC_N_TABLE:
         /* Keys are constants */
         for(uint32_t i = 1; i < n->nlist; i += 2)
            buzzc_resolve_expr(r, n->list[i]);
         break;
      case BUZZC_N_FUNCTION:
         buzzc_resolve_function(r, n);
         break;
      default:
         buzzc_error(r->c, n->pos, "internal error: statement %d in an expression", n->kind);
         break;
   }
}

/*
 * Resolves a block. In a function, the block gets a scope of its own.
 */
static void buzzc_resolve_block(buzzc_resolver_t r, buzzc_node_t b) {
   if(r->fun) {
      b->scope = buzzc_scope_push(r);
      for(uint32_t i = 0; i < b->nlist; ++i)
         buzzc_resolve_stat(r, b->list[i]);
      buzzc_scope_pop(r);
   }
   else {
      ++r->globalblocks;
      for(uint32_t i = 0; i < b->nlist; ++i)
         buzzc_resolve_stat(r, b->list[i]);
      --r->globalblocks;
   }
}

static void buzzc_resolve_stat(buzzc_resolver_t r, buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_VAR: {
         if(r->fun) {
            /* A name can be declared only once in a function, but it can hide a variable of
             * an enclosing function */
            for(buzzc_scope_t s = r->scope; s && s->fun == r->fun; s = s->parent) {
               for(uint32_t i = 0; i < s->syms.size; ++i) {
                  buzzc_sym_t sym = s->syms.data[i];
                  if(buzzc_name_eq(sym->name, sym->len, n->str, n->len) &&
                     !(sym->slot == 0 && !r->fun->parent)) {
                     buzzc_error(r->c, n->pos, "'%.*s' is already declared in this function",
                                 (int)n->len, n->str);
                     s = NULL;
                     break;
                  }
               }
               if(!s) break;
            }
            /* The variable exists while its value is computed, as in 'var f = function() {...}' */
            n->sym = buzzc_declare(r, n->str, n->len, n->pos);
         }
         if(n->a) buzzc_resolve_expr(r, n->a);
         break;
      }
      case BUZZC_N_FUNDEF:
         if(r->fun)
            buzzc_error(r->c, n->pos,
                        "function %.*s() is defined inside another function; "
                        "write 'var %.*s = function(...) { ... }'",
                        (int)n->len, n->str, (int)n->len, n->str);
         else if(r->globalblocks)
            buzzc_error(r->c, n->pos,
                        "function %.*s() is defined inside a block; define it outside",
                        (int)n->len, n->str);
         buzzc_resolve_function(r, n->a);
         break;
      case BUZZC_N_IF:
         buzzc_resolve_expr(r, n->a);
         buzzc_resolve_block(r, n->b);
         if(n->c) buzzc_resolve_block(r, n->c);
         break;
      case BUZZC_N_WHILE:
         buzzc_resolve_expr(r, n->a);
         buzzc_resolve_block(r, n->b);
         break;
      case BUZZC_N_FOR:
         buzzc_resolve_stat(r, n->a);
         buzzc_resolve_expr(r, n->b);
         buzzc_resolve_stat(r, n->c);
         buzzc_resolve_block(r, n->d);
         break;
      case BUZZC_N_RETURN:
         if(!r->fun)
            buzzc_error(r->c, n->pos, "'return' can only be used inside a function");
         if(n->a) buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_ASSIGN:
         if(n->a->kind == BUZZC_N_NAME) {
            /* The value first: in 'x = x + 1' both are the same variable anyway */
            buzzc_resolve_expr(r, n->b);
            buzzc_resolve_name(r, n->a, 1);
         }
         else {
            buzzc_resolve_expr(r, n->a->a);
            if(n->a->kind == BUZZC_N_INDEX) buzzc_resolve_expr(r, n->a->b);
            buzzc_resolve_expr(r, n->b);
         }
         break;
      case BUZZC_N_CALLSTAT:
         buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_BLOCK:
         buzzc_resolve_block(r, n);
         break;
      case BUZZC_N_INCLUDE:
         /* The statements of an included file are part of the scope of the include */
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_resolve_stat(r, n->list[i]);
         break;
      default:
         buzzc_error(r->c, n->pos, "internal error: expression %d as a statement", n->kind);
         break;
   }
}

/****************************************/
/****************************************/

int buzzc_resolve(buzzc_t c, buzzc_node_t script) {
   struct buzzc_resolver_s r;
   memset(&r, 0, sizeof(r));
   r.c = c;
   uint32_t errors = c->nerrors;
   for(uint32_t i = 0; i < script->nlist; ++i)
      buzzc_resolve_stat(&r, script->list[i]);
   return c->nerrors == errors;
}
