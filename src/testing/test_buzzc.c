/*
 * Tests the compiler library (libbuzzc) and the debug information it makes:
 * functions, local variables, fingerprint, and the .bdb file in the old and new formats.
 */

#include <buzz/buzzc.h>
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

/****************************************/
/****************************************/

static const char* SCRIPT =
   "x = 1\n"                                  /* 1 */
   "function f(a, b) {\n"                     /* 2 */
   "  var c = a + b\n"                        /* 3 */
   "  if(c > 0) {\n"                          /* 4 */
   "    var d = c * 2\n"                      /* 5 */
   "    return d\n"                           /* 6 */
   "  }\n"                                    /* 7 */
   "  return c\n"                             /* 8 */
   "}\n"                                      /* 9 */
   "g = function(y) { return y + x }\n"       /* 10 */
   "r1 = f(1, 2)\n"                           /* 11 */
   "r2 = g(3)\n";                             /* 12 */

/* The first offset whose instruction comes from the given line */
static int32_t offset_of_line(buzzdebug_t dbg, uint32_t size, uint64_t line) {
   for(int32_t off = 0; off < (int32_t)size; ++off) {
      const buzzdebug_entry_t* e = buzzdebug_info_get_fromoffset(dbg, &off);
      if(e && (*e)->line == line) return off;
   }
   return -1;
}

/* The names of the variables visible at an offset, by slot, separated by spaces */
static const char* locals_at(buzzdebug_t dbg, int32_t off) {
   static char buf[256];
   buzzdebug_local_t l[16];
   uint32_t n = buzzdebug_locals_at(dbg, off, l, 16);
   buf[0] = 0;
   for(uint32_t i = 0; i < n && i < 16; ++i) {
      if(i > 0) strcat(buf, " ");
      strcat(buf, l[i]->name);
   }
   return buf;
}

static int32_t global_int(buzzvm_t vm, const char* name) {
   buzzvm_pushs(vm, buzzvm_string_register(vm, name, 1));
   buzzvm_gload(vm);
   buzzobj_t o = buzzvm_stack_at(vm, 1);
   int32_t v = o->o.type == BUZZTYPE_INT ? o->i.value : -1;
   buzzvm_pop(vm);
   return v;
}

static void test_compile() {
   buzzc_t c = buzzc_new();
   CHECK(buzzc_compile_string(c, "t.bzz", SCRIPT));
   CHECK(buzzc_error_count(c) == 0);
   CHECK(buzzc_diag_count(c) == 0);
   uint32_t size = 0;
   const uint8_t* bcode = buzzc_bcode(c, &size);
   CHECK(bcode != NULL && size > 0);
   buzzdebug_t dbg = buzzc_debug(c);
   CHECK(dbg != NULL);
   if(!bcode || !dbg) { buzzc_destroy(&c); return; }
   /* Fingerprint */
   CHECK(dbg->fingerprint == buzzdebug_fingerprint_bcode(bcode, size));
   CHECK(dbg->fingerprint != 0);
   /* Functions */
   int32_t in_f = offset_of_line(dbg, size, 6);
   int32_t in_f_after = offset_of_line(dbg, size, 8);
   int32_t in_g = offset_of_line(dbg, size, 10);
   int32_t in_script = offset_of_line(dbg, size, 11);
   CHECK(in_f >= 0 && in_f_after >= 0 && in_g >= 0 && in_script >= 0);
   buzzdebug_function_t fun = buzzdebug_function_at(dbg, in_f);
   CHECK(fun && strcmp(fun->name, "f") == 0);
   fun = buzzdebug_function_at(dbg, in_script);
   CHECK(fun && strcmp(fun->name, "<script>") == 0);
   /* The lambda takes the name of the variable it is assigned to; line 10 also holds
      the assignment itself, in the global code: look in the function for 'y' */
   int found_g = 0;
   for(uint32_t i = 0; i < buzzdebug_function_count(dbg); ++i)
      if(strcmp(buzzdebug_function_get(dbg, i)->name, "g") == 0) found_g = 1;
   CHECK(found_g);
   /* Local variables: d exists only inside the block */
   const char* l = locals_at(dbg, in_f);
   CHECK(strcmp(l, "self a b c d") == 0);
   if(strcmp(l, "self a b c d") != 0) fprintf(stderr, "    locals in the block: '%s'\n", l);
   l = locals_at(dbg, in_f_after);
   CHECK(strcmp(l, "self a b c") == 0);
   if(strcmp(l, "self a b c") != 0) fprintf(stderr, "    locals after the block: '%s'\n", l);
   CHECK(strcmp(locals_at(dbg, in_script), "") == 0);
   /* The code runs */
   buzzvm_t vm = buzzvm_new(0);
   CHECK(buzzvm_set_bcode(vm, bcode, size) == BUZZVM_STATE_READY);
   CHECK(buzzvm_execute_script(vm) == BUZZVM_STATE_DONE);
   CHECK(global_int(vm, "r1") == 6);
   CHECK(global_int(vm, "r2") == 4);
   buzzvm_destroy(&vm);
   /* The debug file keeps everything */
   CHECK(buzzc_write_debug(c, "test_buzzc.bdb"));
   buzzdebug_t dbg2 = buzzdebug_new();
   CHECK(buzzdebug_fromfile(dbg2, "test_buzzc.bdb"));
   CHECK(dbg2->fingerprint == dbg->fingerprint);
   CHECK(buzzdebug_info_count(dbg2) == buzzdebug_info_count(dbg));
   CHECK(buzzdebug_function_count(dbg2) == buzzdebug_function_count(dbg));
   CHECK(buzzdebug_local_count(dbg2) == buzzdebug_local_count(dbg));
   CHECK(strcmp(locals_at(dbg2, in_f), "self a b c d") == 0);
   const buzzdebug_entry_t* e = buzzdebug_info_get_fromoffset(dbg2, &in_f);
   CHECK(e && (*e)->line == 6 && strcmp((*e)->fname, "t.bzz") == 0);
   buzzdebug_destroy(&dbg2);
   /* The same script gives the same bytes */
   CHECK(buzzc_write_bcode(c, "test_buzzc.bo"));
   uint64_t fp = dbg->fingerprint;
   CHECK(buzzc_compile_string(c, "t.bzz", SCRIPT));
   CHECK(buzzc_debug(c) && buzzc_debug(c)->fingerprint == fp);
   /* Another script gives another fingerprint */
   CHECK(buzzc_compile_string(c, "t.bzz", "x = 2\n"));
   CHECK(buzzc_debug(c) && buzzc_debug(c)->fingerprint != fp);
   buzzc_destroy(&c);
   CHECK(c == NULL);
}

/****************************************/
/****************************************/

static void test_errors() {
   buzzc_t c = buzzc_new();
   CHECK(!buzzc_compile_string(c, "bad.bzz", "x = 1\ny = (2 +\n"));
   CHECK(buzzc_error_count(c) == 1);
   buzzc_diag_t d = buzzc_diag_get(c, 0);
   CHECK(d != NULL);
   if(d) {
      CHECK(d->severity == BUZZC_ERROR);
      CHECK(d->file && strcmp(d->file, "bad.bzz") == 0);
      CHECK(d->line == 3 && d->col == 1);
      CHECK(strstr(d->message, "expected an expression") != NULL);
   }
   CHECK(buzzc_diag_get(c, 1) == NULL);
   uint32_t size = 123;
   CHECK(buzzc_bcode(c, &size) == NULL && size == 0);
   CHECK(buzzc_debug(c) == NULL);
   CHECK(!buzzc_write_bcode(c, "test_buzzc_bad.bo"));
   /* The compiler can be used again */
   CHECK(buzzc_compile_string(c, "good.bzz", "x = 1\n"));
   CHECK(buzzc_diag_count(c) == 0);
   /* A missing file */
   CHECK(!buzzc_compile_file(c, "no/such/file.bzz"));
   d = buzzc_diag_get(c, 0);
   CHECK(d && d->file == NULL && strstr(d->message, "can't read") != NULL);
   /* The strings given first get the first ids */
   buzzc_add_string(c, "first");
   CHECK(buzzc_compile_string(c, "s.bzz", "x = \"second\"\n"));
   const uint8_t* bcode = buzzc_bcode(c, &size);
   CHECK(bcode && size > 8 && memcmp(bcode + 2, "first", 6) == 0);
   buzzc_destroy(&c);
}

/****************************************/
/****************************************/

static void test_old_bdb() {
   /* Before version 2: u32 offset, u64 line, u64 column, u16 length, file name */
   FILE* f = fopen("test_buzzc_old.bdb", "wb");
   CHECK(f != NULL);
   if(!f) return;
   for(int32_t i = 0; i < 2; ++i) {
      uint32_t off = 5 + i * 10;
      uint64_t line = 7 + i, col = 3;
      uint16_t len = 6;
      fwrite(&off, 4, 1, f);
      fwrite(&line, 8, 1, f);
      fwrite(&col, 8, 1, f);
      fwrite(&len, 2, 1, f);
      fwrite("old.bz", 1, len, f);
   }
   fclose(f);
   buzzdebug_t dbg = buzzdebug_new();
   CHECK(buzzdebug_fromfile(dbg, "test_buzzc_old.bdb"));
   CHECK(buzzdebug_info_count(dbg) == 2);
   CHECK(dbg->fingerprint == 0);
   int32_t off = 15;
   const buzzdebug_entry_t* e = buzzdebug_info_get_fromoffset(dbg, &off);
   CHECK(e && (*e)->line == 8 && (*e)->col == 3 && strcmp((*e)->fname, "old.bz") == 0);
   buzzdebug_destroy(&dbg);
   /* A damaged file is refused, without crashing */
   f = fopen("test_buzzc_bad.bdb", "wb");
   fwrite("BZDB\x02\x00\x00\x00\x01\x02", 1, 10, f);
   fclose(f);
   dbg = buzzdebug_new();
   CHECK(!buzzdebug_fromfile(dbg, "test_buzzc_bad.bdb"));
   buzzdebug_destroy(&dbg);
   f = fopen("test_buzzc_bad.bdb", "wb");
   fwrite("BZDB\x02\x00\x00\x00" "12345678" "\xff\xff\xff\x7f", 1, 20, f);
   fclose(f);
   dbg = buzzdebug_new();
   CHECK(!buzzdebug_fromfile(dbg, "test_buzzc_bad.bdb"));
   buzzdebug_destroy(&dbg);
   dbg = buzzdebug_new();
   CHECK(!buzzdebug_fromfile(dbg, "no/such/file.bdb"));
   buzzdebug_destroy(&dbg);
}

/****************************************/
/****************************************/

/*
 * Warnings, robot descriptions, --std=1 and --migrate.
 */
static int has_diag(buzzc_t c, buzzc_severity_e sev, const char* text) {
   for(uint32_t i = 0; i < buzzc_diag_count(c); ++i) {
      buzzc_diag_t d = buzzc_diag_get(c, i);
      if(d->severity == sev && strstr(d->message, text)) return 1;
   }
   return 0;
}

static void test_options() {
   buzzc_t c = buzzc_new();
   /* Without a robot description, one note lists the unknown names */
   CHECK(buzzc_compile_string(c, "w.bzz", "set_wheels(1, 2)\nlog(id)\n"));
   CHECK(buzzc_diag_count(c) == 1);
   CHECK(has_diag(c, BUZZC_NOTE, "provide them: set_wheels ("));
   /* log counts as built in: every host has it */
   CHECK(buzzc_compile_string(c, "l.bzz", "log(id)\n"));
   CHECK(buzzc_diag_count(c) == 0);
   /* Warnings can be turned off */
   buzzc_set_warnings(c, 0);
   CHECK(buzzc_compile_string(c, "w.bzz", "set_wheels(1, 2)\nlog(id)\n"));
   CHECK(buzzc_diag_count(c) == 0);
   buzzc_set_warnings(c, 1);
   /* A robot description */
   FILE* f = fopen("test_buzzc_robot.bzi", "w");
   CHECK(f != NULL);
   if(f) {
      fprintf(f, "# A robot\nfunction set_wheels(left, right)\nfunction log(values...)\nvar pose\n"
              "function leds.set(color, which = nil)\n");
      fclose(f);
   }
   buzzc_add_robot(c, "test_buzzc_robot.bzi");
   CHECK(buzzc_compile_string(c, "r.bzz",
                              "set_wheels(1, 2)\nlog(id, pose)\nleds.set(1)\nleds.set(1, 2, 3)\n"
                              "set_wheel(1, 2)\nset_wheels(1)\n"));
   CHECK(buzzc_diag_count(c) == 3);
   CHECK(has_diag(c, BUZZC_WARNING, "leds.set() takes 1 to 2 arguments on test_buzzc_robot"));
   CHECK(has_diag(c, BUZZC_WARNING, "'set_wheel' is not defined"));
   CHECK(has_diag(c, BUZZC_WARNING, "set_wheels() takes 2 arguments on test_buzzc_robot"));
   /* A missing description is an error */
   buzzc_t c2 = buzzc_new();
   buzzc_add_robot(c2, "no_such_robot");
   CHECK(!buzzc_compile_string(c2, "r.bzz", "x = 1\n"));
   CHECK(has_diag(c2, BUZZC_ERROR, "can't find the robot description 'no_such_robot'"));
   buzzc_destroy(&c2);
   /* Buzz 1 has fewer reserved words */
   CHECK(!buzzc_compile_string(c, "s.bzz", "true = 3\n"));
   CHECK(buzzc_set_standard(c, 1));
   CHECK(!buzzc_set_standard(c, 3));
   CHECK(buzzc_compile_string(c, "s.bzz", "true = 3\n"));
   CHECK(buzzc_set_standard(c, 2));
   /* Migration: only the changes of meaning */
   buzzc_set_migrate(c, 1);
   CHECK(buzzc_compile_string(c, "m.bzz",
                              "x = -2^2\nwhile(true) { }\nunused = 1\n"
                              "function f() { var n = 0 var g = function() { n = 1 } }\n"));
   CHECK(has_diag(c, BUZZC_WARNING, "'(-x)^y'"));
   CHECK(has_diag(c, BUZZC_WARNING, "'true' is a variable in Buzz 1"));
   CHECK(has_diag(c, BUZZC_WARNING, "will share the variable"));
   CHECK(!has_diag(c, BUZZC_WARNING, "never used"));
   buzzc_destroy(&c);
   remove("test_buzzc_robot.bzi");
}

int main() {
   test_compile();
   test_errors();
   test_old_bdb();
   test_options();
   if(failures) {
      fprintf(stderr, "%d checks failed\n", failures);
      return 1;
   }
   printf("all checks passed\n");
   return 0;
}
