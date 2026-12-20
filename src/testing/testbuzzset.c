#include <buzz/buzzset.h>
#include <stdio.h>
#include <string.h>

/****************************************/
/****************************************/

void si_print_elem(void* data, void* params) {
   int d = *(int*)data;
   fprintf(stdout, "%d\n", d);
}

void si_print(buzzset_t si) {
   fprintf(stdout, "size: %u\n", buzzset_size(si));
   buzzset_foreach(si, si_print_elem, NULL);
   fprintf(stdout, "\n");
}

int si_cmp(const void* a, const void* b) {
   int d1 = *(const int*)a;
   int d2 = *(const int*)b;
   if(d1 < d2) return -1;
   if(d1 > d2) return  1;
   return 0;
}

int si_data[] = {
   5,7,3,1,9,10,6,6,2,1
};

/****************************************/
/****************************************/

void ss_print_elem(void* data, void* params) {
   char* d = *(char**)data;
   fprintf(stdout, "%s\n", d);
}

void ss_print(buzzset_t si) {
   fprintf(stdout, "size: %u\n", buzzset_size(si));
   buzzset_foreach(si, ss_print_elem, NULL);
   fprintf(stdout, "\n");
}

int ss_cmp(const void* a, const void* b) {
   const char* d1 = *(const char**)a;
   const char* d2 = *(const char**)b;
   return strcmp(d1, d2);
}

char* ss_data[] = {
   "rossi", "tassotti", "maldini", "albertini", "costacurta", "baresi", "lentini", "desailly", "papin", "savicevic", "massaro"
};

/****************************************/
/****************************************/

void test_int() {
   buzzset_t si = buzzset_new(sizeof(int),
                              si_cmp,
                              NULL);
   si_print(si);
   for(int i = 0; i < 10; ++i) {
      buzzset_insert(si, si_data + i);
   }
   si_print(si);
   for(int i = 0; i < 10; ++i) {
      buzzset_remove(si, &i);
   }
   si_print(si);
   buzzset_destroy(&si);
}

/****************************************/
/****************************************/

void test_str() {
   buzzset_t ss = buzzset_new(sizeof(char*),
                              ss_cmp,
                              NULL);
   ss_print(ss);
   for(int i = 0; i < 11; ++i) {
      buzzset_insert(ss, &ss_data[i]);
   }
   ss_print(ss);
   for(int i = 0; i < 4; ++i) {
      buzzset_remove(ss, &ss_data[i]);
   }
   ss_print(ss);
   buzzset_destroy(&ss);
}

/****************************************/
/****************************************/

/*
 * Removing elements, also nodes with two children, must destroy each
 * element exactly once and keep the others in the set.
 */

static int sd_destroyed[16];

void sd_destroy(void* data, void* params) {
   ++sd_destroyed[*(int*)data];
}

int test_destroy() {
   int fails = 0;
   memset(sd_destroyed, 0, sizeof(sd_destroyed));
   buzzset_t s = buzzset_new(sizeof(int), si_cmp, sd_destroy);
   /* This order makes 8, 4, 12, 2, 6, 10 and 14 nodes with two children */
   int order[] = { 8, 4, 12, 2, 6, 10, 14, 1, 3, 5, 7, 9, 11, 13, 15 };
   for(int i = 0; i < 15; ++i) buzzset_insert(s, &order[i]);
   /* Remove the root, then inner nodes, then a leaf */
   int gone[] = { 8, 4, 12, 15 };
   for(int i = 0; i < 4; ++i) buzzset_remove(s, &gone[i]);
   if(buzzset_size(s) != 11) {
      fprintf(stderr, "FAIL: size is %u, expected 11\n", buzzset_size(s));
      ++fails;
   }
   for(int v = 1; v <= 15; ++v) {
      int isgone = (v == 8 || v == 4 || v == 12 || v == 15);
      if(sd_destroyed[v] != isgone) {
         fprintf(stderr, "FAIL: %d destroyed %d times after removal, expected %d\n",
                 v, sd_destroyed[v], isgone);
         ++fails;
      }
      if((buzzset_find(s, &v) == NULL) != isgone) {
         fprintf(stderr, "FAIL: %d is %sin the set\n", v, isgone ? "" : "not ");
         ++fails;
      }
   }
   buzzset_destroy(&s);
   for(int v = 1; v <= 15; ++v) {
      if(sd_destroyed[v] != 1) {
         fprintf(stderr, "FAIL: %d destroyed %d times in all, expected 1\n",
                 v, sd_destroyed[v]);
         ++fails;
      }
   }
   return fails;
}

/****************************************/
/****************************************/

int main() {
   test_str();
   return test_destroy() ? 1 : 0;
}
