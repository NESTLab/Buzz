/*
 * bzzparse: compiles a Buzz script into assembly, which bzzasm turns into bytecode.
 */

#include <buzz/buzzc.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char* argv[]) {
   if(argc < 3 || argc > 4) {
      fprintf(stderr, "Usage:\n\t%s <infile.bzz> <outfile.basm> [stringlist.bst]\n\n", argv[0]);
      return 0;
   }
   buzzc_t c = buzzc_new();
   if(!c) {
      fprintf(stderr, "%s: out of memory\n", argv[0]);
      return 1;
   }
   /* The strings of the list come first in the string table, one per line */
   if(argc == 4) {
      FILE* stf = fopen(argv[3], "r");
      if(!stf) {
         perror(argv[3]);
         buzzc_destroy(&c);
         return 1;
      }
      char line[1024];
      while(fgets(line, sizeof(line), stf)) {
         size_t len = strlen(line);
         if(len > 0 && line[len-1] == '\n') line[len-1] = 0;
         buzzc_add_string(c, line);
      }
      int err = ferror(stf);
      fclose(stf);
      if(err) {
         perror(argv[3]);
         buzzc_destroy(&c);
         return 1;
      }
   }
   int ok = buzzc_compile_file(c, argv[1]);
   buzzc_print_diags(c, stderr);
   if(ok) {
      FILE* f = fopen(argv[2], "w");
      int written = f && buzzc_write_asm(c, f);
      if(f && fclose(f) != 0) written = 0;
      if(!written) {
         fprintf(stderr, "%s: error: can't write '%s': %s\n", argv[0], argv[2], strerror(errno));
         ok = 0;
      }
   }
   buzzc_destroy(&c);
   return ok ? 0 : 1;
}
