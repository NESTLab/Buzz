#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "buzzc_int.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/*
 * A Pratt parser. Expressions are parsed by binding power: an operator takes the operand on its
 * left only if it binds tighter than the operator that is waiting for that operand.
 *
 * Newlines do not end statements: a statement ends where the next token can't continue it.
 * The exception is 'return', which a newline always ends.
 *
 * After a syntax error, the parser skips to the start of the next statement and goes on, so
 * that one run reports several errors.
 */

/****************************************/
/****************************************/

/* Binding powers, from the loosest to the tightest */
enum {
   BUZZC_BP_NONE    = 0,
   BUZZC_BP_OR      = 10,  /* or                    */
   BUZZC_BP_AND     = 20,  /* and                   */
   BUZZC_BP_NOT     = 30,  /* not x (prefix)        */
   BUZZC_BP_CMP     = 40,  /* == != < <= > >=       */
   BUZZC_BP_ADD     = 50,  /* + -                   */
   BUZZC_BP_MUL     = 60,  /* * /                   */
   BUZZC_BP_MOD     = 70,  /* %                     */
   BUZZC_BP_NEG     = 75,  /* -x +x (prefix)        */
   BUZZC_BP_POW     = 80,  /* ^, right associative  */
   BUZZC_BP_SHIFT   = 90,  /* << >>                 */
   BUZZC_BP_BITWISE = 100, /* & |                   */
   BUZZC_BP_BNOT    = 110, /* !x (prefix)           */
   BUZZC_BP_POSTFIX = 120  /* f(x) t[k] t.k         */
};

/*
 * The table of binary operators. Adding an operator takes one line here, plus its code in the
 * code generator.
 */
static const struct {
   buzzc_tok_e tok;
   int bp;
   int right; /* 1 if right associative */
} buzzc_infix[] = {
   { BUZZC_TOK_OR,      BUZZC_BP_OR,      0 },
   { BUZZC_TOK_AND,     BUZZC_BP_AND,     0 },
   { BUZZC_TOK_EQ,      BUZZC_BP_CMP,     0 },
   { BUZZC_TOK_NEQ,     BUZZC_BP_CMP,     0 },
   { BUZZC_TOK_LT,      BUZZC_BP_CMP,     0 },
   { BUZZC_TOK_LTE,     BUZZC_BP_CMP,     0 },
   { BUZZC_TOK_GT,      BUZZC_BP_CMP,     0 },
   { BUZZC_TOK_GTE,     BUZZC_BP_CMP,     0 },
   { BUZZC_TOK_PLUS,    BUZZC_BP_ADD,     0 },
   { BUZZC_TOK_MINUS,   BUZZC_BP_ADD,     0 },
   { BUZZC_TOK_STAR,    BUZZC_BP_MUL,     0 },
   { BUZZC_TOK_SLASH,   BUZZC_BP_MUL,     0 },
   { BUZZC_TOK_PERCENT, BUZZC_BP_MOD,     0 },
   { BUZZC_TOK_CARET,   BUZZC_BP_POW,     1 },
   { BUZZC_TOK_SHL,     BUZZC_BP_SHIFT,   0 },
   { BUZZC_TOK_SHR,     BUZZC_BP_SHIFT,   0 },
   { BUZZC_TOK_AMP,     BUZZC_BP_BITWISE, 0 },
   { BUZZC_TOK_PIPE,    BUZZC_BP_BITWISE, 0 },
   { BUZZC_TOK_EOF,     BUZZC_BP_NONE,    0 }
};

/****************************************/
/****************************************/

struct buzzc_parser_s {
   buzzc_t c;
   uint32_t file;
   buzzc_tokens_t toks;
   uint32_t i;
   /* Where to go after a syntax error */
   jmp_buf* recover;
   /* Where to go when parsing must stop (c->stop) */
   jmp_buf* fatal;
   /* Current nesting of parse functions */
   uint32_t depth;
};
typedef struct buzzc_parser_s* buzzc_parser_t;

static buzzc_node_t buzzc_parse_expr(buzzc_parser_t p, int minbp);
static buzzc_node_t buzzc_parse_statement(buzzc_parser_t p);
static buzzc_node_t buzzc_parse_block(buzzc_parser_t p);
static buzzc_node_t buzzc_parse_file(buzzc_t c, uint32_t file);

/****************************************/
/****************************************/

#define buzzc_peek(P)  (&(P)->toks.data[(P)->i])
#define buzzc_check(P, T) (buzzc_peek(P)->type == (T))

static buzzc_token_t* buzzc_advance(buzzc_parser_t p) {
   buzzc_token_t* t = buzzc_peek(p);
   if(t->type != BUZZC_TOK_EOF) ++p->i;
   return t;
}

static int buzzc_accept(buzzc_parser_t p, buzzc_tok_e type) {
   if(!buzzc_check(p, type)) return 0;
   buzzc_advance(p);
   return 1;
}

/*
 * Describes a token for a message.
 */
static const char* buzzc_tokstr(buzzc_parser_t p, const buzzc_token_t* t) {
   if(t->type == BUZZC_TOK_ID || t->type == BUZZC_TOK_INT || t->type == BUZZC_TOK_FLOAT) {
      uint32_t len = t->len > 40 ? 40 : t->len;
      char* s = (char*)buzzc_alloc(p->c, len + 3);
      s[0] = '\'';
      memcpy(s + 1, t->text, len);
      s[len + 1] = '\'';
      return s;
   }
   return buzzc_tok_desc[t->type];
}

/*
 * Reports a syntax error and goes back to the statement being parsed.
 */
#ifdef __GNUC__
__attribute__((noreturn, format(printf, 3, 4)))
#endif
static void buzzc_syntax_error(buzzc_parser_t p, buzzc_pos_t pos, const char* fmt, ...) {
   va_list ap;
   va_start(ap, fmt);
   char msg[512];
   vsnprintf(msg, sizeof(msg), fmt, ap);
   va_end(ap);
   buzzc_error(p->c, pos, "%s", msg);
   longjmp(*(p->c->stop ? p->fatal : p->recover), 1);
}

/*
 * An error after which parsing stops: what follows would only give more errors.
 */
static void buzzc_fatal_error(buzzc_parser_t p, buzzc_pos_t pos, const char* msg) {
   buzzc_error(p->c, pos, "%s", msg);
   p->c->stop = 1;
   longjmp(*p->fatal, 1);
}

#define BUZZC_STR2(X) #X
#define BUZZC_STR(X) BUZZC_STR2(X)

static buzzc_token_t* buzzc_expect(buzzc_parser_t p, buzzc_tok_e type, const char* context) {
   buzzc_token_t* t = buzzc_peek(p);
   if(t->type != type) {
      if(context)
         buzzc_syntax_error(p, t->pos, "expected %s %s, found %s",
                            buzzc_tok_desc[type], context, buzzc_tokstr(p, t));
      else
         buzzc_syntax_error(p, t->pos, "expected %s, found %s",
                            buzzc_tok_desc[type], buzzc_tokstr(p, t));
   }
   return buzzc_advance(p);
}

/*
 * A name; the reserved words are refused with a clear message.
 */
static buzzc_token_t* buzzc_expect_name(buzzc_parser_t p, const char* context) {
   buzzc_token_t* t = buzzc_peek(p);
   if(buzzc_tok_isreserved(t->type))
      buzzc_syntax_error(p, t->pos, "%s is a reserved word, it can't be used as a name",
                         buzzc_tokstr(p, t));
   return buzzc_expect(p, BUZZC_TOK_ID, context);
}

static void buzzc_enter(buzzc_parser_t p) {
   if(++p->depth > BUZZC_MAX_DEPTH)
      buzzc_fatal_error(p, buzzc_peek(p)->pos,
                        "the script is nested too deeply (more than " BUZZC_STR(BUZZC_MAX_DEPTH) " levels)");
}

#define buzzc_leave(P) (--(P)->depth)

/****************************************/
/****************************************/

static buzzc_node_t buzzc_node_new(buzzc_parser_t p, buzzc_node_e kind, buzzc_pos_t pos) {
   buzzc_node_t n = (buzzc_node_t)buzzc_alloc(p->c, sizeof(struct buzzc_node_s));
   n->kind = kind;
   n->pos = pos;
   n->endpos = pos;
   n->depth = 1;
   return n;
}

/*
 * Updates the depth of a node from its children, and refuses trees that are too deep for
 * the recursive passes that follow.
 */
static void buzzc_node_depth(buzzc_parser_t p, buzzc_node_t n) {
   uint32_t d = 0;
   if(n->a && n->a->depth > d) d = n->a->depth;
   if(n->b && n->b->depth > d) d = n->b->depth;
   if(n->c && n->c->depth > d) d = n->c->depth;
   if(n->d && n->d->depth > d) d = n->d->depth;
   for(uint32_t i = 0; i < n->nlist; ++i)
      if(n->list[i] && n->list[i]->depth > d) d = n->list[i]->depth;
   n->depth = d + 1;
   if(n->depth > BUZZC_MAX_DEPTH)
      buzzc_fatal_error(p, n->pos,
                        "this is nested too deeply (more than " BUZZC_STR(BUZZC_MAX_DEPTH) " levels)");
}

/*
 * A list of nodes being built. Lists grow in the arena, because a syntax error abandons
 * them half-built.
 */
typedef BUZZC_VEC(buzzc_node_t) buzzc_nodes_t;

static void buzzc_list_push(buzzc_parser_t p, buzzc_nodes_t* l, buzzc_node_t n) {
   if(l->size == l->cap) {
      uint32_t ncap = l->cap ? l->cap * 2 : 4;
      buzzc_node_t* nd = (buzzc_node_t*)buzzc_alloc(p->c, ncap * sizeof(buzzc_node_t));
      if(l->size) memcpy(nd, l->data, l->size * sizeof(buzzc_node_t));
      l->data = nd;
      l->cap = ncap;
   }
   l->data[l->size++] = n;
}

static void buzzc_node_takelist(buzzc_node_t n, buzzc_nodes_t* l) {
   n->list = l->data;
   n->nlist = l->size;
}

/****************************************/
/****************************************/

/*
 * Tokens that can start an expression.
 */
static int buzzc_starts_expr(buzzc_tok_e t) {
   switch(t) {
      case BUZZC_TOK_ID: case BUZZC_TOK_INT: case BUZZC_TOK_FLOAT: case BUZZC_TOK_STRING:
      case BUZZC_TOK_NIL: case BUZZC_TOK_LPAREN: case BUZZC_TOK_LBRACE: case BUZZC_TOK_FUNCTION:
      case BUZZC_TOK_NOT: case BUZZC_TOK_MINUS: case BUZZC_TOK_PLUS: case BUZZC_TOK_BANG:
         return 1;
      default:
         return 0;
   }
}

static int buzzc_iscmp(buzzc_tok_e t) {
   return t >= BUZZC_TOK_EQ && t <= BUZZC_TOK_GTE;
}

/*
 * Gives a name to a function expression, for call stacks: the variable or key it is
 * assigned to.
 */
static void buzzc_name_function(buzzc_node_t value, const char* name, uint32_t len) {
   if(value && value->kind == BUZZC_N_FUNCTION && !value->str) {
      value->str = name;
      value->len = len;
   }
}

/****************************************/
/****************************************/

/*
 * function(a, b) { ... }
 * The 'function' token and the name, if any, have been read.
 */
static buzzc_node_t buzzc_parse_function_rest(buzzc_parser_t p, buzzc_pos_t pos, int docstring) {
   buzzc_node_t f = buzzc_node_new(p, BUZZC_N_FUNCTION, pos);
   buzzc_nodes_t params = { NULL, 0, 0 };
   buzzc_expect(p, BUZZC_TOK_LPAREN, "before the parameters");
   if(!buzzc_check(p, BUZZC_TOK_RPAREN)) {
      do {
         buzzc_token_t* t = buzzc_expect_name(p, "for a parameter");
         buzzc_node_t n = buzzc_node_new(p, BUZZC_N_NAME, t->pos);
         n->str = t->text;
         n->len = t->len;
         buzzc_list_push(p, &params, n);
      } while(buzzc_accept(p, BUZZC_TOK_COMMA));
   }
   buzzc_expect(p, BUZZC_TOK_RPAREN, "after the parameters");
   buzzc_node_takelist(f, &params);
   /* A string before the body documents the function */
   if(docstring) buzzc_accept(p, BUZZC_TOK_STRING);
   f->a = buzzc_parse_block(p);
   f->endpos = f->a->endpos;
   buzzc_node_depth(p, f);
   return f;
}

/*
 * { .key = value, .key = value }
 */
static buzzc_node_t buzzc_parse_table(buzzc_parser_t p) {
   buzzc_token_t* open = buzzc_advance(p);
   buzzc_node_t t = buzzc_node_new(p, BUZZC_N_TABLE, open->pos);
   buzzc_nodes_t entries = { NULL, 0, 0 };
   if(!buzzc_check(p, BUZZC_TOK_RBRACE)) {
      do {
         buzzc_token_t* dot = buzzc_peek(p);
         if(dot->type != BUZZC_TOK_DOT)
            buzzc_syntax_error(p, dot->pos, "expected '.key = value' in the table, found %s",
                               buzzc_tokstr(p, dot));
         buzzc_advance(p);
         buzzc_token_t* k = buzzc_advance(p);
         buzzc_node_t key;
         if(k->type == BUZZC_TOK_ID || buzzc_tok_isreserved(k->type)) {
            key = buzzc_node_new(p, BUZZC_N_STRING, k->pos);
         }
         else if(k->type == BUZZC_TOK_INT) {
            key = buzzc_node_new(p, BUZZC_N_INT, k->pos);
         }
         else if(k->type == BUZZC_TOK_FLOAT) {
            key = buzzc_node_new(p, BUZZC_N_FLOAT, k->pos);
         }
         else
            buzzc_syntax_error(p, k->pos, "expected a name or a number after '.', found %s",
                               buzzc_tokstr(p, k));
         key->str = k->text;
         key->len = k->len;
         buzzc_expect(p, BUZZC_TOK_ASSIGN, "after the key");
         buzzc_node_t value = buzzc_parse_expr(p, BUZZC_BP_NONE);
         if(key->kind == BUZZC_N_STRING) buzzc_name_function(value, key->str, key->len);
         buzzc_list_push(p, &entries, key);
         buzzc_list_push(p, &entries, value);
      } while(buzzc_accept(p, BUZZC_TOK_COMMA));
   }
   if(!buzzc_check(p, BUZZC_TOK_RBRACE))
      buzzc_syntax_error(p, buzzc_peek(p)->pos, "expected ',' or '}' in the table, found %s",
                         buzzc_tokstr(p, buzzc_peek(p)));
   t->endpos = buzzc_advance(p)->pos;
   buzzc_node_takelist(t, &entries);
   buzzc_node_depth(p, t);
   return t;
}

/*
 * The start of an expression: a value, a prefix operator, or a parenthesis.
 */
static buzzc_node_t buzzc_parse_prefix(buzzc_parser_t p) {
   buzzc_token_t* t = buzzc_peek(p);
   buzzc_node_t n;
   switch(t->type) {
      case BUZZC_TOK_INT:
      case BUZZC_TOK_FLOAT:
      case BUZZC_TOK_STRING:
      case BUZZC_TOK_ID:
         n = buzzc_node_new(p,
                            t->type == BUZZC_TOK_INT ? BUZZC_N_INT :
                            t->type == BUZZC_TOK_FLOAT ? BUZZC_N_FLOAT :
                            t->type == BUZZC_TOK_STRING ? BUZZC_N_STRING :
                            BUZZC_N_NAME,
                            t->pos);
         n->str = t->text;
         n->len = t->len;
         buzzc_advance(p);
         return n;
      case BUZZC_TOK_NIL:
         buzzc_advance(p);
         return buzzc_node_new(p, BUZZC_N_NIL, t->pos);
      case BUZZC_TOK_LPAREN: {
         buzzc_advance(p);
         n = buzzc_parse_expr(p, BUZZC_BP_NONE);
         buzzc_expect(p, BUZZC_TOK_RPAREN, "to close the parenthesis");
         return n;
      }
      case BUZZC_TOK_LBRACE:
         return buzzc_parse_table(p);
      case BUZZC_TOK_FUNCTION:
         buzzc_advance(p);
         if(buzzc_check(p, BUZZC_TOK_ID))
            buzzc_syntax_error(p, buzzc_peek(p)->pos,
                               "a function defined inside an expression has no name; "
                               "write 'function(...) { ... }'");
         return buzzc_parse_function_rest(p, t->pos, 0);
      case BUZZC_TOK_NOT:
      case BUZZC_TOK_MINUS:
      case BUZZC_TOK_PLUS:
      case BUZZC_TOK_BANG: {
         buzzc_advance(p);
         n = buzzc_node_new(p, BUZZC_N_UNARY, t->pos);
         n->op = t->type;
         n->a = buzzc_parse_expr(p,
                                 t->type == BUZZC_TOK_NOT ? BUZZC_BP_NOT :
                                 t->type == BUZZC_TOK_BANG ? BUZZC_BP_BNOT :
                                 BUZZC_BP_NEG);
         buzzc_node_depth(p, n);
         return n;
      }
      default:
         buzzc_syntax_error(p, t->pos, "expected an expression, found %s", buzzc_tokstr(p, t));
   }
}

/*
 * The arguments of a call; the '(' is the current token.
 */
static buzzc_node_t buzzc_parse_call(buzzc_parser_t p, buzzc_node_t callee) {
   buzzc_node_t n = buzzc_node_new(p, BUZZC_N_CALL, callee->pos);
   buzzc_advance(p);
   n->a = callee;
   buzzc_nodes_t args = { NULL, 0, 0 };
   if(!buzzc_check(p, BUZZC_TOK_RPAREN)) {
      do {
         buzzc_list_push(p, &args, buzzc_parse_expr(p, BUZZC_BP_NONE));
      } while(buzzc_accept(p, BUZZC_TOK_COMMA));
   }
   if(!buzzc_check(p, BUZZC_TOK_RPAREN))
      buzzc_syntax_error(p, buzzc_peek(p)->pos, "expected ',' or ')' in the arguments, found %s",
                         buzzc_tokstr(p, buzzc_peek(p)));
   n->endpos = buzzc_advance(p)->pos;
   buzzc_node_takelist(n, &args);
   buzzc_node_depth(p, n);
   return n;
}

static buzzc_node_t buzzc_parse_expr(buzzc_parser_t p, int minbp) {
   buzzc_enter(p);
   buzzc_node_t left = buzzc_parse_prefix(p);
   int lastcmp = 0;
   while(1) {
      buzzc_token_t* t = buzzc_peek(p);
      /* Calls, indexing, keys */
      if(BUZZC_BP_POSTFIX > minbp) {
         if(t->type == BUZZC_TOK_LPAREN) {
            left = buzzc_parse_call(p, left);
            lastcmp = 0;
            continue;
         }
         if(t->type == BUZZC_TOK_LBRACKET) {
            buzzc_advance(p);
            buzzc_node_t n = buzzc_node_new(p, BUZZC_N_INDEX, t->pos);
            n->a = left;
            n->b = buzzc_parse_expr(p, BUZZC_BP_NONE);
            buzzc_expect(p, BUZZC_TOK_RBRACKET, "after the index");
            buzzc_node_depth(p, n);
            left = n;
            lastcmp = 0;
            continue;
         }
         if(t->type == BUZZC_TOK_DOT) {
            buzzc_advance(p);
            buzzc_token_t* k = buzzc_peek(p);
            if(k->type != BUZZC_TOK_ID && !buzzc_tok_isreserved(k->type))
               buzzc_syntax_error(p, k->pos, "expected a name after '.', found %s",
                                  buzzc_tokstr(p, k));
            buzzc_advance(p);
            buzzc_node_t n = buzzc_node_new(p, BUZZC_N_MEMBER, k->pos);
            n->a = left;
            n->str = k->text;
            n->len = k->len;
            buzzc_node_depth(p, n);
            left = n;
            lastcmp = 0;
            continue;
         }
      }
      /* Binary operators */
      int i = 0;
      while(buzzc_infix[i].tok != BUZZC_TOK_EOF && buzzc_infix[i].tok != t->type) ++i;
      int bp = buzzc_infix[i].bp;
      if(bp == BUZZC_BP_NONE || bp <= minbp) break;
      if(lastcmp && buzzc_iscmp(t->type))
         buzzc_syntax_error(p, t->pos,
                            "comparisons can't be chained: write 'a < b and b < c'");
      buzzc_advance(p);
      buzzc_node_t n = buzzc_node_new(p,
                                      t->type == BUZZC_TOK_AND ? BUZZC_N_AND :
                                      t->type == BUZZC_TOK_OR ? BUZZC_N_OR :
                                      BUZZC_N_BINARY,
                                      t->pos);
      n->op = t->type;
      n->a = left;
      n->b = buzzc_parse_expr(p, buzzc_infix[i].right ? bp - 1 : bp);
      buzzc_node_depth(p, n);
      left = n;
      lastcmp = buzzc_iscmp(t->type);
   }
   buzzc_leave(p);
   return left;
}

/****************************************/
/****************************************/

#define buzzc_is_open(T)  ((T) == BUZZC_TOK_LPAREN || (T) == BUZZC_TOK_LBRACKET || (T) == BUZZC_TOK_LBRACE)
#define buzzc_is_close(T) ((T) == BUZZC_TOK_RPAREN || (T) == BUZZC_TOK_RBRACKET || (T) == BUZZC_TOK_RBRACE)

/*
 * After a syntax error in the statement that starts at token 'start', skips tokens up to the
 * probable start of the next statement: a new line, a statement keyword, or a ';' or '}' that
 * is not inside brackets of the broken statement. A new line inside brackets opened while
 * skipping does not count: they may hold a block or a table written over several lines.
 */
static void buzzc_sync(buzzc_parser_t p, uint32_t start) {
   /* Brackets of the statement still open where the error is */
   uint32_t outer = 0;
   for(uint32_t i = start; i < p->i; ++i) {
      if(buzzc_is_open(p->toks.data[i].type)) ++outer;
      else if(buzzc_is_close(p->toks.data[i].type) && outer > 0) --outer;
   }
   /* Brackets opened while skipping */
   uint32_t inner = 0;
   while(1) {
      buzzc_token_t* t = buzzc_peek(p);
      if(t->type == BUZZC_TOK_EOF) return;
      if(inner == 0) {
         if(t->nl_before) return;
         switch(t->type) {
            case BUZZC_TOK_VAR: case BUZZC_TOK_FUNCTION: case BUZZC_TOK_IF:
            case BUZZC_TOK_WHILE: case BUZZC_TOK_FOR: case BUZZC_TOK_RETURN:
            case BUZZC_TOK_INCLUDE:
               return;
            default:
               break;
         }
         if(outer == 0) {
            /* This '}' closes the block around the statement */
            if(t->type == BUZZC_TOK_RBRACE) return;
            if(t->type == BUZZC_TOK_SEMICOLON) {
               buzzc_advance(p);
               return;
            }
         }
      }
      if(buzzc_is_open(t->type)) ++inner;
      else if(buzzc_is_close(t->type)) {
         if(inner > 0) --inner;
         else if(outer > 0) --outer;
      }
      buzzc_advance(p);
   }
}

/*
 * Parses a statement; after a syntax error, skips to the next one and returns NULL.
 */
static buzzc_node_t buzzc_parse_statement_safe(buzzc_parser_t p) {
   jmp_buf jb;
   jmp_buf* saved = p->recover;
   uint32_t depth = p->depth;
   uint32_t start = p->i;
   buzzc_node_t s = NULL;
   p->recover = &jb;
   if(setjmp(jb) == 0) {
      s = buzzc_parse_statement(p);
   }
   else {
      p->depth = depth;
      /* Always move on, or the same error would come again */
      if(p->i == start) buzzc_advance(p);
      buzzc_sync(p, start);
   }
   p->recover = saved;
   return s;
}

/*
 * The body of if, while and for: a block, or a single statement that acts as a block.
 */
static buzzc_node_t buzzc_parse_body(buzzc_parser_t p) {
   if(buzzc_check(p, BUZZC_TOK_LBRACE)) return buzzc_parse_block(p);
   buzzc_node_t b = buzzc_node_new(p, BUZZC_N_BLOCK, buzzc_peek(p)->pos);
   buzzc_node_t s = buzzc_parse_statement(p);
   if(s) {
      b->list = (buzzc_node_t*)buzzc_alloc(p->c, sizeof(buzzc_node_t));
      b->list[0] = s;
      b->nlist = 1;
      b->endpos = s->endpos;
   }
   buzzc_node_depth(p, b);
   return b;
}

/*
 * { statements }
 */
static buzzc_node_t buzzc_parse_block(buzzc_parser_t p) {
   buzzc_token_t* open = buzzc_expect(p, BUZZC_TOK_LBRACE, NULL);
   buzzc_node_t b = buzzc_node_new(p, BUZZC_N_BLOCK, open->pos);
   buzzc_nodes_t stmts = { NULL, 0, 0 };
   buzzc_enter(p);
   while(!buzzc_check(p, BUZZC_TOK_RBRACE) && !buzzc_check(p, BUZZC_TOK_EOF)) {
      buzzc_node_t s = buzzc_parse_statement_safe(p);
      if(s) buzzc_list_push(p, &stmts, s);
   }
   buzzc_leave(p);
   if(buzzc_check(p, BUZZC_TOK_EOF))
      buzzc_syntax_error(p, open->pos, "this '{' has no matching '}'");
   b->endpos = buzzc_advance(p)->pos;
   buzzc_node_takelist(b, &stmts);
   buzzc_node_depth(p, b);
   return b;
}

/*
 * An assignment or a function call; used as a statement and in for(...).
 */
static buzzc_node_t buzzc_parse_simple(buzzc_parser_t p) {
   buzzc_node_t e = buzzc_parse_expr(p, BUZZC_BP_NONE);
   buzzc_token_t* t = buzzc_peek(p);
   if(t->type == BUZZC_TOK_ASSIGN) {
      if(e->kind != BUZZC_N_NAME && e->kind != BUZZC_N_MEMBER && e->kind != BUZZC_N_INDEX)
         buzzc_syntax_error(p, t->pos,
                            "the left side of '=' must be a variable, 't.key' or 't[key]'");
      buzzc_advance(p);
      buzzc_node_t n = buzzc_node_new(p, BUZZC_N_ASSIGN, t->pos);
      n->a = e;
      n->b = buzzc_parse_expr(p, BUZZC_BP_NONE);
      if(e->kind == BUZZC_N_NAME || e->kind == BUZZC_N_MEMBER)
         buzzc_name_function(n->b, e->str, e->len);
      buzzc_node_depth(p, n);
      return n;
   }
   if(e->kind == BUZZC_N_CALL) {
      buzzc_node_t n = buzzc_node_new(p, BUZZC_N_CALLSTAT, e->pos);
      n->a = e;
      buzzc_node_depth(p, n);
      return n;
   }
   if(t->type == BUZZC_TOK_EOF || t->nl_before || t->type == BUZZC_TOK_SEMICOLON ||
      t->type == BUZZC_TOK_RBRACE)
      buzzc_syntax_error(p, e->pos, "this does nothing: expected a function call or an assignment");
   buzzc_syntax_error(p, t->pos, "expected a function call or an assignment, found %s",
                      buzzc_tokstr(p, t));
}

/*
 * include "file.bzz"
 */
static buzzc_node_t buzzc_parse_include(buzzc_parser_t p) {
   buzzc_token_t* kw = buzzc_advance(p);
   buzzc_token_t* fn = buzzc_expect(p, BUZZC_TOK_STRING, "after include");
   buzzc_node_t n = buzzc_node_new(p, BUZZC_N_INCLUDE, kw->pos);
   n->str = fn->text;
   n->len = fn->len;
   buzzc_t c = p->c;
   /* Look for the file: as given, then in the include path */
   char* found = NULL;
   char* abspath = realpath(fn->text, NULL);
   if(abspath) found = abspath;
   if(!found && fn->text[0] != '/') {
      /* The directories of BUZZ_INCLUDE_PATH, then those of the options */
      BUZZC_VEC(const char*) dirs = { NULL, 0, 0 };
      char* env = NULL;
      if(c->use_env && getenv("BUZZ_INCLUDE_PATH")) {
         env = buzzc_strndup(c, getenv("BUZZ_INCLUDE_PATH"), strlen(getenv("BUZZ_INCLUDE_PATH")));
         char* save = NULL;
         for(char* d = strtok_r(env, ":", &save); d; d = strtok_r(NULL, ":", &save))
            buzzc_vec_push(c, dirs, d);
      }
      for(uint32_t i = 0; i < c->incdirs.size; ++i)
         buzzc_vec_push(c, dirs, c->incdirs.data[i]);
      for(uint32_t i = 0; i < dirs.size && !found; ++i) {
         size_t dl = strlen(dirs.data[i]);
         char* path = (char*)buzzc_alloc(c, dl + fn->len + 2);
         memcpy(path, dirs.data[i], dl);
         if(dl > 0 && path[dl-1] != '/') path[dl++] = '/';
         memcpy(path + dl, fn->text, fn->len + 1);
         found = realpath(path, NULL);
      }
      buzzc_vec_free(dirs);
   }
   if(!found) {
      buzzc_error(c, fn->pos, "can't find the file '%s'", fn->text);
      return n;
   }
   /* A file is included only once */
   for(uint32_t i = 0; i < c->files.size; ++i) {
      if(strcmp(c->files.data[i].path, found) == 0) {
         free(found);
         return n;
      }
   }
   uint32_t file = buzzc_file_load(c, found);
   if(file == BUZZC_NOFILE) {
      buzzc_error(c, fn->pos, "can't read '%s': %s", found, strerror(errno));
      free(found);
      return n;
   }
   free(found);
   buzzc_node_t b = buzzc_parse_file(c, file);
   /* Parsing stopped in the included file: stop here too */
   if(c->stop) longjmp(*p->fatal, 1);
   n->list = b->list;
   n->nlist = b->nlist;
   n->depth = b->depth;
   return n;
}

static buzzc_node_t buzzc_parse_statement(buzzc_parser_t p) {
   buzzc_token_t* t = buzzc_peek(p);
   buzzc_node_t n = NULL;
   buzzc_enter(p);
   switch(t->type) {
      case BUZZC_TOK_SEMICOLON:
         buzzc_advance(p);
         break;
      case BUZZC_TOK_VAR: {
         buzzc_advance(p);
         buzzc_token_t* name = buzzc_expect_name(p, "after var");
         n = buzzc_node_new(p, BUZZC_N_VAR, name->pos);
         n->str = name->text;
         n->len = name->len;
         if(buzzc_accept(p, BUZZC_TOK_ASSIGN)) {
            n->a = buzzc_parse_expr(p, BUZZC_BP_NONE);
            buzzc_name_function(n->a, n->str, n->len);
         }
         buzzc_node_depth(p, n);
         break;
      }
      case BUZZC_TOK_FUNCTION: {
         if(p->toks.data[p->i + 1].type != BUZZC_TOK_ID) {
            /* A function expression, as in function(x) { ... }(3) */
            n = buzzc_parse_simple(p);
            break;
         }
         buzzc_advance(p);
         buzzc_token_t* name = buzzc_advance(p);
         n = buzzc_node_new(p, BUZZC_N_FUNDEF, name->pos);
         n->str = name->text;
         n->len = name->len;
         n->a = buzzc_parse_function_rest(p, t->pos, 1);
         n->a->str = name->text;
         n->a->len = name->len;
         n->endpos = n->a->endpos;
         buzzc_node_depth(p, n);
         break;
      }
      case BUZZC_TOK_IF: {
         buzzc_advance(p);
         n = buzzc_node_new(p, BUZZC_N_IF, t->pos);
         buzzc_expect(p, BUZZC_TOK_LPAREN, "after if");
         n->a = buzzc_parse_expr(p, BUZZC_BP_NONE);
         buzzc_expect(p, BUZZC_TOK_RPAREN, "after the condition");
         n->b = buzzc_parse_body(p);
         n->endpos = n->b->endpos;
         if(buzzc_accept(p, BUZZC_TOK_ELSE)) {
            n->c = buzzc_parse_body(p);
            n->endpos = n->c->endpos;
         }
         buzzc_node_depth(p, n);
         break;
      }
      case BUZZC_TOK_WHILE: {
         buzzc_advance(p);
         n = buzzc_node_new(p, BUZZC_N_WHILE, t->pos);
         buzzc_expect(p, BUZZC_TOK_LPAREN, "after while");
         n->a = buzzc_parse_expr(p, BUZZC_BP_NONE);
         buzzc_expect(p, BUZZC_TOK_RPAREN, "after the condition");
         n->b = buzzc_parse_body(p);
         n->endpos = n->b->endpos;
         buzzc_node_depth(p, n);
         break;
      }
      case BUZZC_TOK_FOR: {
         buzzc_advance(p);
         n = buzzc_node_new(p, BUZZC_N_FOR, t->pos);
         buzzc_expect(p, BUZZC_TOK_LPAREN, "after for");
         n->a = buzzc_parse_simple(p);
         buzzc_expect(p, BUZZC_TOK_COMMA, "after the first part of for");
         n->b = buzzc_parse_expr(p, BUZZC_BP_NONE);
         buzzc_expect(p, BUZZC_TOK_COMMA, "after the condition of for");
         n->c = buzzc_parse_simple(p);
         buzzc_expect(p, BUZZC_TOK_RPAREN, "after the last part of for");
         n->d = buzzc_parse_body(p);
         n->endpos = n->d->endpos;
         buzzc_node_depth(p, n);
         break;
      }
      case BUZZC_TOK_RETURN: {
         buzzc_advance(p);
         n = buzzc_node_new(p, BUZZC_N_RETURN, t->pos);
         /* A newline after return ends it */
         buzzc_token_t* next = buzzc_peek(p);
         if(!next->nl_before && buzzc_starts_expr(next->type)) {
            n->a = buzzc_parse_expr(p, BUZZC_BP_NONE);
            buzzc_node_depth(p, n);
         }
         break;
      }
      case BUZZC_TOK_INCLUDE:
         n = buzzc_parse_include(p);
         break;
      case BUZZC_TOK_RBRACE:
         /* Only at the top level: blocks stop at their '}' */
         buzzc_advance(p);
         buzzc_error(p->c, t->pos, "this '}' has no matching '{'");
         break;
      case BUZZC_TOK_LBRACE:
         buzzc_syntax_error(p, t->pos,
                            "a block must follow if, else, while, for or a function");
      case BUZZC_TOK_ELSE:
         buzzc_syntax_error(p, t->pos, "this 'else' has no matching 'if'");
      default:
         n = buzzc_parse_simple(p);
         break;
   }
   buzzc_leave(p);
   return n;
}

/****************************************/
/****************************************/

/*
 * Parses the statements of a file, until its end or until parsing must stop.
 */
static void buzzc_parse_statements(buzzc_parser_t p, buzzc_node_t b, buzzc_nodes_t* stmts) {
   jmp_buf jb;
   p->fatal = &jb;
   if(setjmp(jb) != 0) return;
   while(!buzzc_check(p, BUZZC_TOK_EOF)) {
      buzzc_node_t s = buzzc_parse_statement_safe(p);
      if(s) {
         buzzc_list_push(p, stmts, s);
         if(s->depth + 1 > b->depth) b->depth = s->depth + 1;
      }
   }
}

/*
 * Parses a whole file into a block.
 */
static buzzc_node_t buzzc_parse_file(buzzc_t c, uint32_t file) {
   struct buzzc_parser_s p;
   memset(&p, 0, sizeof(p));
   p.c = c;
   p.file = file;
   buzzc_pos_t start = { file, 1, 1 };
   buzzc_node_t b = (buzzc_node_t)buzzc_alloc(c, sizeof(struct buzzc_node_s));
   b->kind = BUZZC_N_BLOCK;
   b->pos = start;
   b->depth = 1;
   if(!buzzc_lex(c, file, &p.toks)) {
      buzzc_vec_free(p.toks);
      b->endpos = start;
      return b;
   }
   buzzc_nodes_t stmts = { NULL, 0, 0 };
   buzzc_parse_statements(&p, b, &stmts);
   b->endpos = p.toks.data[p.toks.size - 1].pos;
   buzzc_node_takelist(b, &stmts);
   buzzc_vec_free(p.toks);
   return b;
}

buzzc_node_t buzzc_parse(buzzc_t c, uint32_t file) {
   return buzzc_parse_file(c, file);
}
