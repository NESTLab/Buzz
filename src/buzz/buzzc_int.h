#ifndef BUZZC_INT_H
#define BUZZC_INT_H

/**
 * @file buzzc_int.h
 * @brief Definitions shared by the parts of libbuzzc. Not installed.
 */

#include "buzzc.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>

/****************************************/
/****************************************/

/** Errors after which the compiler stops reporting */
#define BUZZC_MAX_ERRORS 20

/** Deepest nesting of expressions and statements */
#define BUZZC_MAX_DEPTH 1000

/** File index of a position that is not in any file */
#define BUZZC_NOFILE UINT32_MAX

/****************************************/
/****************************************/

/**
 * Growable array. Declare with BUZZC_VEC(type) name; zero-initialized it is empty.
 */
#define BUZZC_VEC(T) struct { T* data; uint32_t size; uint32_t cap; }

#define buzzc_vec_push(C, V, X)                                         \
   do {                                                                 \
      if((V).size == (V).cap)                                           \
         buzzc_vec_grow((C), (void**)&(V).data, &(V).cap, sizeof(*(V).data)); \
      (V).data[(V).size++] = (X);                                       \
   } while(0)

#define buzzc_vec_free(V) do { free((V).data); (V).data = NULL; (V).size = (V).cap = 0; } while(0)

/**
 * Same, with memory from the arena: for arrays that live as long as the syntax tree.
 * Never pass them to buzzc_vec_free().
 */
#define buzzc_avec_push(C, V, X)                                        \
   do {                                                                 \
      if((V).size == (V).cap)                                           \
         buzzc_avec_grow((C), (void**)&(V).data, (V).size, &(V).cap, sizeof(*(V).data)); \
      (V).data[(V).size++] = (X);                                       \
   } while(0)

/****************************************/
/****************************************/

/**
 * A position in a source file.
 */
struct buzzc_pos_s {
   uint32_t file; /**< Index in the list of files, or BUZZC_NOFILE */
   uint32_t line; /**< From 1 */
   uint32_t col;  /**< From 1, in bytes */
};
typedef struct buzzc_pos_s buzzc_pos_t;

extern const buzzc_pos_t buzzc_nopos;

/**
 * A source file.
 */
struct buzzc_file_s {
   char* path;  /**< Absolute path, or the name of a script compiled from memory */
   char* text;  /**< Contents, ending with '\0' */
   size_t len;  /**< Length of the contents, without the '\0' */
};

/****************************************/
/****************************************/

/**
 * Tokens.
 */
typedef enum {
   BUZZC_TOK_EOF = 0,
   /** Values */
   BUZZC_TOK_ID,
   BUZZC_TOK_INT,
   BUZZC_TOK_FLOAT,
   BUZZC_TOK_STRING,
   /** Reserved words, from BUZZC_TOK_VAR to BUZZC_TOK_INCLUDE */
   BUZZC_TOK_VAR,
   BUZZC_TOK_NIL,
   BUZZC_TOK_IF,
   BUZZC_TOK_ELSE,
   BUZZC_TOK_FUNCTION,
   BUZZC_TOK_RETURN,
   BUZZC_TOK_FOR,
   BUZZC_TOK_WHILE,
   BUZZC_TOK_AND,
   BUZZC_TOK_OR,
   BUZZC_TOK_NOT,
   BUZZC_TOK_INCLUDE,
   /** Punctuation */
   BUZZC_TOK_LPAREN,
   BUZZC_TOK_RPAREN,
   BUZZC_TOK_LBRACE,
   BUZZC_TOK_RBRACE,
   BUZZC_TOK_LBRACKET,
   BUZZC_TOK_RBRACKET,
   BUZZC_TOK_COMMA,
   BUZZC_TOK_SEMICOLON,
   BUZZC_TOK_DOT,
   BUZZC_TOK_ASSIGN,
   /** Operators */
   BUZZC_TOK_PLUS,
   BUZZC_TOK_MINUS,
   BUZZC_TOK_STAR,
   BUZZC_TOK_SLASH,
   BUZZC_TOK_PERCENT,
   BUZZC_TOK_CARET,
   BUZZC_TOK_AMP,
   BUZZC_TOK_PIPE,
   BUZZC_TOK_BANG,
   BUZZC_TOK_SHL,
   BUZZC_TOK_SHR,
   BUZZC_TOK_EQ,
   BUZZC_TOK_NEQ,
   BUZZC_TOK_LT,
   BUZZC_TOK_LTE,
   BUZZC_TOK_GT,
   BUZZC_TOK_GTE,
   BUZZC_TOK_COUNT
} buzzc_tok_e;

/** How each token type is called in messages */
extern const char* buzzc_tok_desc[BUZZC_TOK_COUNT];

#define buzzc_tok_isreserved(T) ((T) >= BUZZC_TOK_VAR && (T) <= BUZZC_TOK_INCLUDE)

struct buzzc_token_s {
   buzzc_tok_e type;
   /** 1 if a newline comes between this token and the previous one */
   uint8_t nl_before;
   buzzc_pos_t pos;
   /** Strings: the value, escapes replaced. Other tokens: the text in the source. */
   const char* text;
   uint32_t len;
};
typedef struct buzzc_token_s buzzc_token_t;

typedef BUZZC_VEC(buzzc_token_t) buzzc_tokens_t;

/****************************************/
/****************************************/

/**
 * The abstract syntax tree.
 */
typedef enum {
   /** Expressions */
   BUZZC_N_NIL = 0,  /**<                                                  */
   BUZZC_N_INT,      /**< str: digits                                      */
   BUZZC_N_FLOAT,    /**< str: digits with a point                         */
   BUZZC_N_STRING,   /**< str: value                                       */
   BUZZC_N_NAME,     /**< str: name                                        */
   BUZZC_N_UNARY,    /**< op, a: operand                                   */
   BUZZC_N_BINARY,   /**< op, a, b: operands                               */
   BUZZC_N_AND,      /**< a, b: operands                                   */
   BUZZC_N_OR,       /**< a, b: operands                                   */
   BUZZC_N_MEMBER,   /**< a: table, str: key; pos is that of the key       */
   BUZZC_N_INDEX,    /**< a: table, b: key; pos is that of [               */
   BUZZC_N_CALL,     /**< a: function, list: arguments; pos is that of a   */
   BUZZC_N_TABLE,    /**< list: key, value, key, value...                  */
   BUZZC_N_FUNCTION, /**< list: parameters (names), a: body, str: name     */
   /** Statements */
   BUZZC_N_VAR,      /**< str: name, a: value or NULL                      */
   BUZZC_N_FUNDEF,   /**< str: name, a: function                           */
   BUZZC_N_IF,       /**< a: condition, b: then, c: else or NULL           */
   BUZZC_N_WHILE,    /**< a: condition, b: body                            */
   BUZZC_N_FOR,      /**< a: start, b: condition, c: next, d: body         */
   BUZZC_N_RETURN,   /**< a: value or NULL                                 */
   BUZZC_N_ASSIGN,   /**< a: target, b: value; pos is that of =            */
   BUZZC_N_CALLSTAT, /**< a: call, whose value is dropped                  */
   BUZZC_N_BLOCK,    /**< list: statements; endpos: closing brace          */
   BUZZC_N_INCLUDE   /**< list: statements of the file, str: file name     */
} buzzc_node_e;

struct buzzc_sym_s;
struct buzzc_fun_s;
struct buzzc_scope_s;

struct buzzc_node_s {
   buzzc_node_e kind;
   /** Operator token, for unary and binary operations */
   buzzc_tok_e op;
   /** Nesting depth of the subtree */
   uint32_t depth;
   buzzc_pos_t pos;
   buzzc_pos_t endpos;
   struct buzzc_node_s* a;
   struct buzzc_node_s* b;
   struct buzzc_node_s* c;
   struct buzzc_node_s* d;
   struct buzzc_node_s** list;
   uint32_t nlist;
   const char* str;
   uint32_t len;
   /** Set by the resolver */
   struct buzzc_sym_s* sym;     /**< Names and declarations: the local variable, NULL for a global */
   struct buzzc_fun_s* fun;     /**< Functions */
   struct buzzc_scope_s* scope; /**< Blocks */
};
typedef struct buzzc_node_s* buzzc_node_t;

/****************************************/
/****************************************/

/*
 * Results of the resolver.
 */

/** A local variable */
struct buzzc_sym_s {
   const char* name;
   uint32_t len;
   /** Position in the activation record */
   uint32_t slot;
   /** The function that declares it */
   struct buzzc_fun_s* fun;
   /** 1 if assigned after its declaration */
   uint8_t assigned;
   /** 1 if a nested function uses it */
   uint8_t captured;
   buzzc_pos_t pos;
   /** Code generation: label where it comes into existence, and where it stops */
   uint32_t lab_from;
   uint32_t lab_to;
};
typedef struct buzzc_sym_s* buzzc_sym_t;

/** A block that may declare local variables */
struct buzzc_scope_s {
   struct buzzc_scope_s* parent;
   struct buzzc_fun_s* fun;
   BUZZC_VEC(buzzc_sym_t) syms;
};
typedef struct buzzc_scope_s* buzzc_scope_t;

/** A function */
struct buzzc_fun_s {
   buzzc_node_t node;
   /** The enclosing function, NULL if the function is defined in the global scope */
   struct buzzc_fun_s* parent;
   /** Slots copied from the parent when the closure is made */
   uint32_t base;
   /** Slots in use during resolution */
   uint32_t nslots;
   /** Variables of enclosing functions that are visible inside */
   BUZZC_VEC(buzzc_sym_t) inherited;
   /** Variables of enclosing functions that the function uses */
   BUZZC_VEC(buzzc_sym_t) captures;
   /** Local variables, parameters included */
   BUZZC_VEC(buzzc_sym_t) locals;
   /** Code generation */
   uint32_t lab_entry;
   uint32_t lab_end;
};
typedef struct buzzc_fun_s* buzzc_fun_t;

/****************************************/
/****************************************/

/*
 * Code generation.
 */

/** Pseudo-opcode that places a label */
#define BUZZC_OP_LABEL 255

typedef enum {
   BUZZC_ARG_NONE = 0,
   BUZZC_ARG_INT,
   BUZZC_ARG_FLOAT,
   BUZZC_ARG_LABEL
} buzzc_arg_e;

struct buzzc_instr_s {
   uint8_t op;
   uint8_t argkind;
   union {
      int32_t i;
      float f;
      uint32_t label;
   } arg;
   buzzc_pos_t pos;
};

/** Debug record for a function */
struct buzzc_dbgfun_s {
   const char* name;
   uint32_t lab_entry;
   uint32_t lab_end;
};

/** Debug record for a variable */
struct buzzc_dbglocal_s {
   const char* name;
   uint32_t slot;
   uint32_t lab_from;
   uint32_t lab_to;
};

/****************************************/
/****************************************/

/*
 * Compiler state.
 */

struct buzzc_arena_s;

struct buzzc_strent_s {
   const char* str;
   uint32_t len;
   uint32_t id;
};

struct buzzc_s {
   /**
    * Options
    */
   BUZZC_VEC(char*) incdirs;
   int use_env;
   BUZZC_VEC(char*) prestrings;
   /*
    * State of the current compilation
    */
   /** Memory released at the start of the next compilation */
   struct buzzc_arena_s* arena;
   /** Where to go when memory runs out */
   jmp_buf* oom;
   /** Source files, the first one is the script */
   BUZZC_VEC(struct buzzc_file_s) files;
   /** Messages */
   BUZZC_VEC(struct buzzc_diag_s) diags;
   uint32_t nerrors;
   /** Set when parsing must stop: too many errors, or a script nested too deeply */
   int stop;
   /** Hash table of strings (open addressing) and list by id */
   struct buzzc_strent_s* strtab;
   uint32_t strtab_cap;
   BUZZC_VEC(struct buzzc_strent_s) strings;
   /** Code */
   BUZZC_VEC(struct buzzc_instr_s) code;
   uint32_t nlabels;
   BUZZC_VEC(struct buzzc_dbgfun_s) dbgfuns;
   BUZZC_VEC(struct buzzc_dbglocal_s) dbglocals;
   /**
    * Results
    */
   int ok;
   uint8_t* bcode;
   uint32_t bcode_size;
   buzzdebug_t dbg;
};

/****************************************/
/****************************************/

/**
 * Memory. All allocations of a compilation are released together.
 */
extern void* buzzc_alloc(buzzc_t c, size_t size);
extern char* buzzc_strndup(buzzc_t c, const char* s, size_t len);
extern void* buzzc_xrealloc(buzzc_t c, void* p, size_t size);
extern void buzzc_vec_grow(buzzc_t c, void** data, uint32_t* cap, size_t elsize);
extern void buzzc_avec_grow(buzzc_t c, void** data, uint32_t size, uint32_t* cap, size_t elsize);
extern void buzzc_arena_free(struct buzzc_arena_s** a);

/**
 * Messages. Errors past BUZZC_MAX_ERRORS are counted, but not stored.
 */
extern void buzzc_diag(buzzc_t c, buzzc_severity_e sev, buzzc_pos_t pos, const char* fmt, ...)
#ifdef __GNUC__
   __attribute__((format(printf, 4, 5)))
#endif
   ;
#define buzzc_error(C, POS, ...) buzzc_diag((C), BUZZC_ERROR, (POS), __VA_ARGS__)

/**
 * Files.
 * Loads a file; returns its index, or BUZZC_NOFILE if it can't be read (errno is set).
 */
extern uint32_t buzzc_file_load(buzzc_t c, const char* path);
extern uint32_t buzzc_file_add(buzzc_t c, const char* name, const char* text, size_t len);

/**
 * Strings of the bytecode. Returns the id of the string, adding it if needed.
 */
extern uint32_t buzzc_string_id(buzzc_t c, const char* str, uint32_t len);

/*
 * The parts of the compiler. Each returns 1 on success, 0 if it reported errors.
 */

/** Splits a file into tokens */
extern int buzzc_lex(buzzc_t c, uint32_t file, buzzc_tokens_t* toks);

/** Parses a file into a block of statements. Never returns NULL. */
extern buzzc_node_t buzzc_parse(buzzc_t c, uint32_t file);

/** Finds what each name refers to, and checks the rules that need scopes */
extern int buzzc_resolve(buzzc_t c, buzzc_node_t script);

/** Generates code for the resolved script */
extern int buzzc_generate(buzzc_t c, buzzc_node_t script);

/** Turns the generated code into bytecode and debug information */
extern int buzzc_assemble(buzzc_t c);

/** Writes the generated code as assembly */
extern int buzzc_asm_write(buzzc_t c, FILE* f);


#endif
