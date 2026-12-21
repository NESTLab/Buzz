/*
 * Tests the C API in the way robots use it. Each call sequence below appears in
 * ROSBuzz, BuzzKH4, the ARGoS controller, or doc/integration.md, so it must keep
 * compiling and working.
 *
 * KNOWN_BUG(milestone, condition) marks something that does not work yet. It makes
 * the test fail once the condition holds: replace it with CHECK() then.
 */

#include <buzz/buzzvm.h>
#include <buzz/buzzdebug.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(COND)                                                     \
   if(!(COND)) {                                                        \
      fprintf(stderr, "%s:%d: FAILED: %s\n", __FILE__, __LINE__, #COND); \
      ++failures;                                                       \
   }

#define KNOWN_BUG(MILESTONE, COND)                                      \
   if(COND) {                                                           \
      fprintf(stderr, "%s:%d: FIXED (was due in %s): %s\n",             \
              __FILE__, __LINE__, MILESTONE, #COND);                    \
      ++failures;                                                       \
   }                                                                    \
   else fprintf(stderr, "known bug (%s): %s\n", MILESTONE, #COND);

/****************************************/
/****************************************/

/* A hook with an argument and a return value */
static int hook_twice(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   buzzvm_type_assert(vm, 1, BUZZTYPE_INT);
   int32_t v = buzzvm_stack_at(vm, 1)->i.value;
   buzzvm_pushi(vm, 2 * v);
   return buzzvm_ret1(vm);
}

/* A hook that accepts several types and keeps using the object after pop */
static int hook_half(buzzvm_t vm) {
   buzzvm_lnum_assert(vm, 1);
   buzzvm_lload(vm, 1);
   buzzobj_t o = buzzvm_stack_at(vm, 1);
   buzzvm_pop(vm);
   if(o->o.type == BUZZTYPE_INT) buzzvm_pushf(vm, o->i.value / 2.0);
   else if(o->o.type == BUZZTYPE_FLOAT) buzzvm_pushf(vm, o->f.value / 2.0);
   else {
      buzzvm_seterror(vm, BUZZVM_ERROR_TYPE, "half(x): expected %s, got %s",
                      buzztype_desc[BUZZTYPE_FLOAT], buzztype_desc[o->o.type]);
      return vm->state;
   }
   return buzzvm_ret1(vm);
}

static int hook_nothing(buzzvm_t vm) {
   return buzzvm_ret0(vm);
}

/****************************************/
/****************************************/

static uint8_t* bcode;
static size_t   bcode_size;

static buzzvm_t make_vm(uint16_t robot) {
   buzzvm_t vm = buzzvm_new(robot);
   CHECK(vm->robot == robot);
   CHECK(buzzvm_set_bcode(vm, bcode, bcode_size) == BUZZVM_STATE_READY);
   /* Global function */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "twice", 1));
   buzzvm_pushcc(vm, buzzvm_function_register(vm, hook_twice));
   buzzvm_gstore(vm);
   /* Function in a table */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "module", 1));
   buzzvm_pusht(vm);
   buzzvm_dup(vm);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "half", 1));
   buzzvm_pushcc(vm, buzzvm_function_register(vm, hook_half));
   buzzvm_tput(vm);
   buzzvm_gstore(vm);
   CHECK(vm->state == BUZZVM_STATE_READY);
   /* Run the script */
   CHECK(buzzvm_execute_script(vm) == BUZZVM_STATE_DONE);
   CHECK(buzzvm_function_call(vm, "init", 0) == BUZZVM_STATE_READY);
   buzzvm_pop(vm);
   return vm;
}

static buzzobj_t global(buzzvm_t vm, const char* name) {
   buzzvm_pushs(vm, buzzvm_string_register(vm, name, 1));
   buzzvm_gload(vm);
   buzzobj_t o = buzzvm_stack_at(vm, 1);
   buzzvm_pop(vm);
   return o;
}

/* One robot hears the other: the code of every integration, reduced to the bone */
static void send(buzzvm_t from, buzzvm_t to) {
   uint8_t buf[1024];
   size_t tot = 0;
   /* Pack */
   buzzvm_process_outmsgs(from);
   while(!buzzoutmsg_queue_isempty(from)) {
      buzzmsg_payload_t m = buzzoutmsg_queue_first(from);
      if(tot + buzzmsg_payload_size(m) + sizeof(uint16_t) > sizeof(buf)) {
         buzzmsg_payload_destroy(&m);
         break;
      }
      uint16_t len = (uint16_t)buzzmsg_payload_size(m);
      memcpy(buf + tot, &len, sizeof(len));
      tot += sizeof(len);
      memcpy(buf + tot, m->data, len);
      tot += len;
      buzzoutmsg_queue_next(from);
      buzzmsg_payload_destroy(&m);
   }
   /* Unpack */
   buzzneighbors_reset(to);
   buzzneighbors_add(to, from->robot, 120.0f, 0.5f, 0.0f);
   size_t pos = 0;
   while(pos < tot) {
      uint16_t len;
      memcpy(&len, buf + pos, sizeof(len));
      pos += sizeof(len);
      buzzinmsg_queue_append(to, from->robot, buzzmsg_payload_frombuffer(buf + pos, len));
      pos += len;
   }
   buzzvm_process_inmsgs(to);
   CHECK(to->state == BUZZVM_STATE_READY);
}

/****************************************/
/****************************************/

static void test_calls() {
   buzzvm_t vm = make_vm(7);
   /* Arguments and return value */
   buzzvm_pushi(vm, 3);
   buzzvm_pushi(vm, 4);
   CHECK(buzzvm_function_call(vm, "add", 2) == BUZZVM_STATE_READY);
   CHECK(buzzvm_stack_at(vm, 1)->o.type == BUZZTYPE_INT);
   CHECK(buzzvm_stack_at(vm, 1)->i.value == 7);
   buzzvm_pop(vm);
   /* Hooks */
   CHECK(buzzvm_function_call(vm, "use_hooks", 0) == BUZZVM_STATE_READY);
   CHECK(buzzvm_stack_at(vm, 1)->o.type == BUZZTYPE_FLOAT);
   CHECK(buzzvm_stack_at(vm, 1)->f.value == 46.0f);
   buzzvm_pop(vm);
   /* The stack does not grow */
   for(int i = 0; i < 1000; ++i) {
      CHECK(buzzvm_function_call(vm, "step", 0) == BUZZVM_STATE_READY);
      buzzvm_pop(vm);
   }
   CHECK(buzzvm_stack_top(vm) <= 1);
   CHECK(global(vm, "steps")->i.value == 1000);
   buzzvm_destroy(&vm);
   CHECK(vm == NULL);
}

static void test_globals_and_tables() {
   buzzvm_t vm = make_vm(7);
   /* Values */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "ROBOTS", 1));
   buzzvm_pushi(vm, 12);
   buzzvm_gstore(vm);
   CHECK(global(vm, "ROBOTS")->i.value == 12);
   CHECK(global(vm, "not_there")->o.type == BUZZTYPE_NIL);
   int dummy;
   buzzvm_pushs(vm, buzzvm_string_register(vm, "handle", 1));
   buzzvm_pushu(vm, &dummy);
   buzzvm_gstore(vm);
   CHECK(global(vm, "handle")->o.type == BUZZTYPE_USERDATA);
   CHECK(global(vm, "handle")->u.value == &dummy);
   CHECK(buzzobj_getuserdata(global(vm, "handle")) == &dummy);
   /* Two string objects with the same text are equal */
   buzzvm_pushs(vm, buzzvm_string_register(vm, "same", 0));
   buzzvm_pushs(vm, buzzvm_string_register(vm, "same", 0));
   CHECK(buzzobj_eq(buzzvm_stack_at(vm, 1), buzzvm_stack_at(vm, 2)));
   buzzvm_pop(vm);
   buzzvm_pop(vm);
   /* A sensor table, rebuilt at every step as the ARGoS controller does */
   for(int i = 0; i < 50; ++i) {
      buzzvm_pushs(vm, buzzvm_string_register(vm, "sensor", 1));
      buzzvm_pusht(vm);
      buzzobj_t t = buzzvm_stack_at(vm, 1);
      for(int j = 0; j < 8; ++j) {
         buzzvm_push(vm, t);
         buzzvm_pushi(vm, j);
         buzzobj_t entry = buzzheap_newobj(vm, BUZZTYPE_TABLE);
         buzzvm_push(vm, entry);
         buzzvm_push(vm, entry);
         buzzvm_pushs(vm, buzzvm_string_register(vm, "value", 1));
         buzzvm_pushf(vm, i + j / 10.0f);
         buzzvm_tput(vm);
         buzzvm_tput(vm);
      }
      buzzvm_gstore(vm);
   }
   CHECK(vm->state == BUZZVM_STATE_READY);
   CHECK(buzzdict_size(global(vm, "sensor")->t.value) == 8);
   buzzvm_push(vm, global(vm, "sensor"));
   buzzvm_pushi(vm, 3);
   buzzvm_tget(vm);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "value", 1));
   buzzvm_tget(vm);
   CHECK(buzzvm_stack_at(vm, 1)->f.value > 49.29f && buzzvm_stack_at(vm, 1)->f.value < 49.31f);
   buzzvm_pop(vm);
   /* Reading a table made by the script */
   CHECK(buzzvm_function_call(vm, "make_table", 0) == BUZZVM_STATE_READY);
   buzzobj_t t = buzzvm_stack_at(vm, 1);
   CHECK(t->o.type == BUZZTYPE_TABLE);
   CHECK(buzzdict_size(t->t.value) == 3);
   buzzvm_pushs(vm, buzzvm_string_register(vm, "name", 1));
   buzzvm_tget(vm);
   CHECK(buzzvm_stack_at(vm, 1)->o.type == BUZZTYPE_STRING);
   CHECK(strcmp(buzzvm_stack_at(vm, 1)->s.value.str, "five") == 0);
   buzzvm_pop(vm);
   buzzvm_destroy(&vm);
}

static void test_errors(const char* bdb) {
   buzzvm_t vm = make_vm(7);
   buzzdebug_t dbg = buzzdebug_new();
   CHECK(buzzdebug_fromfile(dbg, bdb));
   CHECK(buzzvm_function_call(vm, "bad_argument", 0) == BUZZVM_STATE_ERROR);
   CHECK(vm->state == BUZZVM_STATE_ERROR);
   CHECK(vm->error == BUZZVM_ERROR_TYPE);
   CHECK(vm->errormsg != NULL && strstr(vm->errormsg, "string") != NULL);
   CHECK(strcmp(buzzvm_error_desc[vm->error], "type mismatch") == 0);
   const buzzdebug_entry_t* e = buzzdebug_info_get_fromoffset(dbg, &vm->oldpc);
   CHECK(e != NULL);
   if(e) { CHECK(strstr((*e)->fname, "test_capi.bzz") != NULL); }
   /* The VM refuses to go on */
   CHECK(buzzvm_function_call(vm, "step", 0) == BUZZVM_STATE_ERROR);
   buzzvm_destroy(&vm);
   buzzdebug_destroy(&dbg);
   /* A function that does not exist */
   vm = make_vm(7);
   CHECK(buzzvm_function_call(vm, "nowhere", 0) == BUZZVM_STATE_ERROR);
   CHECK(strstr(vm->errormsg, "nowhere") != NULL);
   buzzvm_destroy(&vm);
}

static void test_messages() {
   buzzvm_t a = make_vm(1);
   buzzvm_t b = make_vm(2);
   buzzvm_function_call(b, "listen", 0);
   buzzvm_pop(b);
   buzzvm_function_call(a, "talk", 0);
   buzzvm_pop(a);
   send(a, b);
   CHECK(global(b, "heard")->i.value == 77);
   CHECK(global(b, "from")->i.value == 1);
   buzzvm_function_call(b, "read_stigmergy", 0);
   CHECK(buzzvm_stack_at(b, 1)->o.type == BUZZTYPE_STRING);
   CHECK(strcmp(buzzvm_stack_at(b, 1)->s.value.str, "value") == 0);
   buzzvm_pop(b);
   buzzvm_pushi(b, 1);
   buzzvm_function_call(b, "neighbor_distance", 1);
   CHECK(buzzvm_stack_at(b, 1)->f.value == 120.0f);
   buzzvm_pop(b);
   /* Robot a is in a swarm, and b knows */
   CHECK(buzzdict_size(b->swarmmembers) == 1);
   buzzvm_destroy(&a);
   buzzvm_destroy(&b);
}

static void test_known_bugs() {
   buzzvm_t a = make_vm(1);
   buzzvm_t b = make_vm(2);
   /* The same function is stored once */
   CHECK(buzzvm_function_register(a, hook_nothing) == buzzvm_function_register(a, hook_nothing));
   /* Two robots started together draw different numbers */
   buzzvm_function_call(a, "random", 0);
   buzzvm_function_call(b, "random", 0);
   KNOWN_BUG("M5", buzzvm_stack_at(a, 1)->i.value != buzzvm_stack_at(b, 1)->i.value);
   buzzvm_pop(a);
   buzzvm_pop(b);
   buzzvm_destroy(&a);
   buzzvm_destroy(&b);
   /* Calling a C function through the API does not run any bytecode */
   a = make_vm(1);
   buzzvm_pushcc(a, buzzvm_function_register(a, hook_nothing));
   buzzvm_closure_call(a, 0);
   CHECK(a->state == BUZZVM_STATE_READY);
   buzzvm_destroy(&a);
}

/****************************************/
/****************************************/

int main(int argc, char** argv) {
   if(argc != 3) {
      fprintf(stderr, "Usage: %s script.bo script.bdb\n", argv[0]);
      return 2;
   }
   FILE* f = fopen(argv[1], "rb");
   if(!f) { perror(argv[1]); return 2; }
   fseek(f, 0, SEEK_END);
   bcode_size = ftell(f);
   rewind(f);
   bcode = (uint8_t*)malloc(bcode_size);
   if(fread(bcode, 1, bcode_size, f) < bcode_size) { perror(argv[1]); return 2; }
   fclose(f);
   test_calls();
   test_globals_and_tables();
   test_errors(argv[2]);
   test_messages();
   test_known_bugs();
   free(bcode);
   if(failures) fprintf(stderr, "%d checks failed\n", failures);
   return failures ? 1 : 0;
}
