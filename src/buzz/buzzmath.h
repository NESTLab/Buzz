#ifndef BUZZMATH_H
#define BUZZMATH_H

/**
 * @file buzzmath.h
 * @brief Math functions for scripts.
 */

#include <buzz/buzzvm.h>

#ifdef __cplusplus
extern "C" {
#endif

   /**
    * Registers the math library in the VM.
    * Creates the global table @c math with the functions below, the
    * constant @c math.pi and the table @c math.rng of random number
    * functions. It also creates the random number generator of the VM and
    * seeds it with the current time.
    * @param vm The VM data.
    * @return The new state of the VM.
    */
   extern int buzzmath_register(buzzvm_t vm);

   /**
    * C-closure for math.abs(x): the absolute value of a number.
    * The result has the same type as @c x. A non-number argument causes a
    * type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_abs(buzzvm_t vm);

   /**
    * C-closure for math.floor(x): the largest integer not greater than @c x.
    * The result is an integer. A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_floor(buzzvm_t vm);

   /**
    * C-closure for math.ceil(x): the smallest integer not less than @c x.
    * The result is an integer. A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_ceil(buzzvm_t vm);

   /**
    * C-closure for math.round(x): @c x rounded to the nearest integer.
    * Halfway cases are rounded away from zero. The result is an integer. A
    * non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_round(buzzvm_t vm);

   /**
    * C-closure for math.log(x): the natural logarithm of @c x, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_log(buzzvm_t vm);

   /**
    * C-closure for math.log2(x): the base-2 logarithm of @c x, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_log2(buzzvm_t vm);

   /**
    * C-closure for math.log10(x): the base-10 logarithm of @c x, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_log10(buzzvm_t vm);

   /**
    * C-closure for math.exp(x): e raised to the power @c x, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_exp(buzzvm_t vm);

   /**
    * C-closure for math.sqrt(x): the square root of @c x, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_sqrt(buzzvm_t vm);

   /**
    * C-closure for math.sin(x): the sine of @c x (in radians), as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_sin(buzzvm_t vm);

   /**
    * C-closure for math.cos(x): the cosine of @c x (in radians), as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_cos(buzzvm_t vm);

   /**
    * C-closure for math.tan(x): the tangent of @c x (in radians), as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_tan(buzzvm_t vm);

   /**
    * C-closure for math.asin(x): the arc sine of @c x, in radians, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_asin(buzzvm_t vm);

   /**
    * C-closure for math.acos(x): the arc cosine of @c x, in radians, as a float.
    * A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_acos(buzzvm_t vm);

   /**
    * C-closure for math.atan(y,x): the arc tangent of y/x, in radians, as a float.
    * It takes two arguments and uses the signs of both to find the quadrant,
    * as atan2() in C. A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_atan(buzzvm_t vm);

   /**
    * C-closure for math.min(a,b): the smaller of two objects.
    * The objects are compared with buzzobj_cmp(). If one of them is nil, the
    * other is returned. If they are equal, @c a is returned.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_min(buzzvm_t vm);

   /**
    * C-closure for math.max(a,b): the larger of two objects.
    * The objects are compared with buzzobj_cmp(), so nil is smaller than any
    * other object. If they are equal, @c a is returned.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_max(buzzvm_t vm);

   /**
    * C-closure for math.rng.setseed(seed): sets the seed of the random number generator.
    * The seed must be an integer. The function returns nothing.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_rng_setseed(buzzvm_t vm);

   /**
    * C-closure for math.rng.uniform(): a uniformly distributed random number.
    * With no arguments, it returns any 32-bit integer.
    * With one argument @c max, it returns a number in [0,max].
    * With two arguments @c min and @c max, it returns a number in [min,max].
    * The result is an integer if all arguments are integers, a float
    * otherwise. A non-number argument causes a type error, and more than two
    * arguments cause an error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_rng_uniform(buzzvm_t vm);

   /**
    * C-closure for math.rng.gaussian(): a normally distributed random float.
    * With no arguments, the standard deviation is 1 and the mean is 0.
    * With one argument, the argument is the standard deviation and the mean
    * is 0. With two arguments, they are the standard deviation and the mean.
    * A non-number argument causes a type error, and more than two arguments
    * cause an error.
    * @param vm The VM data.
    * @return The updated VM state.
    * @bug With two arguments, the code reads the first argument again
    * instead of the second, so the mean is always equal to the standard
    * deviation.
    */
   extern int buzzmath_rng_gaussian(buzzvm_t vm);

   /**
    * C-closure for math.rng.exponential(mean): an exponentially distributed random float.
    * The argument is the mean. A non-number argument causes a type error.
    * @param vm The VM data.
    * @return The updated VM state.
    */
   extern int buzzmath_rng_exponential(buzzvm_t vm);

#ifdef __cplusplus
}
#endif


#endif
