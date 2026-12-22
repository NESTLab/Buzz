#include "buzzc_int.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/*
 * The resolver decides what each name refers to.
 *
 * The VM keeps the local variables of a call in one array of slots:
 *
 *   slot 0       self
 *   then         the variables of enclosing functions that the function uses (captures)
 *   then         parameters
 *   then         variables declared with 'var', in order; a block removes its own at its end
 *
 * The captures are known only at the end of the function, so slots are first numbered without
 * them, and moved when the function ends. A closure gets its captures when it is made (D1): a
 * copy of the value, or, for a variable that changes after a closure captured it, the cell
 * that holds it, which the closure and the function then share.
 *
 * With --target=classic, as in Buzz 1, a closure made inside a function copies the whole array
 * of its parent, and its parameters come after the copy: inside a nested function, the
 * variables of the enclosing functions keep their slots, and the new ones continue the
 * numbering. Variables that would need a cell are errors.
 *
 * Names that are not local are global, also in functions. In the global scope, 'var' declares
 * a global variable, also inside blocks.
 *
 * The resolver also gives the warnings that need scopes, records the uses of global names for
 * buzzc_check.c, and, with --migrate, lists what changes meaning from Buzz 1.
 */

/****************************************/
/****************************************/

/* A loop that break and continue can leave */
struct buzzc_loop_s {
   /* The scope around the body of the loop: what break and continue keep */
   buzzc_scope_t outer;
};

/* Most names that a condition can test against nil, as in if(goto != nil) */
#define BUZZC_MAX_GUARDS 64

struct buzzc_resolver_s {
   buzzc_t c;
   /* The function being resolved; NULL in the global scope */
   buzzc_fun_t fun;
   /* The innermost scope; NULL in the global scope */
   buzzc_scope_t scope;
   /* Blocks entered in the global scope */
   uint32_t globalblocks;
   /* The innermost loop of the current function, NULL outside loops */
   struct buzzc_loop_s* loop;
   /* Global names known to be set in the current branch */
   buzzc_node_t guards[BUZZC_MAX_GUARDS];
   uint32_t nguards;
   /* The name that the condition being resolved tests, as in 'if(goto != nil)' */
   buzzc_node_t tested;
};
typedef struct buzzc_resolver_s* buzzc_resolver_t;

static void buzzc_resolve_stat(buzzc_resolver_t r, buzzc_node_t n);
static void buzzc_resolve_expr(buzzc_resolver_t r, buzzc_node_t n);
static void buzzc_resolve_stats(buzzc_resolver_t r, buzzc_node_t* stats, uint32_t n);
static void buzzc_add_guards(buzzc_resolver_t r, buzzc_node_t n, int negated);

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

static buzzc_sym_t buzzc_newsym(buzzc_resolver_t r, const char* name, uint32_t len, buzzc_pos_t pos,
                                uint8_t kind) {
   buzzc_sym_t sym = (buzzc_sym_t)buzzc_alloc(r->c, sizeof(struct buzzc_sym_s));
   sym->name = name;
   sym->len = len;
   sym->slot = r->fun->nslots++;
   if(r->fun->nslots > r->fun->nlocals) r->fun->nlocals = r->fun->nslots;
   sym->fun = r->fun;
   sym->pos = pos;
   sym->kind = kind;
   sym->scope = r->scope;
   buzzc_avec_push(r->c, r->scope->syms, sym);
   buzzc_avec_push(r->c, r->fun->locals, sym);
   return sym;
}

/*
 * Declares a local variable in the current scope.
 */
static buzzc_sym_t buzzc_declare(buzzc_resolver_t r, const char* name, uint32_t len, buzzc_pos_t pos,
                                 uint8_t kind) {
   /* Hiding a variable of an enclosing function is allowed, but often a mistake */
   if(kind != 2 && r->fun->parent) {
      buzzc_sym_t outer = buzzc_lookup(r, name, len);
      if(outer && outer->fun != r->fun && outer->kind != 2) {
         if(kind == 1)
            buzzc_migrate(r->c, pos, "Buzz 1 uses the variable '%.*s' of the enclosing function "
                          "instead of this parameter", (int)len, name);
         buzzc_warning(r->c, pos, "'%.*s' hides the variable of the same name in the enclosing "
                       "function", (int)len, name);
      }
   }
   return buzzc_newsym(r, name, len, pos, kind);
}

/*
 * Checks that a name is not declared twice in the current function. A variable can hide one
 * of an enclosing function.
 */
static void buzzc_check_redeclared(buzzc_resolver_t r, buzzc_node_t n) {
   for(buzzc_scope_t s = r->scope; s && s->fun == r->fun; s = s->parent) {
      for(uint32_t i = 0; i < s->syms.size; ++i) {
         buzzc_sym_t sym = s->syms.data[i];
         /* self (slot 0) can be declared again */
         if(buzzc_name_eq(sym->name, sym->len, n->str, n->len) && sym->slot != 0) {
            buzzc_error(r->c, n->pos, "'%.*s' is already declared in this function",
                        (int)n->len, n->str);
            return;
         }
      }
   }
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
 * The words that Buzz 2 reserves, which are names with --std=1.
 */
static void buzzc_migrate_name(buzzc_resolver_t r, buzzc_node_t n) {
   static const char* words[] = { "true", "false", "break", "continue", "import", NULL };
   if(!r->c->migrate) return;
   for(int i = 0; words[i]; ++i) {
      if(buzzc_name_eq(n->str, n->len, words[i], (uint32_t)strlen(words[i]))) {
         if(i < 2)
            buzzc_migrate(r->c, n->pos, "'%s' is a variable in Buzz 1 (nil unless it is assigned), "
                          "and %d in Buzz 2", words[i], i == 0 ? 1 : 0);
         else
            buzzc_migrate(r->c, n->pos, "'%s' is a reserved word in Buzz 2: rename this variable",
                          words[i]);
         return;
      }
   }
}

/*
 * 1 if a global name is tested against nil around this point.
 */
static int buzzc_guarded(buzzc_resolver_t r, buzzc_node_t n) {
   for(uint32_t i = 0; i < r->nguards; ++i)
      if(buzzc_name_eq(r->guards[i]->str, r->guards[i]->len, n->str, n->len)) return 1;
   return 0;
}

/*
 * Resolves a use of a name. 'assigned' is 1 for an assignment, 2 for a compound assignment,
 * which also reads the variable.
 */
static void buzzc_resolve_name(buzzc_resolver_t r, buzzc_node_t n, int assigned) {
   buzzc_migrate_name(r, n);
   buzzc_sym_t sym = buzzc_lookup(r, n->str, n->len);
   n->sym = sym;
   if(!sym) {
      if(assigned) buzzc_global_assign(r->c, n, r->fun != NULL, NULL);
      if(assigned != 1) buzzc_global_read(r->c, n, r->tested == n || buzzc_guarded(r, n));
      return;
   }
   /* In the next step of its for(var ...), a variable is the one of the next iteration */
   int innext = sym->scope && sym->scope->innext;
   if(assigned) {
      if(innext && sym->fun == r->fun) sym->nextassigned = 1;
      else sym->assigned = 1;
   }
   if(assigned != 1) sym->read = 1;
   if(sym->fun != r->fun) {
      buzzc_capture(r, sym);
      if(innext) sym->nextcaptured = 1;
      if(sym->initializing == 1 && assigned != 1) {
         /* var f = function() { f() }: f is captured before it has its value */
         sym->initializing = 2;
         if(r->c->classic)
            buzzc_error(r->c, n->pos, "'%.*s' gets its value after this function is created: "
                        "--target=classic copies variables into functions, as Buzz 1 does, so "
                        "'%.*s' would be nil here", (int)n->len, n->str, (int)n->len, n->str);
         else
            buzzc_migrate(r->c, n->pos, "'%.*s' is nil here in Buzz 1: a function gets a copy of the "
                          "variables around it when it is created, and '%.*s' gets its value after "
                          "that", (int)n->len, n->str, (int)n->len, n->str);
      }
   }
}

/****************************************/
/****************************************/

/*
 * Values that conditions read as 1 or 0.
 */
static int buzzc_is_boolean(buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_AND:
      case BUZZC_N_OR:
         return 1;
      case BUZZC_N_UNARY:
         return n->op == BUZZC_TOK_NOT;
      case BUZZC_N_BINARY:
         return n->op >= BUZZC_TOK_EQ && n->op <= BUZZC_TOK_GTE;
      case BUZZC_N_INT:
         return n->op == BUZZC_TOK_TRUE || n->op == BUZZC_TOK_FALSE;
      default:
         return 0;
   }
}

static void buzzc_warn_bang(buzzc_resolver_t r, buzzc_node_t n) {
   buzzc_warning(r->c, n->pos, "'!' is the bitwise not: '!x' is true when x is 0 and also when "
                 "it is 1; use 'not'");
}

/*
 * A condition: of if, while, for, ?:, and the operands of and, or, not.
 */
static void buzzc_resolve_cond(buzzc_resolver_t r, buzzc_node_t n) {
   /* '!' on a comparison is reported where it is resolved */
   if(n->kind == BUZZC_N_UNARY && n->op == BUZZC_TOK_BANG && !buzzc_is_boolean(n->a))
      buzzc_warn_bang(r, n);
   /* Testing a name that only some robots have is how to use it safely */
   buzzc_node_t tested = NULL;
   if(n->kind == BUZZC_N_NAME) tested = n;
   else if(n->kind == BUZZC_N_BINARY && (n->op == BUZZC_TOK_EQ || n->op == BUZZC_TOK_NEQ)) {
      if(n->b->kind == BUZZC_N_NIL && n->a->kind == BUZZC_N_NAME) tested = n->a;
      else if(n->a->kind == BUZZC_N_NIL && n->b->kind == BUZZC_N_NAME) tested = n->b;
   }
   buzzc_node_t outer = r->tested;
   r->tested = tested;
   buzzc_resolve_expr(r, n);
   r->tested = outer;
}

/*
 * Resolves an expression where a condition is known to be true (negated = 0) or false (1),
 * as the right side of 'and' and 'or' or the branches of '?:'.
 */
static void buzzc_resolve_guarded(buzzc_resolver_t r, buzzc_node_t cond, int negated,
                                  buzzc_node_t n, int as_cond) {
   uint32_t nguards = r->nguards;
   buzzc_add_guards(r, cond, negated);
   if(as_cond) buzzc_resolve_cond(r, n);
   else buzzc_resolve_expr(r, n);
   r->nguards = nguards;
}

/*
 * Adds the names that a condition proves set, as in 'goto != nil' or 'goto and x'.
 * 'negated' is 1 for the else branch.
 */
static void buzzc_add_guards(buzzc_resolver_t r, buzzc_node_t n, int negated) {
   if(r->nguards >= BUZZC_MAX_GUARDS) return;
   if(!negated) {
      if(n->kind == BUZZC_N_NAME && !n->sym) r->guards[r->nguards++] = n;
      else if(n->kind == BUZZC_N_AND) {
         buzzc_add_guards(r, n->a, 0);
         buzzc_add_guards(r, n->b, 0);
      }
      else if(n->kind == BUZZC_N_BINARY && n->op == BUZZC_TOK_NEQ) {
         if(n->b->kind == BUZZC_N_NIL) buzzc_add_guards(r, n->a, 0);
         else if(n->a->kind == BUZZC_N_NIL) buzzc_add_guards(r, n->b, 0);
      }
      else if(n->kind == BUZZC_N_UNARY && n->op == BUZZC_TOK_NOT)
         buzzc_add_guards(r, n->a, 1);
   }
   else {
      if(n->kind == BUZZC_N_OR) {
         buzzc_add_guards(r, n->a, 1);
         buzzc_add_guards(r, n->b, 1);
      }
      else if(n->kind == BUZZC_N_BINARY && n->op == BUZZC_TOK_EQ) {
         if(n->b->kind == BUZZC_N_NIL) buzzc_add_guards(r, n->a, 0);
         else if(n->a->kind == BUZZC_N_NIL) buzzc_add_guards(r, n->b, 0);
      }
      else if(n->kind == BUZZC_N_UNARY && n->op == BUZZC_TOK_NOT)
         buzzc_add_guards(r, n->a, 0);
   }
}

/*
 * 1 if an expression calls a function, outside the functions it defines.
 */
static int buzzc_has_call(buzzc_node_t n) {
   if(!n || n->kind == BUZZC_N_FUNCTION) return 0;
   if(n->kind == BUZZC_N_CALL) return 1;
   if(buzzc_has_call(n->a) || buzzc_has_call(n->b) || buzzc_has_call(n->c) || buzzc_has_call(n->d))
      return 1;
   for(uint32_t i = 0; i < n->nlist; ++i)
      if(buzzc_has_call(n->list[i])) return 1;
   return 0;
}

/*
 * The operators whose meaning changed from Buzz 1 (section 4.1 of the plan).
 */
static void buzzc_migrate_logic(buzzc_resolver_t r, buzzc_node_t n) {
   if(!r->c->migrate) return;
   const char* op = n->kind == BUZZC_N_AND ? "and" : "or";
   if(n->a->kind == BUZZC_N_UNARY && n->a->op == BUZZC_TOK_NOT && !n->a->paren)
      buzzc_migrate(r->c, n->a->pos, "Buzz 1 applies this 'not' to the whole condition that follows; "
                    "Buzz 2 only to its operand: write 'not (...)' to keep the old meaning");
   if(n->kind == BUZZC_N_OR && n->b->kind == BUZZC_N_AND && !n->b->paren)
      buzzc_migrate(r->c, n->pos, "Buzz 1 reads 'a or b and c' as '(a or b) and c', Buzz 2 as "
                    "'a or (b and c)'");
   if(buzzc_has_call(n->b))
      buzzc_migrate(r->c, n->pos, "Buzz 1 always computes the right side of '%s', Buzz 2 not when "
                    "the left side decides: the call on the right may not happen", op);
}

/*
 * Integers must fit in 32 bits. -2147483648 is fine, and so are 0x80000000 to 0xFFFFFFFF, which
 * stand for negative numbers as in C.
 */
static void buzzc_check_int(buzzc_resolver_t r, buzzc_node_t n, int negated) {
   uint64_t v = buzzc_int_literal(n->str, n->len);
   int hex = n->len > 1 && (n->str[1] == 'x' || n->str[1] == 'X');
   if(hex ? v <= UINT32_MAX : (v <= INT32_MAX || (negated && v == (uint64_t)INT32_MAX + 1))) return;
   buzzc_error(r->c, n->pos, "the integer %s%.*s is too %s: integers have 32 bits, from %s",
               negated ? "-" : "", (int)n->len, n->str, negated ? "small" : "large",
               hex ? "0x0 to 0xFFFFFFFF" : "-2147483648 to 2147483647");
}

static void buzzc_check_float(buzzc_resolver_t r, buzzc_node_t n) {
   if(isinf(buzzc_float_literal(n->str, n->len)))
      buzzc_error(r->c, n->pos, "the number %.*s is too large for a 32-bit float (at most about 3.4e38)",
                  (int)n->len, n->str);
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
         if(sym->kind == 2) continue;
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
   struct buzzc_loop_s* oldloop = r->loop;
   int classic = r->c->classic;
   f->base = (classic && oldfun) ? oldfun->nslots : 0;
   f->nslots = f->base;
   f->nlocals = f->nslots;
   r->fun = f;
   r->loop = NULL;
   if(!oldfun) r->scope = NULL;
   buzzc_scope_t s = buzzc_scope_push(r);
   /* A function starts with self; with --target=classic, nested ones inherit their parent's */
   if(!oldfun || !classic) buzzc_newsym(r, "self", 4, fn->pos, 1);
   uint32_t first = s->syms.size;
   /* Parameters */
   for(uint32_t i = 0; i < fn->nlist; ++i) {
      buzzc_node_t p = fn->list[i];
      buzzc_migrate_name(r, p);
      for(uint32_t j = first; j < s->syms.size; ++j) {
         if(buzzc_name_eq(s->syms.data[j]->name, s->syms.data[j]->len, p->str, p->len)) {
            buzzc_error(r->c, p->pos, "the parameter '%.*s' appears twice", (int)p->len, p->str);
            break;
         }
      }
      p->sym = buzzc_declare(r, p->str, p->len, p->pos, 1);
   }
   /* Default values see all the parameters, as the slots of all of them exist when they run.
      A parameter with a default value has its value once its own default value has run. */
   for(uint32_t i = 0; i < fn->nlist; ++i)
      if(fn->list[i]->a) fn->list[i]->sym->initializing = 1;
   for(uint32_t i = 0; i < fn->nlist; ++i) {
      if(!fn->list[i]->a) continue;
      buzzc_resolve_expr(r, fn->list[i]->a);
      if(fn->list[i]->sym->initializing == 1) fn->list[i]->sym->initializing = 0;
   }
   /* The body shares the scope of the parameters */
   buzzc_node_t body = fn->a;
   body->scope = s;
   buzzc_resolve_stats(r, body->list, body->nlist);
   /*
    * Variables that are never read, and the captured ones that need a cell: those that change
    * after a closure may have captured them. That is, those assigned after their declaration,
    * those captured before they have their value, and the variable of a for(var ...) captured
    * in the next step that changes it. The variable of a for(var ...) is a new one at each
    * iteration (D1), so a closure made in the body sees the value of its iteration, which only
    * an assignment in the body can change.
    */
   for(uint32_t i = 0; i < f->locals.size; ++i) {
      buzzc_sym_t sym = f->locals.data[i];
      if(sym->kind == 0 && !sym->read && sym->name[0] != '_')
         buzzc_warning(r->c, sym->pos, "'%.*s' is never used", (int)sym->len, sym->name);
      if(!sym->captured) continue;
      int changes = sym->assigned || (sym->nextcaptured && sym->nextassigned);
      sym->cell = changes || sym->initializing == 2;
      if(changes) {
         if(classic)
            buzzc_error(r->c, sym->pos, "'%.*s' is used by a function created inside this one, and it "
                        "changes after that: --target=classic copies variables into functions, as "
                        "Buzz 1 does, so the function would not see the change", (int)sym->len, sym->name);
         else
            buzzc_migrate(r->c, sym->pos, "'%.*s' is used by a function created inside this one, and "
                          "it is assigned after its declaration: Buzz 1 gives that function a copy, "
                          "Buzz 2 shares the variable", (int)sym->len, sym->name);
      }
   }
   /* The captures come after self: move the other slots */
   if(!classic) {
      uint32_t k = f->captures.size;
      for(uint32_t i = 0; i < f->locals.size; ++i)
         if(f->locals.data[i]->slot > 0) f->locals.data[i]->slot += k;
      f->nlocals += k;
   }
   /* Leave the function */
   r->fun = oldfun;
   r->scope = oldscope;
   r->globalblocks = oldblocks;
   r->loop = oldloop;
}

/****************************************/
/****************************************/

static void buzzc_resolve_expr(buzzc_resolver_t r, buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_NIL:
      case BUZZC_N_STRING:
         break;
      case BUZZC_N_INT:
         buzzc_check_int(r, n, 0);
         break;
      case BUZZC_N_FLOAT:
         buzzc_check_float(r, n);
         break;
      case BUZZC_N_NAME:
         buzzc_resolve_name(r, n, 0);
         break;
      case BUZZC_N_UNARY:
         if(n->op == BUZZC_TOK_MINUS && n->a->kind == BUZZC_N_INT && !n->a->paren) {
            buzzc_check_int(r, n->a, 1);
            break;
         }
         if(n->op == BUZZC_TOK_MINUS && n->a->kind == BUZZC_N_BINARY && n->a->op == BUZZC_TOK_CARET &&
            !n->a->paren)
            buzzc_migrate(r->c, n->pos, "Buzz 1 reads '-x^y' as '(-x)^y', Buzz 2 as '-(x^y)'");
         if(n->op == BUZZC_TOK_BANG && buzzc_is_boolean(n->a)) buzzc_warn_bang(r, n);
         if(n->op == BUZZC_TOK_NOT) buzzc_resolve_cond(r, n->a);
         else buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_MEMBER:
         buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_AND:
      case BUZZC_N_OR:
         buzzc_migrate_logic(r, n);
         buzzc_resolve_cond(r, n->a);
         /* 'goto and goto(1, 2)', 'not goto or goto(1, 2)' */
         buzzc_resolve_guarded(r, n->a, n->kind == BUZZC_N_OR, n->b, 1);
         break;
      case BUZZC_N_COND:
         buzzc_resolve_cond(r, n->a);
         buzzc_resolve_guarded(r, n->a, 0, n->b, 0);
         buzzc_resolve_guarded(r, n->a, 1, n->c, 0);
         break;
      case BUZZC_N_BINARY:
      case BUZZC_N_COALESCE:
      case BUZZC_N_INDEX:
         buzzc_resolve_expr(r, n->a);
         buzzc_resolve_expr(r, n->b);
         break;
      case BUZZC_N_CALL:
         buzzc_resolve_expr(r, n->a);
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_resolve_expr(r, n->list[i]);
         buzzc_global_call(r->c, n);
         break;
      case BUZZC_N_TABLE:
         /* Keys in [brackets] are expressions; the others are constants */
         for(uint32_t i = 0; i < n->nlist; ++i)
            buzzc_resolve_expr(r, n->list[i]);
         break;
      case BUZZC_N_ARRAY:
         for(uint32_t i = 0; i < n->nlist; ++i)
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
      buzzc_resolve_stats(r, b->list, b->nlist);
      buzzc_scope_pop(r);
   }
   else {
      ++r->globalblocks;
      buzzc_resolve_stats(r, b->list, b->nlist);
      --r->globalblocks;
   }
}

/*
 * The body of a loop.
 */
static void buzzc_resolve_loop_body(buzzc_resolver_t r, buzzc_node_t body) {
   struct buzzc_loop_s loop = { r->scope };
   struct buzzc_loop_s* old = r->loop;
   r->loop = &loop;
   buzzc_resolve_block(r, body);
   r->loop = old;
}

/*
 * 1 if the code after a statement never runs.
 */
static int buzzc_terminates(buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_RETURN:
      case BUZZC_N_BREAK:
      case BUZZC_N_CONTINUE:
         return 1;
      case BUZZC_N_BLOCK:
         for(uint32_t i = 0; i < n->nlist; ++i)
            if(buzzc_terminates(n->list[i])) return 1;
         return 0;
      case BUZZC_N_IF:
         return n->c && buzzc_terminates(n->b) && buzzc_terminates(n->c);
      default:
         return 0;
   }
}

static void buzzc_resolve_stats(buzzc_resolver_t r, buzzc_node_t* stats, uint32_t n) {
   int done = 0;
   for(uint32_t i = 0; i < n; ++i) {
      if(done == 1 && stats[i]->kind != BUZZC_N_FUNDEF) {
         buzzc_warning(r->c, stats[i]->pos, "this code is never reached");
         done = 2;
      }
      buzzc_resolve_stat(r, stats[i]);
      if(!done && buzzc_terminates(stats[i])) done = 1;
   }
}

/*
 * Temporaries for an assignment that uses its table and key twice, as in t[f()] += 1. They hold
 * the parts that can't be computed twice. In a function they are local slots that exist only
 * during the assignment, created before anything is computed so that the closures made inside
 * get the right activation record. Outside functions, hidden global variables hold them.
 */
static void buzzc_declare_temps(buzzc_resolver_t r, buzzc_node_t n, uint32_t count) {
   n->ntmp = count;
   if(!r->fun || count == 0) return;
   for(uint32_t i = 0; i < count; ++i)
      n->tmp[i] = buzzc_declare(r, "$", 1, n->pos, 2);
}

static void buzzc_resolve_assign(buzzc_resolver_t r, buzzc_node_t n) {
   buzzc_node_t t = n->a;
   if(t->kind == BUZZC_N_NAME) {
      /* The value first: in 'x = x + 1' both are the same variable anyway */
      buzzc_resolve_expr(r, n->b);
      buzzc_resolve_name(r, t, n->op ? 2 : 1);
      return;
   }
   /* t.k = v, t[k] = v */
   uint32_t count = 0;
   if(n->op) {
      if(!buzzc_is_pure(t->a)) ++count;
      if(t->kind == BUZZC_N_INDEX && !buzzc_is_pure(t->b)) ++count;
   }
   int scoped = r->fun && count > 0;
   if(scoped) buzzc_scope_push(r);
   buzzc_declare_temps(r, n, count);
   buzzc_resolve_expr(r, t->a);
   if(t->kind == BUZZC_N_INDEX) buzzc_resolve_expr(r, t->b);
   buzzc_resolve_expr(r, n->b);
   if(scoped) buzzc_scope_pop(r);
}

static void buzzc_resolve_stat(buzzc_resolver_t r, buzzc_node_t n) {
   switch(n->kind) {
      case BUZZC_N_VAR: {
         if(r->fun) {
            buzzc_migrate_name(r, n);
            buzzc_check_redeclared(r, n);
            /* The variable exists while its value is computed, as in 'var f = function() {...}' */
            n->sym = buzzc_declare(r, n->str, n->len, n->pos, 0);
            n->sym->initializing = 1;
            if(n->a) buzzc_resolve_expr(r, n->a);
            if(n->sym->initializing == 1) n->sym->initializing = 0;
         }
         else {
            buzzc_migrate_name(r, n);
            if(n->a) buzzc_resolve_expr(r, n->a);
            buzzc_global_assign(r->c, n, 0, NULL);
         }
         break;
      }
      case BUZZC_N_DESTRUCT:
         /* The value is computed before the variables exist */
         buzzc_resolve_expr(r, n->a);
         for(uint32_t i = 0; i < n->nlist; ++i) {
            buzzc_node_t v = n->list[i];
            buzzc_migrate_name(r, v);
            for(uint32_t j = 0; j < i; ++j)
               if(buzzc_name_eq(n->list[j]->str, n->list[j]->len, v->str, v->len))
                  buzzc_error(r->c, v->pos, "'%.*s' appears twice", (int)v->len, v->str);
            if(r->fun) {
               buzzc_check_redeclared(r, v);
               v->sym = buzzc_declare(r, v->str, v->len, v->pos, 0);
            }
            else buzzc_global_assign(r->c, v, 0, NULL);
         }
         if(!r->fun && !buzzc_is_pure(n->a)) n->ntmp = 1;
         break;
      case BUZZC_N_FUNDEF:
         if(r->fun) {
            /* A local function: a variable that holds it */
            buzzc_migrate_name(r, n);
            buzzc_check_redeclared(r, n);
            n->sym = buzzc_declare(r, n->str, n->len, n->pos, 0);
            n->sym->initializing = 1;
            buzzc_resolve_function(r, n->a);
            if(n->sym->initializing == 1) n->sym->initializing = 0;
            break;
         }
         if(r->globalblocks)
            buzzc_error(r->c, n->pos,
                        "function %.*s() is defined inside a block; define it outside",
                        (int)n->len, n->str);
         buzzc_migrate_name(r, n);
         buzzc_global_assign(r->c, n, 0, n->a);
         buzzc_resolve_function(r, n->a);
         break;
      case BUZZC_N_IF: {
         buzzc_resolve_cond(r, n->a);
         uint32_t nguards = r->nguards;
         buzzc_add_guards(r, n->a, 0);
         buzzc_resolve_block(r, n->b);
         r->nguards = nguards;
         if(n->c) {
            buzzc_add_guards(r, n->a, 1);
            buzzc_resolve_block(r, n->c);
            r->nguards = nguards;
         }
         break;
      }
      case BUZZC_N_WHILE: {
         buzzc_resolve_cond(r, n->a);
         uint32_t nguards = r->nguards;
         buzzc_add_guards(r, n->a, 0);
         buzzc_resolve_loop_body(r, n->b);
         r->nguards = nguards;
         break;
      }
      case BUZZC_N_FOR:
         /* for(var i = ...) declares i for the whole loop */
         if(r->fun) n->scope = buzzc_scope_push(r);
         buzzc_resolve_stat(r, n->a);
         buzzc_resolve_cond(r, n->b);
         buzzc_resolve_loop_body(r, n->d);
         /* The next step runs after the body, when the variables of the body are gone */
         if(n->scope) n->scope->innext = 1;
         buzzc_resolve_stat(r, n->c);
         if(n->scope) n->scope->innext = 0;
         if(r->fun) buzzc_scope_pop(r);
         break;
      case BUZZC_N_BREAK:
      case BUZZC_N_CONTINUE:
         if(!r->loop) {
            buzzc_error(r->c, n->pos, "'%s' can only be used inside a loop",
                        n->kind == BUZZC_N_BREAK ? "break" : "continue");
            break;
         }
         /* Leaving the blocks of the loop body removes their variables */
         for(buzzc_scope_t s = r->scope; s && s != r->loop->outer; s = s->parent)
            n->count += s->syms.size;
         break;
      case BUZZC_N_RETURN:
         if(!r->fun)
            buzzc_error(r->c, n->pos, "'return' can only be used inside a function");
         if(n->a) buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_ASSIGN:
         buzzc_resolve_assign(r, n);
         break;
      case BUZZC_N_CALLSTAT:
         buzzc_resolve_expr(r, n->a);
         break;
      case BUZZC_N_BLOCK:
         buzzc_resolve_block(r, n);
         break;
      case BUZZC_N_INCLUDE:
         /* The statements of an included file are part of the scope of the include */
         buzzc_resolve_stats(r, n->list, n->nlist);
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
   buzzc_resolve_stats(&r, script->list, script->nlist);
   return c->nerrors == errors;
}
