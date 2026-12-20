/*
 * bzzc: compiles a Buzz script into bytecode and debug information.
 */

#include <buzz/buzzc.h>
#include <buzz/config.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char* prog, FILE* f) {
   fprintf(f,
           "Usage:\n"
           "\t%s [-I path1:path2:...] [-b bytecode.bo] [-d debug.bdb] [-a asm.basm] script.bzz\n\n"
           "Options:\n"
           "  -I, --include PATHS   also look for included files in these directories\n"
           "  -b, --bytecode FILE   bytecode file (default: script.bo)\n"
           "  -d, --debug FILE      debug information file (default: script.bdb)\n"
           "  -a, --asm FILE        also write the assembly\n"
           "  -h, --help            show this help\n"
           "  -v, --version         show the version\n\n"
           "Included files are looked for in the current directory, then in the directories of\n"
           "BUZZ_INCLUDE_PATH, then in those given with -I.\n",
           prog);
}

/* Replaces the extension of a file name */
static char* with_ext(const char* fname, const char* ext) {
   const char* dot = strrchr(fname, '.');
   const char* slash = strrchr(fname, '/');
   size_t base = (dot && (!slash || dot > slash)) ? (size_t)(dot - fname) : strlen(fname);
   char* r = (char*)malloc(base + strlen(ext) + 1);
   memcpy(r, fname, base);
   strcpy(r + base, ext);
   return r;
}

int main(int argc, char** argv) {
   static struct option opts[] = {
      { "include",  required_argument, NULL, 'I' },
      { "bytecode", required_argument, NULL, 'b' },
      { "debug",    required_argument, NULL, 'd' },
      { "asm",      required_argument, NULL, 'a' },
      { "help",     no_argument,       NULL, 'h' },
      { "version",  no_argument,       NULL, 'v' },
      { NULL, 0, NULL, 0 }
   };
   buzzc_t c = buzzc_new();
   if(!c) {
      fprintf(stderr, "%s: out of memory\n", argv[0]);
      return 1;
   }
   const char* bo = NULL;
   const char* bdb = NULL;
   const char* basm = NULL;
   int opt;
   while((opt = getopt_long(argc, argv, "I:b:d:a:hv", opts, NULL)) != -1) {
      switch(opt) {
         case 'I': {
            char* paths = strdup(optarg);
            for(char* d = strtok(paths, ":"); d; d = strtok(NULL, ":"))
               buzzc_add_include_dir(c, d);
            free(paths);
            break;
         }
         case 'b': bo = optarg;   break;
         case 'd': bdb = optarg;  break;
         case 'a': basm = optarg; break;
         case 'h':
            usage(argv[0], stdout);
            buzzc_destroy(&c);
            return 0;
         case 'v':
            printf("%s version %s-%s\n", argv[0], BUZZ_VERSION, BUZZ_RELEASE);
            buzzc_destroy(&c);
            return 0;
         default:
            usage(argv[0], stderr);
            buzzc_destroy(&c);
            return 1;
      }
   }
   if(optind != argc - 1) {
      fprintf(stderr, "%s: error: expected one script file\n", argv[0]);
      usage(argv[0], stderr);
      buzzc_destroy(&c);
      return 1;
   }
   const char* script = argv[optind];
   char* bo_default = with_ext(script, ".bo");
   char* bdb_default = with_ext(script, ".bdb");
   if(!bo) bo = bo_default;
   if(!bdb) bdb = bdb_default;
   /* Compile */
   int ok = buzzc_compile_file(c, script);
   buzzc_print_diags(c, stderr);
   /* Write the results */
   if(ok && !buzzc_write_bcode(c, bo)) {
      fprintf(stderr, "%s: error: can't write '%s': %s\n", argv[0], bo, strerror(errno));
      ok = 0;
   }
   if(ok && !buzzc_write_debug(c, bdb)) {
      fprintf(stderr, "%s: error: can't write '%s': %s\n", argv[0], bdb, strerror(errno));
      ok = 0;
   }
   if(ok && basm) {
      FILE* f = fopen(basm, "w");
      int written = f && buzzc_write_asm(c, f);
      if(f && fclose(f) != 0) written = 0;
      if(!written) {
         fprintf(stderr, "%s: error: can't write '%s': %s\n", argv[0], basm, strerror(errno));
         ok = 0;
      }
   }
   free(bo_default);
   free(bdb_default);
   buzzc_destroy(&c);
   return ok ? 0 : 1;
}
