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
    * The state of the object heap
    */
   struct buzzheap_s {
      /** The list of all objects */
      buzzdarray_t objs;
      /** The maximum number of vars after which GC is triggered */
      uint32_t max_objs;
      /** Current marker for garbage collection */
      uint16_t marker;
   };
   /**
    * A handle to a heap.
    */
   typedef struct buzzheap_s* buzzheap_t;

   /**
    * Creates a new heap.
    * @return The state of a new heap.
    */
   buzzheap_t buzzheap_new();

   /**
    * Destroys a heap.
    * @param h A pointer to the heap.
    */
   void buzzheap_destroy(buzzheap_t* h);

   /**
    * Creates a new Buzz object.
    * @param vm The Buzz VM.
    * @param type The object type.
    * @return The new object.
    */
   buzzobj_t buzzheap_newobj(struct buzzvm_s* vm,
                             uint16_t type);

   /**
    * Internally used to clone a Buzz object.
    * The clone is added to the heap. Tables are cloned deeply: their keys
    * and values are cloned too. A closure gets a copy of the activation
    * record that holds the same objects. User data is copied with its
    * @c clone function, or shallowly if that function is NULL.
    * @param vm The Buzz VM.
    * @param o The Buzz object to clone.
    * @return The cloned object.
    */
   extern buzzobj_t buzzheap_clone(struct buzzvm_s* vm,
                                   const buzzobj_t o);

   /**
    * Performs garbage collection, if necessary.
    * Internally uses a simple mark-and-sweep algorithm.
    * @param vm The Buzz VM.
    */
   void buzzheap_gc(struct buzzvm_s* vm);

   /**
    * Marks an object, and every object it refers to, as in use.
    * Used by the garbage collector. The marked objects are the keys and
    * values of a table and the activation record of a closure; the string
    * of a string object is marked in the string manager. Objects that
    * already carry the current marker are skipped, so cycles are safe.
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
