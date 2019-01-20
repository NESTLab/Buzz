#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <readline/readline.h>

/*
 * This is a simple REPL to use Buzz to manage multiple robots.
 *
 * The logic of this REPL is as follows.
 *
 * 1. The REPL can connect to a robot, and when this happens, the robot is controlled through the REPL.
 * 2. The REPL can inspect the state of any robot with dedicated commands that do not exist in Buzz.
 * 3. The REPL can issue any command that Buzz can interpret.
 *
 * Therefore, there are three classes of commands managed by REPL:
 *
 * 1. Robot management commands
 *    - id = connect(hostname)
 *      Connects to the robot with the given hostname. Returns the Buzz id of the robot.
 *    - disconnect(id)
 *      Disconnects from the robot with the given id.
 *    - list()
 *      Prints the list of connected robots
 *    - reveal(id)
 *      Makes the robot with the given id visible, so it can be seen.
 *    - run(file.bzz, file.bdb)
 *      Runs the script
 * 2. Robot inspection commands
 *    - show <variable>
 * 3. Robot programming commands
 *    - anything that Buzz understands
 */

void welcome() {
   printf("Welcome to the Buzz REPL!\n\n");
}

void goodbye() {
   printf("Goodbye!\n\n");
}

unsigned char* parse(const char* cmd) {
   return NULL;
}

void execute(unsigned char* bcode) {
}

int main() {
   /*
    * Print welcome message
    */
   welcome();
   /*
    * Main loop
    */
   /* Typed command */
   char* cmd = NULL;
   char prompt[50];
   unsigned long long int idx = 0;
   /* Actual loop */
   do {
      /* Free memory up if needed */
      if(cmd) {
         free(cmd);
         cmd = NULL;
      }
      /* Make prompt string */
      sprintf(prompt, "In[%llu] > ", idx);
      /* Read command */
      cmd = readline(prompt);
      add_history(cmd);
      /* Parse and execute */
      execute(parse(cmd));
      /* Update index */
      ++idx;
   }
   while(cmd && strcmp(cmd, "exit") != 0);
   /* Done! */
   if(!cmd) putchar('\n');
   goodbye();
   return 0;
}
