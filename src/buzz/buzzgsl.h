#ifndef BUZZGSL_H
#define BUZZGSL_H

/**
 * @file buzzgsl.h
 * @brief Matrix functions for scripts, based on the GNU Scientific Library.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <buzz/buzzutils.h>
#include <gsl/gsl_matrix.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * Returns the GSL matrix held by a Buzz matrix.
    * The matrix still belongs to the Buzz object: do not free it.
    * @param t_vm The VM.
    * @param t_obj The Buzz matrix.
    * @return The matrix, or NULL if the object is not a matrix (the VM is then in a type error).
    */
   gsl_matrix* buzzgsl_togsl(buzzvm_t  t_vm,
                             buzzobj_t t_obj);

   /**
    * Wraps a GSL matrix in a new Buzz matrix.
    * The Buzz object takes the matrix over, without copying it, and frees it when the
    * garbage collector destroys the object.
    * @param t_vm The VM.
    * @param mat The matrix, allocated with gsl_matrix_alloc().
    * @return The new Buzz matrix.
    */
   buzzobj_t buzzgsl_fromgsl(buzzvm_t          t_vm,
                             const gsl_matrix* mat);

#ifdef __cplusplus
}
#endif

#endif // BUZZGSL_H
