#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "buzzc_int.h"
#include <buzz/config.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/*
 * Global names: what the script assigns and reads, what the VM and the robots provide, and the
 * warnings that need the whole script (section 4.3 of the plan, D24):
 *
 * - a global variable assigned only inside functions, which is usually a missing 'var';
 * - a name that nothing defines, or that only some of the robots have;
 * - a call with the wrong number of arguments, to a function of the script or of a robot.
 *
 * Robot descriptions (.bzi) are parsed with the parser of scripts: 'var name' and
 * 'function name(params)' without body. A function in a table is written 'function a.b(x)'.
 */

/****************************************/
/****************************************/

/*
 * What every script gets, in the format of a robot description: the names of the VM, and
 * log(), which every host gives. 'mat' exists only when Buzz is built with GSL.
 */
static const char buzzc_builtin_desc[] =
   "var id\n"
   /* log comes from the host, but every host has it */
   "function log(values...)\n"
   "function type(x)\n"
   "function int(x)\n"
   "function float(x)\n"
   "function isnil(x)\n"
   "function isint(x)\n"
   "function isfloat(x)\n"
   "function isstring(x)\n"
   "function istable(x)\n"
   "function isclosure(x)\n"
   "function isuserdata(x)\n"
   "function clone(t)\n"
   "function size(t)\n"
   "function foreach(t, f)\n"
   "function map(t, f)\n"
   "function reduce(t, f, accumulator)\n"
   "function filter(t, f)\n"
   "var math\n"
   "var math.pi\n"
   "function math.abs(x)\n"
   "function math.floor(x)\n"
   "function math.ceil(x)\n"
   "function math.round(x)\n"
   "function math.log(x)\n"
   "function math.log2(x)\n"
   "function math.log10(x)\n"
   "function math.exp(x)\n"
   "function math.sqrt(x)\n"
   "function math.sin(x)\n"
   "function math.cos(x)\n"
   "function math.tan(x)\n"
   "function math.asin(x)\n"
   "function math.acos(x)\n"
   "function math.atan(y, x)\n"
   "function math.min(a, b)\n"
   "function math.max(a, b)\n"
   "var math.rng\n"
   "function math.rng.setseed(seed)\n"
   "function math.rng.uniform(a = nil, b = nil)\n"
   "function math.rng.gaussian(stddev = nil, mean = nil)\n"
   "function math.rng.exponential(mean)\n"
   "var string\n"
   "function string.length(s)\n"
   "function string.sub(s, from, to = nil)\n"
   "function string.concat(a, b, more...)\n"
   "function string.tostring(x)\n"
   "function string.toint(s)\n"
   "function string.tofloat(s)\n"
   "var io\n"
   "var io.errno\n"
   "var io.error_message\n"
   "function io.fopen(name, mode)\n"
   "function io.fclose(f)\n"
   "function io.fsize(f)\n"
   "function io.fforeach(f, fun)\n"
   "function io.fwrite(f, value, more...)\n"
   "var neighbors\n"
   "function neighbors.broadcast(topic, value)\n"
   "function neighbors.listen(topic, f)\n"
   "function neighbors.ignore(topic)\n"
   "function neighbors.get(id)\n"
   "function neighbors.foreach(f)\n"
   "function neighbors.map(f)\n"
   "function neighbors.reduce(f, accumulator)\n"
   "function neighbors.filter(f)\n"
   "function neighbors.kin()\n"
   "function neighbors.nonkin()\n"
   "function neighbors.count()\n"
   "var swarm\n"
   "function swarm.create(id)\n"
   "function swarm.id(level = nil)\n"
   "function swarm.intersection(id, a, b)\n"
   "function swarm.union(id, a, b)\n"
   "function swarm.difference(id, a, b)\n"
   "var stigmergy\n"
   "function stigmergy.create(id)\n"
   "var mat\n"
   "function mat.new(rows, cols)\n"
   "function mat.zero(rows, cols)\n"
   "function mat.all(rows, cols, value)\n"
   "function mat.eye(n)\n"
   "function mat.rows(m)\n"
   "function mat.cols(m)\n"
   "function mat.get(m, row, col)\n"
   "function mat.set(m, row, col, value)\n"
   "function mat.add(a, b)\n"
   "function mat.sub(a, b)\n"
   "function mat.scale(m, k)\n"
   "function mat.mul(a, b)\n"
   "function mat.t(m)\n"
   "function mat.inv(m)\n"
   "function mat.chol(m)\n";

const char* buzzc_builtin_names(void) {
   return buzzc_builtin_desc;
}

/** At most this many robot descriptions: they are a bit mask */
#define BUZZC_MAX_ROBOTS 32

/****************************************/
/****************************************/

/* How a description says a function is called */
struct buzzc_sig_s {
   uint32_t min;
   uint32_t max;   /* UINT32_MAX with rest... */
   int builtin;    /* 1 for the VM */
   uint32_t robots; /* the robots that have this signature */
   struct buzzc_sig_s* next;
};

/* A global name, or a dotted name of a description such as math.sqrt */
struct buzzc_global_s {
   const char* name;
   uint32_t len;
   /* Assignments by the script */
   uint32_t nassign;
   uint8_t top;               /* assigned or declared outside functions */
   buzzc_node_t infun;        /* first assignment inside a function */
   buzzc_node_t fn;           /* the function, if 'function name()' is the only assignment */
   /* Reads by the script */
   buzzc_node_t read;         /* first read */
   buzzc_node_t unguarded;    /* first read without a test against nil */
   /* Provided by the VM or the robots */
   uint8_t builtin;
   uint32_t robots;           /* bit mask */
   struct buzzc_sig_s* sigs;
};

struct buzzc_robots_s {
   /* Hash table of the names, with open addressing, and the names in order */
   struct buzzc_global_s** tab;
   uint32_t cap;
   BUZZC_VEC(struct buzzc_global_s*) order;
   /* Calls to check */
   BUZZC_VEC(buzzc_node_t) calls;
   /* Robot names, for messages */
   const char* names[BUZZC_MAX_ROBOTS];
   uint32_t count;
};

/****************************************/
/****************************************/

static uint32_t buzzc_hash(const char* s, uint32_t len) {
   uint32_t h = 2166136261u;
   for(uint32_t i = 0; i < len; ++i) {
      h ^= (unsigned char)s[i];
      h *= 16777619u;
   }
   return h;
}

static struct buzzc_robots_s* buzzc_robots(buzzc_t c) {
   if(!c->robots) c->robots = (struct buzzc_robots_s*)buzzc_alloc(c, sizeof(struct buzzc_robots_s));
   return c->robots;
}

/*
 * Finds a name, adding it if 'add' is 1.
 */
static struct buzzc_global_s* buzzc_global(buzzc_t c, const char* name, uint32_t len, int add) {
   struct buzzc_robots_s* rb = buzzc_robots(c);
   if(rb->cap == 0 && !add) return NULL;
   if(add && rb->order.size * 2 >= rb->cap) {
      uint32_t ncap = rb->cap ? rb->cap * 2 : 256;
      struct buzzc_global_s** nt =
         (struct buzzc_global_s**)buzzc_alloc(c, ncap * sizeof(struct buzzc_global_s*));
      for(uint32_t i = 0; i < rb->order.size; ++i) {
         struct buzzc_global_s* g = rb->order.data[i];
         uint32_t h = buzzc_hash(g->name, g->len) & (ncap - 1);
         while(nt[h]) h = (h + 1) & (ncap - 1);
         nt[h] = g;
      }
      rb->tab = nt;
      rb->cap = ncap;
   }
   {
      uint32_t h = buzzc_hash(name, len) & (rb->cap - 1);
      while(rb->tab[h]) {
         if(rb->tab[h]->len == len && memcmp(rb->tab[h]->name, name, len) == 0) return rb->tab[h];
         h = (h + 1) & (rb->cap - 1);
      }
      if(!add) return NULL;
      struct buzzc_global_s* g = (struct buzzc_global_s*)buzzc_alloc(c, sizeof(struct buzzc_global_s));
      g->name = name;
      g->len = len;
      rb->tab[h] = g;
      buzzc_avec_push(c, rb->order, g);
      return g;
   }
}

/****************************************/
/****************************************/

/*
 * Reads the statements of a description. 'robot' is -1 for the VM.
 */
static void buzzc_robot_add(buzzc_t c, buzzc_node_t* stats, uint32_t n, int robot) {
   for(uint32_t i = 0; i < n; ++i) {
      buzzc_node_t s = stats[i];
      if(s->kind == BUZZC_N_INCLUDE) {
         buzzc_robot_add(c, s->list, s->nlist, robot);
         continue;
      }
      /* The table that holds a dotted name is provided too */
      const char* dot = memchr(s->str, '.', s->len);
      uint32_t rootlen = dot ? (uint32_t)(dot - s->str) : s->len;
      struct buzzc_global_s* root = buzzc_global(c, s->str, rootlen, 1);
      if(robot < 0) root->builtin = 1;
      else root->robots |= 1u << robot;
      if(s->kind != BUZZC_N_FUNDEF) continue;
      /* The signature of the function */
      struct buzzc_global_s* g = buzzc_global(c, s->str, s->len, 1);
      buzzc_node_t fn = s->a;
      uint32_t min = 0, max = fn->nlist;
      for(uint32_t j = 0; j < fn->nlist; ++j) {
         if(fn->list[j]->op == BUZZC_TOK_ELLIPSIS) max = UINT32_MAX;
         else if(!fn->list[j]->a) min = j + 1;
      }
      /* Robots with the same signature share it */
      struct buzzc_sig_s* sig = g->sigs;
      while(sig && (sig->builtin || robot < 0 || sig->min != min || sig->max != max)) sig = sig->next;
      if(!sig) {
         sig = (struct buzzc_sig_s*)buzzc_alloc(c, sizeof(struct buzzc_sig_s));
         sig->min = min;
         sig->max = max;
         sig->builtin = (robot < 0);
         sig->next = g->sigs;
         g->sigs = sig;
      }
      if(robot >= 0) sig->robots |= 1u << robot;
   }
}

/*
 * Finds a robot description: as given, then with .bzi, in the include path, and in the
 * directory where Buzz installs them.
 */
static char* buzzc_robot_find(buzzc_t c, const char* name) {
   char* found = realpath(name, NULL);
   if(found || name[0] == '/') return found;
   BUZZC_VEC(const char*) dirs = { NULL, 0, 0 };
   if(c->use_env && getenv("BUZZ_INCLUDE_PATH")) {
      char* env = buzzc_strndup(c, getenv("BUZZ_INCLUDE_PATH"), strlen(getenv("BUZZ_INCLUDE_PATH")));
      char* save = NULL;
      for(char* d = strtok_r(env, ":", &save); d; d = strtok_r(NULL, ":", &save))
         buzzc_vec_push(c, dirs, d);
   }
   for(uint32_t i = 0; i < c->incdirs.size; ++i)
      buzzc_vec_push(c, dirs, c->incdirs.data[i]);
   buzzc_vec_push(c, dirs, BUZZ_ROBOT_DIR);
   size_t nl = strlen(name);
   for(uint32_t i = 0; i < dirs.size && !found; ++i) {
      size_t dl = strlen(dirs.data[i]);
      char* path = (char*)buzzc_alloc(c, dl + nl + 6);
      memcpy(path, dirs.data[i], dl);
      if(dl > 0 && path[dl-1] != '/') path[dl++] = '/';
      memcpy(path + dl, name, nl + 1);
      found = realpath(path, NULL);
      if(!found) {
         memcpy(path + dl + nl, ".bzi", 5);
         found = realpath(path, NULL);
      }
   }
   buzzc_vec_free(dirs);
   return found;
}

void buzzc_robots_load(buzzc_t c) {
   struct buzzc_robots_s* rb = buzzc_robots(c);
   uint32_t file = buzzc_file_add(c, "<built-in>", buzzc_builtin_desc, sizeof(buzzc_builtin_desc) - 1);
   c->unit = file;
   buzzc_node_t b = buzzc_parse_robot(c, file);
   buzzc_robot_add(c, b->list, b->nlist, -1);
   if(c->robotfiles.size > BUZZC_MAX_ROBOTS) {
      buzzc_error(c, buzzc_nopos, "at most %d robot descriptions can be given", BUZZC_MAX_ROBOTS);
      return;
   }
   for(uint32_t i = 0; i < c->robotfiles.size; ++i) {
      const char* name = c->robotfiles.data[i];
      char* path = buzzc_robot_find(c, name);
      if(!path) {
         buzzc_error(c, buzzc_nopos, "can't find the robot description '%s'", name);
         continue;
      }
      file = buzzc_file_load(c, path);
      if(file == BUZZC_NOFILE) {
         buzzc_error(c, buzzc_nopos, "can't read '%s': %s", path, strerror(errno));
         free(path);
         continue;
      }
      free(path);
      /* The robot is called by its file name, without directory and extension */
      const char* fpath = c->files.data[file].path;
      const char* base = strrchr(fpath, '/');
      base = base ? base + 1 : fpath;
      const char* ext = strrchr(base, '.');
      rb->names[rb->count] = buzzc_strndup(c, base, ext ? (size_t)(ext - base) : strlen(base));
      c->unit = file;
      b = buzzc_parse_robot(c, file);
      buzzc_robot_add(c, b->list, b->nlist, (int)rb->count);
      ++rb->count;
   }
}

/****************************************/
/****************************************/

void buzzc_global_assign(buzzc_t c, buzzc_node_t n, int in_function, buzzc_node_t fn) {
   struct buzzc_global_s* g = buzzc_global(c, n->str, n->len, 1);
   ++g->nassign;
   if(in_function) { if(!g->infun) g->infun = n; }
   else g->top = 1;
   g->fn = (g->nassign == 1) ? fn : NULL;
}

void buzzc_global_read(buzzc_t c, buzzc_node_t n, int guarded) {
   struct buzzc_global_s* g = buzzc_global(c, n->str, n->len, 1);
   if(!g->read) g->read = n;
   if(!guarded && !g->unguarded) g->unguarded = n;
}

void buzzc_global_call(buzzc_t c, buzzc_node_t call) {
   struct buzzc_robots_s* rb = buzzc_robots(c);
   buzzc_avec_push(c, rb->calls, call);
}

/****************************************/
/****************************************/

/*
 * "the robot", "footbot", "footbot and eyebot", "footbot, eyebot and spiri".
 */
static const char* buzzc_robot_list(buzzc_t c, uint32_t mask) {
   struct buzzc_robots_s* rb = c->robots;
   char buf[512];
   size_t len = 0;
   uint32_t n = 0, total = 0;
   for(uint32_t i = 0; i < rb->count; ++i) if(mask & (1u << i)) ++total;
   for(uint32_t i = 0; i < rb->count && len < sizeof(buf) - 64; ++i) {
      if(!(mask & (1u << i))) continue;
      ++n;
      if(n > 1) len += (size_t)snprintf(buf + len, sizeof(buf) - len, n == total ? " and " : ", ");
      len += (size_t)snprintf(buf + len, sizeof(buf) - len, "%s", rb->names[i]);
   }
   return buzzc_strndup(c, buf, len);
}

static const char* buzzc_count_desc(buzzc_t c, uint32_t min, uint32_t max) {
   char buf[64];
   if(max == UINT32_MAX)
      snprintf(buf, sizeof(buf), "at least %u argument%s", min, min == 1 ? "" : "s");
   else if(min == max)
      snprintf(buf, sizeof(buf), "%u argument%s", min, min == 1 ? "" : "s");
   else
      snprintf(buf, sizeof(buf), "%u to %u arguments", min, max);
   return buzzc_strndup(c, buf, strlen(buf));
}

/*
 * The name of a called function: a global name, or a dotted name rooted at a global name that the
 * script never assigns. Returns NULL for anything else.
 */
static const char* buzzc_callee_name(buzzc_t c, buzzc_node_t f, uint32_t* len) {
   char buf[256];
   size_t l = 0;
   buzzc_node_t parts[16];
   uint32_t n = 0;
   while(f->kind == BUZZC_N_MEMBER && n < 16) {
      parts[n++] = f;
      f = f->a;
   }
   if(f->kind != BUZZC_N_NAME || f->sym || f->paren) return NULL;
   if(n == 0) {
      *len = f->len;
      return f->str;
   }
   struct buzzc_global_s* root = buzzc_global(c, f->str, f->len, 0);
   if(!root || root->nassign > 0 || f->len >= sizeof(buf)) return NULL;
   memcpy(buf, f->str, f->len);
   l = f->len;
   while(n > 0) {
      buzzc_node_t m = parts[--n];
      if(l + 1 + m->len >= sizeof(buf)) return NULL;
      buf[l++] = '.';
      memcpy(buf + l, m->str, m->len);
      l += m->len;
   }
   *len = (uint32_t)l;
   return buzzc_strndup(c, buf, l);
}

static void buzzc_check_call(buzzc_t c, buzzc_node_t call) {
   uint32_t len;
   const char* name = buzzc_callee_name(c, call->a, &len);
   if(!name) return;
   struct buzzc_global_s* g = buzzc_global(c, name, len, 0);
   if(!g) return;
   uint32_t nargs = call->nlist;
   if(g->fn) {
      /* A function of the script, never reassigned */
      uint32_t min = 0, max = g->fn->nlist;
      for(uint32_t j = 0; j < g->fn->nlist; ++j)
         if(!g->fn->list[j]->a) min = j + 1;
      if(nargs < min || nargs > max)
         buzzc_warning(c, call->pos, "%.*s() takes %s, but this call gives %u", (int)len, name,
                       buzzc_count_desc(c, min, max), nargs);
      return;
   }
   if(g->nassign > 0) return;
   for(struct buzzc_sig_s* s = g->sigs; s; s = s->next) {
      if(nargs >= s->min && nargs <= s->max) continue;
      if(s->builtin)
         buzzc_warning(c, call->pos, "%.*s() takes %s, but this call gives %u", (int)len, name,
                       buzzc_count_desc(c, s->min, s->max), nargs);
      else
         buzzc_warning(c, call->pos, "%.*s() takes %s on %s, but this call gives %u", (int)len, name,
                       buzzc_count_desc(c, s->min, s->max), buzzc_robot_list(c, s->robots), nargs);
      return;
   }
}

void buzzc_check_globals(buzzc_t c) {
   struct buzzc_robots_s* rb = buzzc_robots(c);
   uint32_t all = rb->count == BUZZC_MAX_ROBOTS ? UINT32_MAX : (1u << rb->count) - 1;
   /* Names that nothing defines, when no robot is described */
   BUZZC_VEC(struct buzzc_global_s*) unknown = { NULL, 0, 0 };
   for(uint32_t i = 0; i < rb->order.size; ++i) {
      struct buzzc_global_s* g = rb->order.data[i];
      int provided = g->builtin || g->robots;
      /* Assigned only inside functions: a missing 'var'? */
      if(g->infun && !g->top && !provided) {
         buzzc_node_t n = g->infun;
         if(n->pos.file != BUZZC_NOFILE && c->files.data[n->pos.file].strict)
            buzzc_error(c, n->pos, "'%.*s' is not declared: write 'var %.*s' here for a local variable, "
                        "or outside functions for a global one", (int)g->len, g->name,
                        (int)g->len, g->name);
         else
            buzzc_warning(c, n->pos, "'%.*s' is a global variable that only functions assign: write "
                          "'var %.*s' here for a local variable, or outside functions for a global one",
                          (int)g->len, g->name, (int)g->len, g->name);
      }
      /* Read, but defined by nothing */
      if(!g->read || g->nassign > 0 || g->builtin) continue;
      if(rb->count == 0) {
         buzzc_vec_push(c, unknown, g);
      }
      else if(!g->robots) {
         buzzc_warning(c, g->read->pos, "'%.*s' is not defined: the script never assigns it, and %s %s "
                       "not provide it", (int)g->len, g->name,
                       rb->count == 1 ? rb->names[0] : "the robots",
                       rb->count == 1 ? "does" : "do");
      }
      else if((g->robots & all) != all && g->unguarded) {
         buzzc_warning(c, g->unguarded->pos, "'%.*s' exists only on %s: test 'if(%.*s != nil)' before "
                       "using it", (int)g->len, g->name, buzzc_robot_list(c, g->robots),
                       (int)g->len, g->name);
      }
   }
   if(unknown.size > 0) {
      /* One note for all of them */
      size_t cap = 256, len = 0;
      for(uint32_t i = 0; i < unknown.size; ++i) cap += unknown.data[i]->len + 2;
      char* list = (char*)buzzc_alloc(c, cap);
      for(uint32_t i = 0; i < unknown.size; ++i) {
         if(i > 0) { memcpy(list + len, ", ", 2); len += 2; }
         memcpy(list + len, unknown.data[i]->name, unknown.data[i]->len);
         len += unknown.data[i]->len;
      }
      list[len] = 0;
      buzzc_note(c, buzzc_nopos, "the script uses names that it does not define, so the robot must "
                 "provide them: %s (give its description with --robot to check them)", list);
   }
   buzzc_vec_free(unknown);
   /* Numbers of arguments */
   for(uint32_t i = 0; i < rb->calls.size; ++i)
      buzzc_check_call(c, rb->calls.data[i]);
}
