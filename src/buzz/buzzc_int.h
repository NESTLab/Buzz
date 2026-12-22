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
   uint8_t strict;  /**< 1 if the file starts with 'strict' */
   uint8_t robot;   /**< 1 for a robot description (.bzi) */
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
   /** Reserved words, from BUZZC_TOK_VAR to BUZZC_TOK_IMPORT */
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
   /** Reserved since Buzz 2 (D3, D13): names with --std=1 */
   BUZZC_TOK_TRUE,
   BUZZC_TOK_FALSE,
   BUZZC_TOK_BREAK,
   BUZZC_TOK_CONTINUE,
   BUZZC_TOK_IMPORT,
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
   BUZZC_TOK_ADD_ASSIGN,
   BUZZC_TOK_SUB_ASSIGN,
   BUZZC_TOK_MUL_ASSIGN,
   BUZZC_TOK_DIV_ASSIGN,
   BUZZC_TOK_MOD_ASSIGN,
   BUZZC_TOK_QUESTION,
   BUZZC_TOK_COLON,
   BUZZC_TOK_ELLIPSIS,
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
   BUZZC_TOK_QQ,
   BUZZC_TOK_COUNT
} buzzc_tok_e;

/** How each token type is called in messages */
extern const char* buzzc_tok_desc[BUZZC_TOK_COUNT];

#define buzzc_tok_isreserved(T) ((T) >= BUZZC_TOK_VAR && (T) <= BUZZC_TOK_IMPORT)

/** 1 for '+=' and the other compound assignments */
#define buzzc_tok_iscompound(T) ((T) >= BUZZC_TOK_ADD_ASSIGN && (T) <= BUZZC_TOK_MOD_ASSIGN)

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
   BUZZC_N_INT,      /**< str: digits; op: BUZZC_TOK_TRUE or _FALSE for those words */
   BUZZC_N_FLOAT,    /**< str: digits with a point or an exponent          */
   BUZZC_N_STRING,   /**< str: value                                       */
   BUZZC_N_NAME,     /**< str: name; a: default value, for a parameter     */
   BUZZC_N_UNARY,    /**< op, a: operand                                   */
   BUZZC_N_BINARY,   /**< op, a, b: operands                               */
   BUZZC_N_AND,      /**< a, b: operands                                   */
   BUZZC_N_OR,       /**< a, b: operands                                   */
   BUZZC_N_COND,     /**< a ? b : c                                        */
   BUZZC_N_COALESCE, /**< a ?? b                                           */
   BUZZC_N_MEMBER,   /**< a: table, str: key; pos is that of the key       */
   BUZZC_N_INDEX,    /**< a: table, b: key; pos is that of [               */
   BUZZC_N_CALL,     /**< a: function, list: arguments; pos is that of a   */
   BUZZC_N_TABLE,    /**< list: key, value, key, value...                  */
   BUZZC_N_ARRAY,    /**< list: values, for the keys 0, 1, 2...            */
   BUZZC_N_FUNCTION, /**< list: parameters (names), a: body, str: name     */
   /** Statements */
   BUZZC_N_VAR,      /**< str: name, a: value or NULL                      */
   BUZZC_N_DESTRUCT, /**< op: '{' or '[', list: names, a: value            */
   BUZZC_N_FUNDEF,   /**< str: name, a: function                           */
   BUZZC_N_IF,       /**< a: condition, b: then, c: else or NULL           */
   BUZZC_N_WHILE,    /**< a: condition, b: body                            */
   BUZZC_N_FOR,      /**< a: start (may be a var), b: condition, c: next, d: body */
   BUZZC_N_BREAK,    /**< count: local variables to remove                 */
   BUZZC_N_CONTINUE, /**< count: local variables to remove                 */
   BUZZC_N_RETURN,   /**< a: value or NULL                                 */
   BUZZC_N_ASSIGN,   /**< a: target, b: value, op: 0 or the operator of += and the like; pos is that of = */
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
   /** 1 if the expression was written in parentheses */
   uint8_t paren;
   /** Set by the resolver */
   struct buzzc_sym_s* sym;     /**< Names and declarations: the local variable, NULL for a global */
   struct buzzc_fun_s* fun;     /**< Functions */
   struct buzzc_scope_s* scope; /**< Blocks, and for(var ...) in a function */
   uint32_t count;              /**< break, continue: local variables to remove */
   /** Assignments: where the table and the key are kept while they are used twice */
   struct buzzc_sym_s* tmp[2];  /**< Local slots, in a function */
   uint32_t ntmp;               /**< Temporaries in use: locals, or hidden globals outside functions */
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
   /** Its local slot in the function that declares it */
   uint32_t slot;
   /** The function that declares it */
   struct buzzc_fun_s* fun;
   /** 1 if assigned after its declaration, apart from the next step of for(var ...) */
   uint8_t assigned;
   /** 1 if assigned in the next step of the for(var ...) that declares it */
   uint8_t nextassigned;
   /** 1 if a nested function uses it */
   uint8_t captured;
   /** 1 if a function created in the next step of its for(var ...) uses it */
   uint8_t nextcaptured;
   /** 1 if its value is read somewhere */
   uint8_t read;
   /** 1 for a parameter, 2 for a temporary that the script can't name */
   uint8_t kind;
   /** 1 while its initial value is being computed; 2 if a nested function used it then */
   uint8_t initializing;
   /** 1 if closures share it through a cell (D1): see buzzc_resolve_function() */
   uint8_t cell;
   /** The scope that declares it */
   struct buzzc_scope_s* scope;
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
   /** 1 while the next step of the for(var ...) that declares the scope is resolved */
   uint8_t innext;
};
typedef struct buzzc_scope_s* buzzc_scope_t;

/** A function */
struct buzzc_fun_s {
   buzzc_node_t node;
   /** The enclosing function, NULL if the function is defined in the global scope */
   struct buzzc_fun_s* parent;
   /** --target=classic: slots copied from the parent when the closure is made */
   uint32_t base;
   /** Slots in use during resolution */
   uint32_t nslots;
   /** Most slots in use at once, then the number of local slots of the function */
   uint32_t nlocals;
   /** Position in the function table (code generation) */
   uint32_t index;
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
   /** Language version: 1 for Buzz 1 (fewer reserved words), 2 by default */
   int std;
   /** 1 to list what changes meaning from Buzz 1 to Buzz 2 */
   int migrate;
   /** 1 to report warnings (default) */
   int warnings;
   /** 1 for --target=classic: bytecode for the VM of Buzz 1 */
   int classic;
   /** Robot descriptions, as given */
   BUZZC_VEC(char*) robotfiles;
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
   /** Robot descriptions and the names they provide (buzzc_check.c) */
   struct buzzc_robots_s* robots;
   /** First file of what is being parsed: the script, or one robot description.
       A file is included once in each. */
   uint32_t unit;
   /** Hash table of strings (open addressing) and list by id */
   struct buzzc_strent_s* strtab;
   uint32_t strtab_cap;
   BUZZC_VEC(struct buzzc_strent_s) strings;
   /** Code */
   BUZZC_VEC(struct buzzc_instr_s) code;
   uint32_t nlabels;
   BUZZC_VEC(struct buzzc_dbgfun_s) dbgfuns;
   BUZZC_VEC(struct buzzc_dbglocal_s) dbglocals;
   /** The function table, in order */
   BUZZC_VEC(buzzc_fun_t) funs;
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
#define buzzc_warning(C, POS, ...)                                     \
   do { if((C)->warnings) buzzc_diag((C), BUZZC_WARNING, (POS), __VA_ARGS__); } while(0)
#define buzzc_note(C, POS, ...)                                        \
   do { if((C)->warnings) buzzc_diag((C), BUZZC_NOTE, (POS), __VA_ARGS__); } while(0)
/** A change of meaning from Buzz 1 to Buzz 2, reported with --migrate */
#define buzzc_migrate(C, POS, ...)                                     \
   do { if((C)->migrate) buzzc_diag((C), BUZZC_WARNING, (POS), __VA_ARGS__); } while(0)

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

/**
 * Value of an integer literal, decimal or 0x hexadecimal; UINT64_MAX if it is larger.
 */
extern uint64_t buzzc_int_literal(const char* s, uint32_t len);

/**
 * Value of a number literal, as a 32-bit float; infinite if it is too large.
 */
extern float buzzc_float_literal(const char* s, uint32_t len);

/**
 * 1 if an expression can be computed twice with the same result and no side effect: names,
 * constants, and keys of such tables.
 */
extern int buzzc_is_pure(buzzc_node_t n);

/*
 * Global names and robot descriptions (buzzc_check.c).
 */

/** Loads the built-in names and the robot descriptions given with buzzc_add_robot() */
extern void buzzc_robots_load(buzzc_t c);

/**
 * Records an assignment to a global name. 'n' is a name, a var or a function definition;
 * 'fn' is the function of a definition with 'function name()', NULL otherwise.
 */
extern void buzzc_global_assign(buzzc_t c, buzzc_node_t n, int in_function, buzzc_node_t fn);

/** Records that a global name is read; 'guarded' is 1 if a test against nil protects it */
extern void buzzc_global_read(buzzc_t c, buzzc_node_t n, int guarded);

/** Records a call, to check its number of arguments */
extern void buzzc_global_call(buzzc_t c, buzzc_node_t call);

/** After resolution: the warnings about global names and numbers of arguments */
extern void buzzc_check_globals(buzzc_t c);

/*
 * The parts of the compiler. Each returns 1 on success, 0 if it reported errors.
 */

/** Splits a file into tokens */
extern int buzzc_lex(buzzc_t c, uint32_t file, buzzc_tokens_t* toks);

/** Parses a file into a block of statements. Never returns NULL. */
extern buzzc_node_t buzzc_parse(buzzc_t c, uint32_t file);

/**
 * Parses a robot description into a block of 'var' and 'function' statements, whose functions
 * have no body. Never returns NULL.
 */
extern buzzc_node_t buzzc_parse_robot(buzzc_t c, uint32_t file);

/** Finds what each name refers to, and checks the rules that need scopes */
extern int buzzc_resolve(buzzc_t c, buzzc_node_t script);

/** Generates code for the resolved script */
extern int buzzc_generate(buzzc_t c, buzzc_node_t script);

/** Turns the generated code into bytecode and debug information */
extern int buzzc_assemble(buzzc_t c);

/** Writes the generated code as assembly */
extern int buzzc_asm_write(buzzc_t c, FILE* f);


#endif
