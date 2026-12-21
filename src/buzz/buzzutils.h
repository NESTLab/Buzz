#ifndef BUZZUTILS_H
#define BUZZUTILS_H

/**
 * @file buzzutils.h
 * @brief Utility functions of the virtual machine.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <buzz/buzzvm.h>

#ifdef __cplusplus
extern "C" {
#endif

   /****************************************/
   /* Type coercion                        */
   /****************************************/

   /**
    * Extracts an int from a buzzobj_t, accepting both BUZZTYPE_INT and
    * BUZZTYPE_FLOAT (truncates).  Sets a VM type error and returns 0 on mismatch.
    * @param t_vm The VM.
    * @param t_obj The object.
    * @return The integer, or 0.
    */
   int32_t buzzobj_toint(buzzvm_t  t_vm,
                         buzzobj_t t_obj);

   /**
    * Extracts a float from a buzzobj_t, accepting both BUZZTYPE_INT and
    * BUZZTYPE_FLOAT.  Sets a VM type error and returns 0.0 on mismatch.
    * @param t_vm The VM.
    * @param t_obj The object.
    * @return The number, or 0.0.
    */
   float buzzobj_tofloat(buzzvm_t  t_vm,
                         buzzobj_t t_obj);

   /**
    * Extracts a string from a buzzobj_t.
    * Sets a VM type error and returns NULL on mismatch.
    * @param t_vm The VM.
    * @param t_obj The object.
    * @return The string, or NULL.
    */
   const char* buzzobj_tostr(buzzvm_t  t_vm,
                             buzzobj_t t_obj);

   /****************************************/
   /* Obj-based table read/write           */
   /****************************************/

   /**
    * Returns the value stored in a table under an integer key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @return The value, or NULL if the key is not in the table or its value is nil.
    */
   buzzobj_t buzztable_iget(buzzvm_t  t_vm,
                            buzzobj_t t_table,
                            int32_t   n_key);

   /**
    * Returns the value stored in a table under a float key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @return The value, or NULL if the key is not in the table or its value is nil.
    */
   buzzobj_t buzztable_fget(buzzvm_t  t_vm,
                            buzzobj_t t_table,
                            float     f_key);

   /**
    * Returns the value stored in a table under a string key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @return The value, or NULL if the key is not in the table or its value is nil.
    */
   buzzobj_t buzztable_sget(buzzvm_t    t_vm,
                            buzzobj_t   t_table,
                            const char* str_key);

   /**
    * Returns the value stored in a table under an integer key, as an integer.
    * A float is truncated.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @return The value, or 0 on error.
    */
   int32_t buzztable_iget_int(buzzvm_t  t_vm,
                              buzzobj_t t_table,
                              int32_t   n_key);

   /**
    * Returns the value stored in a table under an integer key, as a float.
    * An integer is converted.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @return The value, or 0.0 on error.
    */
   float buzztable_iget_float(buzzvm_t  t_vm,
                              buzzobj_t t_table,
                              int32_t   n_key);

   /**
    * Returns the value stored in a table under an integer key, as a string.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @return The value, or NULL on error. The string belongs to the VM: do not modify or free it.
    */
   const char* buzztable_iget_str(buzzvm_t  t_vm,
                                  buzzobj_t t_table,
                                  int32_t   n_key);

   /**
    * Returns the value stored in a table under a float key, as an integer.
    * A float is truncated.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @return The value, or 0 on error.
    */
   int32_t buzztable_fget_int(buzzvm_t  t_vm,
                              buzzobj_t t_table,
                              float     f_key);

   /**
    * Returns the value stored in a table under a float key, as a float.
    * An integer is converted.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @return The value, or 0.0 on error.
    */
   float buzztable_fget_float(buzzvm_t  t_vm,
                              buzzobj_t t_table,
                              float     f_key);

   /**
    * Returns the value stored in a table under a float key, as a string.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @return The value, or NULL on error. The string belongs to the VM: do not modify or free it.
    */
   const char* buzztable_fget_str(buzzvm_t  t_vm,
                                  buzzobj_t t_table,
                                  float     f_key);

   /**
    * Returns the value stored in a table under a string key, as an integer.
    * A float is truncated.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @return The value, or 0 on error.
    */
   int32_t buzztable_sget_int(buzzvm_t    t_vm,
                              buzzobj_t   t_table,
                              const char* str_key);

   /**
    * Returns the value stored in a table under a string key, as a float.
    * An integer is converted.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @return The value, or 0.0 on error.
    */
   float buzztable_sget_float(buzzvm_t    t_vm,
                              buzzobj_t   t_table,
                              const char* str_key);

   /**
    * Returns the value stored in a table under a string key, as a string.
    * If the key is missing or the value has the wrong type, the function
    * sets a type error in the VM.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @return The value, or NULL on error. The string belongs to the VM: do not modify or free it.
    */
   const char* buzztable_sget_str(buzzvm_t    t_vm,
                                  buzzobj_t   t_table,
                                  const char* str_key);

   /**
    * Stores a value in a table under an integer key.
    * If the value is nil, the entry is removed. If the value is a closure,
    * a copy of it with the table as @c self is stored, as for a method.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @param t_val The value.
    */
   void buzztable_iset(buzzvm_t  t_vm,
                       buzzobj_t t_table,
                       int32_t   n_key,
                       buzzobj_t t_val);

   /**
    * Stores a value in a table under a float key.
    * If the value is nil, the entry is removed. If the value is a closure,
    * a copy of it with the table as @c self is stored, as for a method.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @param t_val The value.
    */
   void buzztable_fset(buzzvm_t  t_vm,
                       buzzobj_t t_table,
                       float     f_key,
                       buzzobj_t t_val);

   /**
    * Stores a value in a table under a string key.
    * If the value is nil, the entry is removed. If the value is a closure,
    * a copy of it with the table as @c self is stored, as for a method.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param t_val The value.
    */
   void buzztable_sset(buzzvm_t    t_vm,
                       buzzobj_t   t_table,
                       const char* str_key,
                       buzzobj_t   t_val);

   /**
    * Stores an integer in a table under an integer key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @param n_val The value.
    */
   void buzztable_iset_int(buzzvm_t  t_vm,
                           buzzobj_t t_table,
                           int32_t   n_key,
                           int32_t   n_val);

   /**
    * Stores a float in a table under an integer key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @param f_val The value.
    */
   void buzztable_iset_float(buzzvm_t  t_vm,
                             buzzobj_t t_table,
                             int32_t   n_key,
                             float     f_val);

   /**
    * Stores a string in a table under an integer key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param n_key The key.
    * @param str_val The value. It is registered as a protected string.
    */
   void buzztable_iset_str(buzzvm_t    t_vm,
                           buzzobj_t   t_table,
                           int32_t     n_key,
                           const char* str_val);

   /**
    * Stores an integer in a table under a float key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @param n_val The value.
    */
   void buzztable_fset_int(buzzvm_t  t_vm,
                           buzzobj_t t_table,
                           float     f_key,
                           int32_t   n_val);

   /**
    * Stores a float in a table under a float key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @param f_val The value.
    */
   void buzztable_fset_float(buzzvm_t  t_vm,
                             buzzobj_t t_table,
                             float     f_key,
                             float     f_val);

   /**
    * Stores a string in a table under a float key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param f_key The key.
    * @param str_val The value. It is registered as a protected string.
    */
   void buzztable_fset_str(buzzvm_t    t_vm,
                           buzzobj_t   t_table,
                           float       f_key,
                           const char* str_val);

   /**
    * Stores an integer in a table under a string key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param n_val The value.
    */
   void buzztable_sset_int(buzzvm_t    t_vm,
                           buzzobj_t   t_table,
                           const char* str_key,
                           int32_t     n_val);

   /**
    * Stores a float in a table under a string key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param f_val The value.
    */
   void buzztable_sset_float(buzzvm_t    t_vm,
                             buzzobj_t   t_table,
                             const char* str_key,
                             float       f_val);

   /**
    * Stores a string in a table under a string key.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param str_key The key. It is registered as a protected string.
    * @param str_val The value. It is registered as a protected string.
    */
   void buzztable_sset_str(buzzvm_t    t_vm,
                           buzzobj_t   t_table,
                           const char* str_key,
                           const char* str_val);

   /****************************************/
   /* Table iteration                      */
   /****************************************/

   /**
    * Function called by buzztable_foreach() for each entry of a table.
    * @param vm The VM.
    * @param key The key of the entry.
    * @param val The value of the entry.
    * @param data The data passed to buzztable_foreach().
    */
   typedef void (*buzztable_foreach_entry)(buzzvm_t  vm,
                                           buzzobj_t key,
                                           buzzobj_t val,
                                           void*     data);

   /**
    * Iterates over all entries in t_table, calling fn(vm, key, val, data)
    * for each entry, in the order in which they were added.
    *
    * fn may change the table: entries it removes are not visited, and
    * entries it adds are not visited either. It may use the stack if it
    * leaves it as it found it, as the buzztable_*() functions do. The key
    * and the value are valid until fn returns.
    * @param t_vm The VM.
    * @param t_table The table.
    * @param t_fn The function to call.
    * @param pt_data Data passed to each call.
    */
   void buzztable_foreach(buzzvm_t                t_vm,
                          buzzobj_t               t_table,
                          buzztable_foreach_entry t_fn,
                          void*                   pt_data);

   /****************************************/
   /* Global variable access               */
   /****************************************/

   /**
    * Loads a global variable by name.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param str_var The name of the variable.
    * @return The value, or NULL if there is no such variable or its value is nil.
    */
   buzzobj_t buzzglobal_get(buzzvm_t    t_vm,
                            const char* str_var);

   /**
    * Stores obj as a global variable under str_var.
    * The stack is left as it was.
    * @param t_vm The VM.
    * @param str_var The name of the variable. It is registered as a protected string.
    * @param t_obj The value.
    */
   void buzzglobal_set(buzzvm_t    t_vm,
                       const char* str_var,
                       buzzobj_t   t_obj);

#ifdef __cplusplus
}
#endif

#endif // BUZZUTILS_H
