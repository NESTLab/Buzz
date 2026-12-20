#ifndef BUZZLINALG_H
#define BUZZLINALG_H

/**
 * @file buzzlinalg.h
 * @brief Fast linear algebra functions for scripts.
 */

#include <buzz/buzzvm.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * Registers the linear algebra functions of scripts.
    * They are in the table "mat":
    * @verbatim
       mat.rows(m)         -> int       number of rows
       mat.cols(m)         -> int       number of columns
       mat.new(r, c)       -> mat       zeroed r×c matrix
       mat.zero(r, c)      -> mat       same as mat.new(r, c)
       mat.all(r, c, x)    -> mat       r×c matrix filled with x
       mat.eye(n)          -> mat       n×n identity
       mat.get(m, i, j)    -> float     element access
       mat.set(m, i, j, v)              element write (in place)
       mat.add(A, B)       -> mat
       mat.sub(A, B)       -> mat
       mat.scale(A, s)     -> mat
       mat.mul(A, B)       -> mat
       mat.t(A)            -> mat       transpose
       mat.inv(A)          -> mat       inverse (LU)
       mat.chol(A)         -> mat       Cholesky lower factor
    * @endverbatim
    * @param vm The VM.
    * @return The VM state.
    */
   buzzvm_state buzzlinalg_register(buzzvm_t vm);

#ifdef __cplusplus
}
#endif

#endif /* BUZZLINALG_H */
