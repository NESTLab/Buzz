/*
 * bzzsim: a small deterministic multi-robot simulator for Buzz scripts.
 *
 * It exists to test what bzzrun cannot: neighbors, broadcasts, virtual
 * stigmergy and swarms, with message loss, delay, reordering and robot
 * failures. Robots are points that see and hear each other within a range.
 *
 * It only uses the public C API, in the same way ROSBuzz, BuzzKH4 and the
 * ARGoS controller do, so it also works as a test of that API.
 *
 * Each step, every robot: gets its neighbors and messages, runs step(),
 * sends one packet. A packet sent at step t arrives at step t+1 or later.
 *
 * Functions available to the scripts, besides the standard ones:
 *   log(...)      print a line, prefixed with the robot id
 *   goto(x, y)    move by (x,y) cm in the robot frame, up to the max speed
 *   trace(value)  record a number in the trace file (see --trace)
 * Table "sim" holds the ground truth: x, y, step, robots. It is meant for
 * checking results, not for use in behaviors.
 * init() and step() are optional. If the script defines check(), it is called
 * once at the end.
 */

#include <buzz/buzzvm.h>
#include <buzz/buzzdebug.h>

#include <getopt.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/****************************************/
/****************************************/

struct packet_s {
   uint32_t from;
   uint32_t arrival;
   uint32_t size;
   uint8_t* data;
   struct packet_s* next;
};
typedef struct packet_s* packet_t;

struct robot_s {
   buzzvm_t vm;
   int      alive;
   double   x, y, theta;  /* pose in the world */
   double   vx, vy;       /* displacement per step, in the robot frame */
   float    trace;
   packet_t inbox;
};
typedef struct robot_s* robot_t;

static struct {
   uint32_t    robots;
   uint32_t    steps;
   double      range;
   double      spacing;
   double      speed;
   double      loss;
   uint32_t    delay;
   uint32_t    bandwidth;
   uint64_t    seed;
   const char* layout;
   const char* trace;
   int         aligned;
   int         stats;
} cfg = { 10, 100, 150.0, 100.0, 5.0, 0.0, 0, 500, 1, "grid", NULL, 0, 0 };

#define MAX_KILLS 256
static struct { uint32_t robot, step; } kills[MAX_KILLS];
static int num_kills = 0;

static robot_t     robots;
static buzzdebug_t dbg;
static uint64_t    rngstate;
static int         failed = 0;
static uint64_t    stat_packets, stat_bytes, stat_oversize;
static uint32_t    stat_maxqueue;

/****************************************/
/****************************************/

/* splitmix64: the simulator must not share a generator with the robots */
static double rnd() {
   uint64_t z = (rngstate += 0x9E3779B97F4A7C15ULL);
   z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
   z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
   return ((z ^ (z >> 31)) >> 11) / 9007199254740992.0;
}

/****************************************/
/****************************************/

static int hook_log(buzzvm_t vm) {
   fprintf(stdout, "[%u] ", vm->robot);
   for(int i = 1; i < buzzdarray_size(vm->lsyms->syms); ++i) {
      buzzvm_lload(vm, i);
      buzzobj_t o = buzzvm_stack_at(vm, 1);
      buzzvm_pop(vm);
      switch(o->o.type) {
         case BUZZTYPE_NIL:      fprintf(stdout, "[nil]"); break;
         case BUZZTYPE_INT:      fprintf(stdout, "%d", o->i.value); break;
         case BUZZTYPE_FLOAT:    fprintf(stdout, "%f", o->f.value); break;
         case BUZZTYPE_STRING:   fprintf(stdout, "%s", o->s.value.str); break;
         case BUZZTYPE_TABLE:
            fprintf(stdout, "[table with %d elems]", (int)buzzdict_size(o->t.value));
            break;
         case BUZZTYPE_CLOSURE:  fprintf(stdout, "[closure]"); break;
         case BUZZTYPE_USERDATA: fprintf(stdout, "[userdata]"); break;
         default: break;
      }
   }
   fprintf(stdout, "\n");
   fflush(stdout);
   return buzzvm_ret0(vm);
}

/* Returns a numeric argument as a float; nan when the type is wrong */
static double arg_number(buzzvm_t vm, int i) {
   buzzvm_lload(vm, i);
   buzzobj_t o = buzzvm_stack_at(vm, 1);
   buzzvm_pop(vm);
   if(o->o.type == BUZZTYPE_INT)   return o->i.value;
   if(o->o.type == BUZZTYPE_FLOAT) return o->f.value;
   buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "argument %d must be a number", i);
   return NAN;
}

static int hook_goto(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 2);
   robot_t r = robots + vm->robot;
   double x = arg_number(vm, 1);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   double y = arg_number(vm, 2);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   double len = sqrt(x * x + y * y);
   if(len > cfg.speed) { x *= cfg.speed / len; y *= cfg.speed / len; }
   if(!isfinite(x) || !isfinite(y)) {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "goto(): not a finite vector");
      return vm->state;
   }
   r->vx = x;
   r->vy = y;
   return buzzvm_ret0(vm);
}

static int hook_trace(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 1);
   robots[vm->robot].trace = arg_number(vm, 1);
   if(vm->state != BUZZVM_STATE_READY) return vm->state;
   return buzzvm_ret0(vm);
}

static void hook_register(buzzvm_t vm, const char* name, buzzvm_funp f) {
   buzzvm_pushs(vm, buzzvm_string_register(vm, name, 1));
   buzzvm_pushcc(vm, buzzvm_function_register(vm, f));
   buzzvm_gstore(vm);
}

/****************************************/
/****************************************/

static void table_putf(buzzvm_t vm, buzzobj_t t, const char* k, double v) {
   buzzvm_push(vm, t);
   buzzvm_pushs(vm, buzzvm_string_register(vm, k, 1));
   buzzvm_pushf(vm, v);
   buzzvm_tput(vm);
}

static void table_puti(buzzvm_t vm, buzzobj_t t, const char* k, int32_t v) {
   buzzvm_push(vm, t);
   buzzvm_pushs(vm, buzzvm_string_register(vm, k, 1));
   buzzvm_pushi(vm, v);
   buzzvm_tput(vm);
}

static void update_truth(robot_t r, uint32_t step) {
   buzzvm_t vm = r->vm;
   buzzvm_pushs(vm, buzzvm_string_register(vm, "sim", 1));
   buzzvm_pusht(vm);
   buzzobj_t t = buzzvm_stack_at(vm, 1);
   table_putf(vm, t, "x", r->x);
   table_putf(vm, t, "y", r->y);
   table_puti(vm, t, "step", step);
   table_puti(vm, t, "robots", cfg.robots);
   buzzvm_gstore(vm);
}

/****************************************/
/****************************************/

static void report_error(robot_t r) {
   buzzvm_t vm = r->vm;
   const buzzdebug_entry_t* e =
      dbg ? buzzdebug_info_get_fromoffset(dbg, &vm->oldpc) : NULL;
   if(e)
      fprintf(stdout, "[%u] ERROR %s:%llu:%llu: %s\n", vm->robot,
              (*e)->fname,
              (unsigned long long)(*e)->line,
              (unsigned long long)(*e)->col,
              vm->errormsg ? vm->errormsg : "(no message)");
   else
      fprintf(stdout, "[%u] ERROR %s\n", vm->robot,
              vm->errormsg ? vm->errormsg : "(no message)");
   fflush(stdout);
   r->alive = 0;
   failed = 1;
}

/* Calls a global function of the script, if it exists */
static void call(robot_t r, const char* name) {
   buzzvm_t vm = r->vm;
   if(!r->alive) return;
   /* The VM is "done" after the global part of the script */
   if(vm->state == BUZZVM_STATE_DONE) vm->state = BUZZVM_STATE_READY;
   buzzvm_pushs(vm, buzzvm_string_register(vm, name, 1));
   buzzvm_gload(vm);
   int type = buzzvm_stack_at(vm, 1)->o.type;
   buzzvm_pop(vm);
   if(type == BUZZTYPE_NIL) return;
   if(buzzvm_function_call(vm, name, 0) != BUZZVM_STATE_READY) {
      report_error(r);
      return;
   }
   buzzvm_pop(vm);
}

static void robot_init(uint32_t id, const uint8_t* bcode, uint32_t size) {
   robot_t r = robots + id;
   r->alive = 1;
   /* Place the robot */
   uint32_t side = ceil(sqrt(cfg.robots));
   if(strcmp(cfg.layout, "line") == 0) {
      r->x = id * cfg.spacing;
      r->y = 0;
   }
   else if(strcmp(cfg.layout, "random") == 0) {
      r->x = rnd() * side * cfg.spacing;
      r->y = rnd() * side * cfg.spacing;
   }
   else {
      r->x = (id % side) * cfg.spacing;
      r->y = (id / side) * cfg.spacing;
   }
   r->theta = cfg.aligned ? 0.0 : (rnd() * 2.0 - 1.0) * M_PI;
   /* Start the script */
   buzzvm_t vm = r->vm = buzzvm_new(id);
   if(buzzvm_set_bcode(vm, bcode, size) != BUZZVM_STATE_READY) {
      report_error(r);
      return;
   }
   hook_register(vm, "log",   hook_log);
   hook_register(vm, "goto",  hook_goto);
   hook_register(vm, "trace", hook_trace);
   update_truth(r, 0);
   /*
    * Make math.rng repeatable: math.rng.setseed(...)
    * This uses buzzvm_callc() because buzzvm_closure_call() on a native
    * closure also executes the next bytecode instruction (fixed in M3).
    */
   buzzvm_pushnil(vm);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "math", 1));
   buzzvm_gload(vm);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "rng", 1));
   buzzvm_tget(vm);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "setseed", 1));
   buzzvm_tget(vm);
   buzzvm_pushi(vm, (int32_t)(cfg.seed * 7919 + id * 104729 + 1));
   buzzvm_pushi(vm, 1);
   buzzvm_callc(vm);
   buzzvm_pop(vm);
   /* Global part of the script, then init() */
   if(buzzvm_execute_script(vm) != BUZZVM_STATE_DONE) {
      report_error(r);
      return;
   }
   call(r, "init");
}

/****************************************/
/****************************************/

static void inbox_clear(robot_t r) {
   while(r->inbox) {
      packet_t p = r->inbox;
      r->inbox = p->next;
      free(p->data);
      free(p);
   }
}

static void receive(robot_t r, uint32_t step) {
   buzzvm_t vm = r->vm;
   uint8_t* seen = (uint8_t*)calloc(cfg.robots, 1);
   buzzneighbors_reset(vm);
   packet_t* prev = &r->inbox;
   while(*prev) {
      packet_t p = *prev;
      if(p->arrival > step) { prev = &p->next; continue; }
      /* As on real robots, hearing a packet is what makes a neighbor */
      if(!seen[p->from]) {
         seen[p->from] = 1;
         robot_t s = robots + p->from;
         double dx = s->x - r->x, dy = s->y - r->y;
         buzzneighbors_add(vm, p->from, sqrt(dx * dx + dy * dy),
                           remainder(atan2(dy, dx) - r->theta, 2.0 * M_PI), 0.0);
      }
      uint32_t pos = 0;
      while(pos < p->size) {
         uint16_t len;
         memcpy(&len, p->data + pos, sizeof(len));
         pos += sizeof(len);
         buzzinmsg_queue_append(vm, p->from,
                                buzzmsg_payload_frombuffer(p->data + pos, len));
         pos += len;
      }
      *prev = p->next;
      free(p->data);
      free(p);
   }
   free(seen);
   buzzvm_process_inmsgs(vm);
   if(vm->state != BUZZVM_STATE_READY) report_error(r);
}

static void transmit(uint32_t id, uint32_t step) {
   robot_t r = robots + id;
   buzzvm_t vm = r->vm;
   uint8_t* data = (uint8_t*)malloc(cfg.bandwidth);
   uint32_t size = 0;
   buzzvm_process_outmsgs(vm);
   if(buzzoutmsg_queue_size(vm) > stat_maxqueue)
      stat_maxqueue = buzzoutmsg_queue_size(vm);
   while(!buzzoutmsg_queue_isempty(vm)) {
      buzzmsg_payload_t m = buzzoutmsg_queue_first(vm);
      uint16_t len = buzzmsg_payload_size(m);
      if(len + sizeof(len) > cfg.bandwidth) ++stat_oversize;
      else {
         if(size + len + sizeof(len) > cfg.bandwidth) {
            buzzmsg_payload_destroy(&m);
            break;
         }
         memcpy(data + size, &len, sizeof(len));
         memcpy(data + size + sizeof(len), m->data, len);
         size += len + sizeof(len);
      }
      buzzoutmsg_queue_next(vm);
      buzzmsg_payload_destroy(&m);
   }
   ++stat_packets;
   stat_bytes += size;
   /* Broadcast to the robots in range */
   for(uint32_t i = 0; i < cfg.robots; ++i) {
      robot_t d = robots + i;
      if(i == id || !d->alive) continue;
      if(hypot(d->x - r->x, d->y - r->y) > cfg.range) continue;
      if(cfg.loss > 0.0 && rnd() < cfg.loss) continue;
      packet_t p = (packet_t)malloc(sizeof(struct packet_s));
      p->from    = id;
      p->arrival = step + 1 + (cfg.delay ? (uint32_t)(rnd() * (cfg.delay + 1)) : 0);
      p->size    = size;
      p->data    = (uint8_t*)malloc(size ? size : 1);
      p->next    = NULL;
      memcpy(p->data, data, size);
      packet_t* tail = &d->inbox;
      while(*tail) tail = &(*tail)->next;
      *tail = p;
   }
   free(data);
}

/****************************************/
/****************************************/

static void usage(const char* name) {
   fprintf(stderr,
           "Usage: %s [options] script.bo script.bdb\n"
           "  -n, --robots N        number of robots (%u)\n"
           "  -s, --steps N         control steps (%u)\n"
           "  -r, --range CM        communication range (%.0f)\n"
           "  -p, --spacing CM      distance between robots at the start (%.0f)\n"
           "  -v, --speed CM        max distance per step (%.0f)\n"
           "  -l, --loss P          probability of losing a packet (%.1f)\n"
           "  -d, --delay N         max extra steps before a packet arrives (%u)\n"
           "  -b, --bandwidth N     bytes per robot per step (%u)\n"
           "  -y, --layout L        grid, line or random (%s)\n"
           "  -a, --aligned         all robots start facing the same way\n"
           "  -k, --kill ROBOT@STEP stop a robot; can be repeated\n"
           "  -e, --seed N          random seed (%llu)\n"
           "  -t, --trace FILE      write step,robot,x,y,value to a CSV file\n"
           "  -S, --stats           print communication statistics to stderr\n",
           name, cfg.robots, cfg.steps, cfg.range, cfg.spacing, cfg.speed,
           cfg.loss, cfg.delay, cfg.bandwidth, cfg.layout,
           (unsigned long long)cfg.seed);
   exit(2);
}

static uint8_t* read_file(const char* name, uint32_t* size) {
   FILE* f = fopen(name, "rb");
   if(!f) { perror(name); exit(2); }
   fseek(f, 0, SEEK_END);
   *size = ftell(f);
   rewind(f);
   uint8_t* buf = (uint8_t*)malloc(*size ? *size : 1);
   if(fread(buf, 1, *size, f) < *size) { perror(name); exit(2); }
   fclose(f);
   return buf;
}

int main(int argc, char** argv) {
   static struct option opts[] = {
      { "robots",    required_argument, NULL, 'n' },
      { "steps",     required_argument, NULL, 's' },
      { "range",     required_argument, NULL, 'r' },
      { "spacing",   required_argument, NULL, 'p' },
      { "speed",     required_argument, NULL, 'v' },
      { "loss",      required_argument, NULL, 'l' },
      { "delay",     required_argument, NULL, 'd' },
      { "bandwidth", required_argument, NULL, 'b' },
      { "layout",    required_argument, NULL, 'y' },
      { "aligned",   no_argument,       NULL, 'a' },
      { "kill",      required_argument, NULL, 'k' },
      { "seed",      required_argument, NULL, 'e' },
      { "trace",     required_argument, NULL, 't' },
      { "stats",     no_argument,       NULL, 'S' },
      { NULL, 0, NULL, 0 }
   };
   int c;
   while((c = getopt_long(argc, argv, "n:s:r:p:v:l:d:b:y:ak:e:t:Sh", opts, NULL)) != -1) {
      switch(c) {
         case 'n': cfg.robots    = strtoul(optarg, NULL, 10);  break;
         case 's': cfg.steps     = strtoul(optarg, NULL, 10);  break;
         case 'r': cfg.range     = strtod(optarg, NULL);       break;
         case 'p': cfg.spacing   = strtod(optarg, NULL);       break;
         case 'v': cfg.speed     = strtod(optarg, NULL);       break;
         case 'l': cfg.loss      = strtod(optarg, NULL);       break;
         case 'd': cfg.delay     = strtoul(optarg, NULL, 10);  break;
         case 'b': cfg.bandwidth = strtoul(optarg, NULL, 10);  break;
         case 'y': cfg.layout    = optarg;                     break;
         case 'a': cfg.aligned   = 1;                          break;
         case 'e': cfg.seed      = strtoull(optarg, NULL, 10); break;
         case 't': cfg.trace     = optarg;                     break;
         case 'S': cfg.stats     = 1;                          break;
         case 'k':
            if(num_kills == MAX_KILLS ||
               sscanf(optarg, "%u@%u", &kills[num_kills].robot, &kills[num_kills].step) != 2)
               usage(argv[0]);
            ++num_kills;
            break;
         default: usage(argv[0]);
      }
   }
   if(argc - optind != 2 || cfg.robots < 1 || cfg.robots > UINT16_MAX) usage(argv[0]);
   uint32_t bsize;
   uint8_t* bcode = read_file(argv[optind], &bsize);
   dbg = buzzdebug_new();
   if(!buzzdebug_fromfile(dbg, argv[optind + 1])) {
      perror(argv[optind + 1]);
      return 2;
   }
   FILE* trace = NULL;
   if(cfg.trace) {
      trace = fopen(cfg.trace, "w");
      if(!trace) { perror(cfg.trace); return 2; }
      fprintf(trace, "step,robot,x,y,value\n");
   }
   rngstate = cfg.seed;
   robots = (robot_t)calloc(cfg.robots, sizeof(struct robot_s));
   for(uint32_t i = 0; i < cfg.robots; ++i) robot_init(i, bcode, bsize);
   /* Main loop */
   for(uint32_t step = 1; step <= cfg.steps; ++step) {
      for(int k = 0; k < num_kills; ++k)
         if(kills[k].step == step && kills[k].robot < cfg.robots)
            robots[kills[k].robot].alive = 0;
      for(uint32_t i = 0; i < cfg.robots; ++i) {
         robot_t r = robots + i;
         if(!r->alive) { inbox_clear(r); continue; }
         receive(r, step);
         if(!r->alive) continue;
         update_truth(r, step);
         call(r, "step");
         if(r->alive) transmit(i, step);
      }
      /* Everybody moves at the same time */
      for(uint32_t i = 0; i < cfg.robots; ++i) {
         robot_t r = robots + i;
         if(!r->alive) continue;
         r->x += r->vx * cos(r->theta) - r->vy * sin(r->theta);
         r->y += r->vx * sin(r->theta) + r->vy * cos(r->theta);
         if(trace) fprintf(trace, "%u,%u,%.2f,%.2f,%g\n", step, i, r->x, r->y, r->trace);
      }
   }
   for(uint32_t i = 0; i < cfg.robots; ++i) call(robots + i, "check");
   if(cfg.stats)
      fprintf(stderr,
              "%.1f bytes per robot per step, longest queue %u, oversize messages %llu\n",
              stat_packets ? (double)stat_bytes / stat_packets : 0.0,
              stat_maxqueue, (unsigned long long)stat_oversize);
   /* Cleanup */
   for(uint32_t i = 0; i < cfg.robots; ++i) {
      inbox_clear(robots + i);
      if(robots[i].vm) buzzvm_destroy(&robots[i].vm);
   }
   buzzdebug_destroy(&dbg);
   free(robots);
   free(bcode);
   if(trace) fclose(trace);
   return failed;
}
