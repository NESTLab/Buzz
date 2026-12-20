#ifndef BUZZTYPE_H
#define BUZZTYPE_H

/**
 * @file buzztype.h
 * @brief Buzz objects: nil, integers, floats, strings, tables, closures and user data.
 */

#include <buzz/buzzdict.h>
#include <buzz/buzzmsg.h>
#include <stdint.h>

/**
 * @name Object types
 * The values of the @c type field of a Buzz object.
 * @{
 */
#define BUZZTYPE_NIL      0 ///< Nil
#define BUZZTYPE_INT      1 ///< 32-bit signed integer
#define BUZZTYPE_FLOAT    2 ///< 32-bit floating-point number
#define BUZZTYPE_STRING   3 ///< String
#define BUZZTYPE_TABLE    4 ///< Table
#define BUZZTYPE_CLOSURE  5 ///< Closure
#define BUZZTYPE_USERDATA 6 ///< User data (a C pointer)
/** @} */

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * The names of the object types, indexed by type.
    * For example, buzztype_desc[BUZZTYPE_INT] is "integer".
    */
   extern const char *buzztype_desc[];

   /**
    * Nil
    */
   typedef struct {
      uint16_t type;   ///< Object type, BUZZTYPE_NIL
      uint16_t marker; ///< Marker for garbage collection
   } buzznil_t;

   /**
    * 32-bit signed integer
    */
   typedef struct {
      uint16_t type;   ///< Object type, BUZZTYPE_INT
      uint16_t marker; ///< Marker for garbage collection
      int32_t  value;  ///< The value
   } buzzint_t;

   /**
    * 32-bit floating-point
    */
   typedef struct {
      uint16_t type;   ///< Object type, BUZZTYPE_FLOAT
      uint16_t marker; ///< Marker for garbage collection
      float    value;  ///< The value
   } buzzfloat_t;

   /**
    * String
    */
   typedef struct {
      uint16_t type;   ///< Object type, BUZZTYPE_STRING
      uint16_t marker; ///< Marker for garbage collection
      struct {
         uint16_t sid;    ///< The string id
         const char* str; ///< The actual string
      } value;         ///< The value: the string and its id in the string manager
   } buzzstring_t;

   /**
    * Table
    */
   typedef struct {
      uint16_t   type;   ///< Object type, BUZZTYPE_TABLE
      uint16_t   marker; ///< Marker for garbage collection
      buzzdict_t value;  ///< The entries: a dictionary from buzzobj_t keys to buzzobj_t values
   } buzztable_t;

   /**
    * Closure
    */
   typedef struct {
      uint16_t type;   ///< Object type, BUZZTYPE_CLOSURE
      uint16_t marker; ///< Marker for garbage collection
      struct {
         int32_t ref;         ///< jump address or function id
         buzzdarray_t actrec; ///< activation record
         uint8_t isnative;    ///< 1 for native closure, 0 for c closure
      } value;         ///< The value: the code to run and its activation record
   } buzzclosure_t;
   
   /**
    * User data
    */
   typedef struct {
      uint16_t type;              ///< Object type, BUZZTYPE_USERDATA
      uint16_t marker;            ///< Marker for garbage collection
      void*    value;             ///< pointed-at resource
      void     (*destroy)(void*); ///< NULL = nothing done to `value`
      void*    (*clone)(void*);   ///< NULL = shallow copy
   } buzzuserdata_t;

   /**
    * A handle for a object
    */
   union buzzobj_u {
      struct {
         uint16_t type;   ///< object type
         uint16_t marker; ///< marker for garbage collection
      }              o;   ///< as a generic object
      buzznil_t      n;   ///< as nil
      buzzint_t      i;   ///< as integer
      buzzfloat_t    f;   ///< as floating-point
      buzzstring_t   s;   ///< as string
      buzztable_t    t;   ///< as table
      buzzclosure_t  c;   ///< as closure
      buzzuserdata_t u;   ///< as user data
   };
   /**
    * A handle to a Buzz object.
    * Objects are normally created with buzzheap_newobj(), and the garbage
    * collector of the VM destroys them.
    */
   typedef union buzzobj_u* buzzobj_t;

   /**
    * Forward declaration of the Buzz VM.
    */
   struct buzzvm_s;

   /**
    * Create a Buzz object.
    * @param type The type of the Buzz object.
    * @return The created object.
    */
   extern buzzobj_t buzzobj_new(uint16_t type);

   /**
    * Destroys a Buzz object.
    * @param o The object to destroy.
    */
   extern void buzzobj_destroy(buzzobj_t* o);

   /**
    * Returns the hash of the passed Buzz object.
    * @param o The Buzz object to hash.
    * @return The calculated hash.
    */
   extern uint32_t buzzobj_hash(const buzzobj_t o);

   /**
    * Returns 1 if two Buzz objects are equal, 0 otherwise.
    * To be equal, two objects must have the same type: an integer is never
    * equal to a float. Numbers are compared by value. Tables and user data
    * are equal if they point to the same data (no deep check). Closures are
    * equal if they run the same code and share the same activation record.
    * Two strings are never equal, because string equality is not
    * implemented yet; use buzzobj_cmp() for strings.
    * @param a The first object.
    * @param b The second object.
    * @return 1 if two Buzz objects are equal, 0 otherwise.
    */
   extern int buzzobj_eq(const buzzobj_t a,
                         const buzzobj_t b);

   /**
    * Compares two Buzz objects.
    * Returns:
    * -1 if a  < b
    *  1 if a  > b
    *  0 if a == b
    * Nil is smaller than any other object, and two nils are equal.
    * Integers and floats are compared by value, also with each other.
    * Strings are compared with strcmp(). A number compared with a string
    * is first converted to a string.
    * A table is greater than any object that is not a table. Two tables,
    * or two user data, are compared by address.
    * Any other pair of objects, for example two closures, makes the
    * function print an error and abort the program.
    * @param a The first object.
    * @param b The second object.
    * @return -1, 0 or 1.
    */
   extern int buzzobj_cmp(const buzzobj_t a,
                          const buzzobj_t b);

   /**
    * C-closure to return the type of an object.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_type(struct buzzvm_s* vm);

   /**
    * C-closure to convert a float to int.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_int(struct buzzvm_s* vm);

   /**
    * C-closure to convert an int to float.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_float(struct buzzvm_s* vm);

   /**
    * C-closure to clone a Buzz object.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_clone(struct buzzvm_s* vm);

   /**
    * C-closure to return the size of a table.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_size(struct buzzvm_s* vm);

   /**
    * C-closure to loop through the elements of a table.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_foreach(struct buzzvm_s* vm);

   /**
    * C-closure to apply a function to all the elements of a table.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_map(struct buzzvm_s* vm);

   /**
    * C-closure to loop through the elements of a table and return an aggregated value.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_reduce(struct buzzvm_s* vm);

   /**
    * C-closure to loop through the elements of a table and return a new table with the elements that pass the filter.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzobj_filter(struct buzzvm_s* vm);

   /**
    * Serializes a Buzz object.
    * The data is appended to the given buffer. The buffer is treated as a
    * dynamic array of uint8_t.
    * @param buf The output buffer where the serialized data is appended.
    * @param data The data to serialize.
    */
   extern void buzzobj_serialize(buzzdarray_t buf,
                                 const buzzobj_t data);

   /**
    * Deserializes a Buzz object.
    * The data is read from the given buffer starting at the given position.
    * The buffer is treated as a dynamic array of uint8_t.
    * @param data The deserialized data of the element.
    * @param buf The input buffer where the serialized data is stored.
    * @param pos The position at which the data starts.
    * @param vm The Buzz VM data.
    * @return The new position in the buffer, or -1 in case of error.
    */
   extern int64_t buzzobj_deserialize(buzzobj_t* data,
                                      buzzdarray_t buf,
                                      uint32_t pos,
                                      struct buzzvm_s* vm);

   /**
    * Registers basic object methods into the virtual machine.
    * @param vm The Buzz VM data.
    * @return The new state of the VM.
    */
   extern int buzzobj_register(struct buzzvm_s* vm);
   
#ifdef __cplusplus
}
#endif

/**
 * Evaluates to 1 if the object is nil, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isnil(OBJ) ((OBJ)->o.type == BUZZTYPE_NIL)

/**
 * Evaluates to 1 if the object is an integer, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isint(OBJ) ((OBJ)->o.type == BUZZTYPE_INT)

/**
 * Evaluates to 1 if the object is a float, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isfloat(OBJ) ((OBJ)->o.type == BUZZTYPE_FLOAT)

/**
 * Evaluates to 1 if the object is an integer or a float, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isnumber(OBJ) (buzzobj_isint(OBJ) || buzzobj_isfloat(OBJ))

/**
 * Evaluates to 1 if the object is a string, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isstring(OBJ) ((OBJ)->o.type == BUZZTYPE_STRING)

/**
 * Evaluates to 1 if the object is a table, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_istable(OBJ) ((OBJ)->o.type == BUZZTYPE_TABLE)

/**
 * Evaluates to 1 if the object is a closure, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isclosure(OBJ) ((OBJ)->o.type == BUZZTYPE_CLOSURE)

/**
 * Evaluates to 1 if the object is user data, 0 otherwise.
 * @param OBJ The object.
 */
#define buzzobj_isuserdata(OBJ) ((OBJ)->o.type == BUZZTYPE_USERDATA)

/**
 * The value of an integer object.
 * The type is not checked.
 * @param OBJ The object.
 */
#define buzzobj_getint(OBJ) ((OBJ)->i.value)

/**
 * The value of a float object.
 * The type is not checked.
 * @param OBJ The object.
 */
#define buzzobj_getfloat(OBJ) ((OBJ)->f.value)

/**
 * The C string of a string object.
 * The type is not checked. The string belongs to the string manager of the
 * VM: do not modify or free it.
 * @param OBJ The object.
 */
#define buzzobj_getstring(OBJ) ((OBJ)->s.value.str)

/**
 * The C pointer of a user data object.
 * The type is not checked.
 * @param OBJ The object.
 * @bug The macro uses the member @c y, which does not exist, so any code
 * that uses it does not compile. The member should be @c u.
 */
#define buzzobj_getuserdata(OBJ) ((OBJ)->y.value)

#endif
