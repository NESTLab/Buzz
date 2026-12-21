#include "buzzc_int.h"
#include <ctype.h>
#include <string.h>

/****************************************/
/****************************************/

const char* buzzc_tok_desc[BUZZC_TOK_COUNT] = {
   "end of file",
   "a name", "an integer", "a number", "a string",
   "'var'", "'nil'", "'if'", "'else'", "'function'", "'return'", "'for'", "'while'",
   "'and'", "'or'", "'not'", "'include'",
   "'true'", "'false'", "'break'", "'continue'", "'import'",
   "'('", "')'", "'{'", "'}'", "'['", "']'", "','", "';'", "'.'", "'='",
   "'+='", "'-='", "'*='", "'/='", "'%='", "'?'", "':'", "'...'",
   "'+'", "'-'", "'*'", "'/'", "'%'", "'^'", "'&'", "'|'", "'!'", "'<<'", "'>>'",
   "'=='", "'!='", "'<'", "'<='", "'>'", "'>='", "'?\?'"
};

static const struct {
   const char* word;
   buzzc_tok_e type;
} buzzc_reserved[] = {
   { "var",      BUZZC_TOK_VAR      },
   { "nil",      BUZZC_TOK_NIL      },
   { "if",       BUZZC_TOK_IF       },
   { "else",     BUZZC_TOK_ELSE     },
   { "function", BUZZC_TOK_FUNCTION },
   { "return",   BUZZC_TOK_RETURN   },
   { "for",      BUZZC_TOK_FOR      },
   { "while",    BUZZC_TOK_WHILE    },
   { "and",      BUZZC_TOK_AND      },
   { "or",       BUZZC_TOK_OR       },
   { "not",      BUZZC_TOK_NOT      },
   { "include",  BUZZC_TOK_INCLUDE  },
   { "true",     BUZZC_TOK_TRUE     },
   { "false",    BUZZC_TOK_FALSE    },
   { "break",    BUZZC_TOK_BREAK    },
   { "continue", BUZZC_TOK_CONTINUE },
   { "import",   BUZZC_TOK_IMPORT   },
   { NULL,       BUZZC_TOK_EOF      }
};

/****************************************/
/****************************************/

struct buzzc_lexer_s {
   buzzc_t c;
   uint32_t file;
   const char* s;    /* Start of the text */
   const char* p;    /* Next character */
   const char* end;  /* End of the text */
   const char* bol;  /* Beginning of the current line */
   uint32_t line;
   int nl;           /* A newline was seen since the last token */
   int ok;
};

static buzzc_pos_t buzzc_lex_pos(struct buzzc_lexer_s* l, const char* at) {
   buzzc_pos_t pos = { l->file, l->line, (uint32_t)(at - l->bol) + 1 };
   return pos;
}

static void buzzc_lex_newline(struct buzzc_lexer_s* l, const char* nlchar) {
   ++l->line;
   l->bol = nlchar + 1;
}

static int buzzc_isidstart(char ch) {
   return isalpha((unsigned char)ch) || ch == '_';
}

static int buzzc_isid(char ch) {
   return isalnum((unsigned char)ch) || ch == '_';
}

static int buzzc_hexval(char ch) {
   if(ch >= '0' && ch <= '9') return ch - '0';
   if(ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
   if(ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
   return -1;
}

/*
 * Reads a string; l->p is on the opening quote.
 * Escapes: \n, \t, \xNN. Any other character after a backslash stands for itself.
 * Returns 1 on success, 0 after an error in a complete string, -1 if the string never ends.
 */
static int buzzc_lex_string(struct buzzc_lexer_s* l, buzzc_token_t* tok) {
   char quote = *l->p;
   const char* start = l->p;
   buzzc_pos_t pos = buzzc_lex_pos(l, start);
   /* The value is never longer than the source */
   const char* q = l->p + 1;
   while(q < l->end && *q != quote) {
      if(*q == '\\' && q + 1 < l->end) ++q;
      ++q;
   }
   if(q >= l->end) {
      buzzc_error(l->c, pos, "this string has no closing %c", quote);
      return -1;
   }
   char* val = (char*)buzzc_alloc(l->c, (size_t)(q - start));
   uint32_t len = 0;
   int ok = 1;
   for(++l->p; *l->p != quote; ++l->p) {
      char ch = *l->p;
      if(ch == '\0') {
         buzzc_error(l->c, buzzc_lex_pos(l, l->p), "a string can't contain a zero byte");
         return -1;
      }
      if(ch == '\n') buzzc_lex_newline(l, l->p);
      if(ch == '\\') {
         const char* esc = l->p;
         ++l->p;
         ch = *l->p;
         if(ch == 'n') ch = '\n';
         else if(ch == 't') ch = '\t';
         else if(ch == 'x') {
            int hi = l->p + 1 < q ? buzzc_hexval(l->p[1]) : -1;
            int lo = hi >= 0 && l->p + 2 < q ? buzzc_hexval(l->p[2]) : -1;
            if(lo < 0) {
               buzzc_error(l->c, buzzc_lex_pos(l, esc), "'\\x' must be followed by two hexadecimal digits");
               ok = 0;
               continue;
            }
            l->p += 2;
            ch = (char)(hi * 16 + lo);
            if(ch == '\0') {
               buzzc_error(l->c, buzzc_lex_pos(l, esc), "a string can't contain a zero byte");
               ok = 0;
               continue;
            }
         }
         else if(ch == '\n') buzzc_lex_newline(l, l->p);
         else if(ch == '\0') {
            buzzc_error(l->c, buzzc_lex_pos(l, l->p), "a string can't contain a zero byte");
            return -1;
         }
      }
      val[len++] = ch;
   }
   ++l->p;
   val[len] = 0;
   tok->type = BUZZC_TOK_STRING;
   tok->pos = pos;
   tok->text = val;
   tok->len = len;
   return ok;
}

/*
 * Reads a number: digits with an optional decimal point and exponent, or 0x and hexadecimal
 * digits. Whether the value fits is checked later, as -2147483648 is fine.
 */
static int buzzc_lex_number(struct buzzc_lexer_s* l, buzzc_token_t* tok) {
   const char* start = l->p;
   tok->pos = buzzc_lex_pos(l, start);
   tok->type = BUZZC_TOK_INT;
   if(l->p[0] == '0' && l->p + 1 < l->end && (l->p[1] == 'x' || l->p[1] == 'X') &&
      l->p + 2 < l->end && buzzc_hexval(l->p[2]) >= 0) {
      l->p += 2;
      while(l->p < l->end && buzzc_hexval(*l->p) >= 0) ++l->p;
   }
   else {
      while(l->p < l->end && isdigit((unsigned char)*l->p)) ++l->p;
      if(l->p < l->end && *l->p == '.') {
         tok->type = BUZZC_TOK_FLOAT;
         ++l->p;
         while(l->p < l->end && isdigit((unsigned char)*l->p)) ++l->p;
      }
      /* Exponent: e5, e+5, e-5 */
      if(l->p < l->end && (*l->p == 'e' || *l->p == 'E')) {
         const char* e = l->p + 1;
         if(e < l->end && (*e == '+' || *e == '-')) ++e;
         if(e < l->end && isdigit((unsigned char)*e)) {
            tok->type = BUZZC_TOK_FLOAT;
            l->p = e;
            while(l->p < l->end && isdigit((unsigned char)*l->p)) ++l->p;
         }
      }
   }
   tok->text = start;
   tok->len = (uint32_t)(l->p - start);
   if(l->p < l->end && (*l->p == '.' || buzzc_isid(*l->p))) {
      /* Like 1.2.3, 12abc or 0x */
      const char* e = l->p;
      while(e < l->end && (*e == '.' || buzzc_isid(*e))) ++e;
      buzzc_error(l->c, tok->pos, "'%.*s' is not a number", (int)(e - start), start);
      l->p = e;
      return 0;
   }
   return 1;
}

/*
 * Reads an operator or a punctuation mark.
 */
static int buzzc_lex_symbol(struct buzzc_lexer_s* l, buzzc_token_t* tok) {
   const char* start = l->p;
   char ch = *l->p;
   char next = l->p + 1 < l->end ? l->p[1] : 0;
   int len = 1;
   buzzc_tok_e type;
   switch(ch) {
      case '(': type = BUZZC_TOK_LPAREN;    break;
      case ')': type = BUZZC_TOK_RPAREN;    break;
      case '{': type = BUZZC_TOK_LBRACE;    break;
      case '}': type = BUZZC_TOK_RBRACE;    break;
      case '[': type = BUZZC_TOK_LBRACKET;  break;
      case ']': type = BUZZC_TOK_RBRACKET;  break;
      case ',': type = BUZZC_TOK_COMMA;     break;
      case ';': type = BUZZC_TOK_SEMICOLON; break;
      case '.':
         if(next == '.' && l->p + 2 < l->end && l->p[2] == '.') { type = BUZZC_TOK_ELLIPSIS; len = 3; }
         else type = BUZZC_TOK_DOT;
         break;
      case ':': type = BUZZC_TOK_COLON;     break;
      case '?':
         if(next == '?') { type = BUZZC_TOK_QQ; len = 2; }
         else type = BUZZC_TOK_QUESTION;
         break;
      case '+':
         if(next == '=') { type = BUZZC_TOK_ADD_ASSIGN; len = 2; }
         else type = BUZZC_TOK_PLUS;
         break;
      case '-':
         if(next == '=') { type = BUZZC_TOK_SUB_ASSIGN; len = 2; }
         else type = BUZZC_TOK_MINUS;
         break;
      case '*':
         if(next == '=') { type = BUZZC_TOK_MUL_ASSIGN; len = 2; }
         else type = BUZZC_TOK_STAR;
         break;
      case '/':
         if(next == '=') { type = BUZZC_TOK_DIV_ASSIGN; len = 2; }
         else type = BUZZC_TOK_SLASH;
         break;
      case '%':
         if(next == '=') { type = BUZZC_TOK_MOD_ASSIGN; len = 2; }
         else type = BUZZC_TOK_PERCENT;
         break;
      case '^': type = BUZZC_TOK_CARET;     break;
      case '&': type = BUZZC_TOK_AMP;       break;
      case '|': type = BUZZC_TOK_PIPE;      break;
      case '=':
         if(next == '=') { type = BUZZC_TOK_EQ; len = 2; }
         else type = BUZZC_TOK_ASSIGN;
         break;
      case '!':
         if(next == '=') { type = BUZZC_TOK_NEQ; len = 2; }
         else type = BUZZC_TOK_BANG;
         break;
      case '<':
         if(next == '=') { type = BUZZC_TOK_LTE; len = 2; }
         else if(next == '<') { type = BUZZC_TOK_SHL; len = 2; }
         else type = BUZZC_TOK_LT;
         break;
      case '>':
         if(next == '=') { type = BUZZC_TOK_GTE; len = 2; }
         else if(next == '>') { type = BUZZC_TOK_SHR; len = 2; }
         else type = BUZZC_TOK_GT;
         break;
      default:
         if(isprint((unsigned char)ch))
            buzzc_error(l->c, buzzc_lex_pos(l, start), "unexpected character '%c'", ch);
         else
            buzzc_error(l->c, buzzc_lex_pos(l, start), "unexpected byte 0x%02x", (unsigned char)ch);
         ++l->p;
         return 0;
   }
   tok->type = type;
   tok->pos = buzzc_lex_pos(l, start);
   tok->text = start;
   tok->len = (uint32_t)len;
   l->p += len;
   return 1;
}

/****************************************/
/****************************************/

int buzzc_lex(buzzc_t c, uint32_t file, buzzc_tokens_t* toks) {
   struct buzzc_file_s* sf = &c->files.data[file];
   struct buzzc_lexer_s l = {
      .c = c, .file = file,
      .s = sf->text, .p = sf->text, .end = sf->text + sf->len, .bol = sf->text,
      .line = 1, .nl = 1, .ok = 1
   };
   while(1) {
      /* Skip spaces, newlines and comments */
      while(l.p < l.end) {
         char ch = *l.p;
         if(ch == '\n') { buzzc_lex_newline(&l, l.p); l.nl = 1; ++l.p; }
         else if(ch == ' ' || ch == '\t' || ch == '\r' || ch == '\f' || ch == '\v') ++l.p;
         else if(ch == '#') { while(l.p < l.end && *l.p != '\n') ++l.p; }
         else break;
      }
      buzzc_token_t tok;
      memset(&tok, 0, sizeof(tok));
      tok.nl_before = (uint8_t)l.nl;
      if(l.p >= l.end) {
         tok.type = BUZZC_TOK_EOF;
         tok.pos = buzzc_lex_pos(&l, l.p);
         tok.text = "";
         buzzc_vec_push(c, *toks, tok);
         return l.ok;
      }
      int ok;
      if(buzzc_isidstart(*l.p)) {
         /* A name or a reserved word */
         const char* start = l.p;
         while(l.p < l.end && buzzc_isid(*l.p)) ++l.p;
         tok.type = BUZZC_TOK_ID;
         tok.pos = buzzc_lex_pos(&l, start);
         tok.text = start;
         tok.len = (uint32_t)(l.p - start);
         for(int i = 0; buzzc_reserved[i].word; ++i) {
            if(strlen(buzzc_reserved[i].word) == tok.len &&
               memcmp(buzzc_reserved[i].word, start, tok.len) == 0) {
               /* Buzz 1 has fewer reserved words */
               if(c->std == 1 && buzzc_reserved[i].type >= BUZZC_TOK_TRUE) break;
               tok.type = buzzc_reserved[i].type;
               break;
            }
         }
         ok = 1;
      }
      else if(isdigit((unsigned char)*l.p))
         ok = buzzc_lex_number(&l, &tok);
      else if(*l.p == '"' || *l.p == '\'') {
         ok = buzzc_lex_string(&l, &tok);
         if(ok < 0) {
            /* The rest of the file is inside the string */
            l.ok = 0;
            l.p = l.end;
            continue;
         }
      }
      else
         ok = buzzc_lex_symbol(&l, &tok);
      if(ok) {
         buzzc_vec_push(c, *toks, tok);
         l.nl = 0;
      }
      else l.ok = 0;
   }
}
