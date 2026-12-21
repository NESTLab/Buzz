#ifndef BUZZHEAP_H
#define BUZZHEAP_H

/**
 * @file buzzheap.h
 * @brief The heap of the virtual machine: objects and garbage collection.
 */

#include <buzz/buzztype.h>
#include <buzz/buzzdarray.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * Forward declaration of the VM state.
    */
   struct buzzvm_s;

   /**
    * Creates a new Buzz object in the heap of the VM.
    * The collector frees it when nothing uses it. A C function can use it
    * until it returns, host code until it runs the VM again; to keep it
    * longer, store it in a global variable or a table.
    * A new table is empty. For a string, set @c s.value.sid to an id from
    * buzzvm_string_register() and @c s.value.str to the string; buzzvm_pushs()
    * is simpler.
    * @param vm The Buzz VM.
    * @param type The object type.
    * @return The new object.
    */
   buzzobj_t buzzheap_newobj(struct buzzvm_s* vm,
                             uint16_t type);

   /**
    * Clones a Buzz object.
    * The clone is added to the heap. Tables are cloned deeply: their values
    * are cloned too, and a table that appears several times, or contains
    * itself, is cloned once. A closure gets the same code and values; if its
    * @c self is a table being cloned, it gets the clone. User data is copied
    * with its @c clone function, or shallowly if that function is NULL.
    * Strings are not copied: the same string is returned. Nil and numbers
    * become objects that last as long as heap objects.
    * @param vm The Buzz VM.
    * @param o The Buzz object to clone.
    * @return The cloned object.
    */
   extern buzzobj_t buzzheap_clone(struct buzzvm_s* vm,
                                   const buzzobj_t o);

   /**
    * Performs garbage collection, if enough memory was allocated since the
    * last one.
    * The VM calls it between instructions; library code does not need to.
    * It uses a mark-and-sweep algorithm.
    * @param vm The Buzz VM.
    */
   void buzzheap_gc(struct buzzvm_s* vm);

   /**
    * Marks an object, and every object it refers to, as in use.
    * Used by the garbage collector, while it marks: code that keeps objects
    * in structures of its own calls it from the marking functions of the
    * VM. The marked objects are the keys and values of a table and the
    * values of a closure. Objects already marked are skipped, so cycles are
    * safe. Copies of nil and numbers are ignored.
    * @param o The object.
    * @param vm The Buzz VM.
    */
   extern void buzzheap_obj_mark(buzzobj_t o, struct buzzvm_s* vm);

   /**
    * Marks an element of a dynamic array of objects as in use.
    * A buzzdarray_elem_funp for buzzdarray_foreach(); it calls
    * buzzheap_obj_mark().
    * @param pos The position of the element (not used).
    * @param data A pointer to the buzzobj_t to mark.
    * @param params The Buzz VM (a buzzvm_t).
    */
   extern void buzzheap_darrayobj_mark(uint32_t pos, void* data, void* params);

   /**
    * Marks the key and the value of a table entry as in use.
    * A buzzdict_elem_funp for buzzdict_foreach(); it calls
    * buzzheap_obj_mark() on both.
    * @param key A pointer to the buzzobj_t key.
    * @param data A pointer to the buzzobj_t value.
    * @param params The Buzz VM (a buzzvm_t).
    */
   extern void buzzheap_dictobj_mark(const void* key, void* data, void* params);

   /**
    * Marks the key and the value of a virtual stigmergy entry as in use.
    * A callback for buzzvstig_foreach_elem(); it calls buzzheap_obj_mark()
    * on the key and on the data of the entry.
    * @param key A pointer to the buzzobj_t key.
    * @param data A pointer to the buzzvstig_elem_t entry.
    * @param params The Buzz VM (a buzzvm_t).
    */
   extern void buzzheap_vstigobj_mark(const void* key, void* data, void* params);

#ifdef __cplusplus
}
#endif

/**
 * Does nothing: the macro expands to an empty statement.
 * Nothing in Buzz uses it.
 */
#define buzzheap_addvar();

#endif
