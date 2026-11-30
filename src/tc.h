// Thermocouple reference functions (NIST ITS-90, SRD 60) for types K, J, T and E: the EMF of a junction at a
// temperature, and the temperature of an EMF. Pure C, no hardware: host-tested (tests/test_tc.c).
#ifndef TC_H
#define TC_H

#include <stdbool.h>

enum tc_type { TC_K, TC_J, TC_T, TC_E, TC_TYPES };

const char *tc_type_name(enum tc_type t);  // "K", "J", "T", "E"
// The EMF in mV of a junction at C degrees against 0 degC, from NIST's reference polynomials; C is clamped to the
// type's range (K -270..1372, J -210..1200, T -270..400, E -270..1000)
double tc_emf_mv(enum tc_type t, double c);
bool tc_range_c(enum tc_type t, double *lo, double *hi);
// The inverse of tc_emf_mv by bracketed Newton steps on the same polynomials, to 1e-5 degC; false outside the range
bool tc_temp_c(enum tc_type t, double mv, double *c);
double tc_exp(double x);  // exp() without libm: the type K polynomial's Gaussian term (x from -700)

#endif
