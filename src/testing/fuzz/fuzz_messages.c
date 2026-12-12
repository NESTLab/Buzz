/*
 * Feeds damaged messages to a VM: cut short, with changed bytes, or random. The VM must
 * ignore them, whatever they contain. A crash is a bug, and so is a VM that stops working.
 */

#include <buzz/buzzvm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t* bcode;
static size_t   bcode_size;
static uint64_t rngstate;

static uint32_t rnd(uint32_t max) {
   uint64_t z = (rngstate += 0x9E3779B97F4A7C15ULL);
   z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
   z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
   return (uint32_t)((z ^ (z >> 31)) >> 32) % max;
}

static buzzvm_t make_vm(uint16_t robot) {
   buzzvm_t vm = buzzvm_new(robot);
   buzzvm_set_bcode(vm, bcode, bcode_size);
   buzzvm_execute_script(vm);
   buzzvm_function_call(vm, "init", 0);
   buzzvm_pop(vm);
   return vm;
}

static void step(buzzvm_t vm) {
   buzzvm_function_call(vm, "step", 0);
   buzzvm_pop(vm);
   buzzvm_process_outmsgs(vm);
}

int main(int argc, char** argv) {
   if(argc != 4) {
      fprintf(stderr, "Usage: %s script.bo seed iterations\n", argv[0]);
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
   rngstate = strtoull(argv[2], NULL, 10);
   unsigned long iterations = strtoul(argv[3], NULL, 10);
   buzzvm_t sender = make_vm(1), receiver = make_vm(2);
   for(unsigned long i = 0; i < iterations; ++i) {
      step(sender);
      while(!buzzoutmsg_queue_isempty(sender)) {
         buzzmsg_payload_t m = buzzoutmsg_queue_first(sender);
         uint32_t len = buzzmsg_payload_size(m);
         uint8_t* data = (uint8_t*)malloc(len);
         memcpy(data, m->data, len);
         switch(rnd(4)) {
            case 0: len = 1 + rnd(len); break;
            case 1: data[rnd(len)] = rnd(256); break;
            case 2: for(int n = 0; n < 4; ++n) data[rnd(len)] = rnd(256); break;
            case 3: for(uint32_t n = 1; n < len; ++n) data[n] = rnd(256); break;
         }
         buzzinmsg_queue_append(receiver, 1, buzzmsg_payload_frombuffer(data, len));
         free(data);
         buzzoutmsg_queue_next(sender);
         buzzmsg_payload_destroy(&m);
      }
      buzzvm_process_inmsgs(receiver);
      if(receiver->state != BUZZVM_STATE_READY) {
         fprintf(stderr, "iteration %lu: the VM stopped: %s\n", i, receiver->errormsg);
         return 1;
      }
      step(receiver);
      while(!buzzoutmsg_queue_isempty(receiver)) buzzoutmsg_queue_next(receiver);
   }
   buzzvm_destroy(&sender);
   buzzvm_destroy(&receiver);
   free(bcode);
   return 0;
}
