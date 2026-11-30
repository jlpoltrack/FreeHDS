// HOT marks a function in a size-optimised (-Os) file that keeps the speed of the old -O3 build (CMakeLists.txt,
// "Optimisation"). Only GCC for ARM has it; the host builds ignore it.
#ifndef HOT_H
#define HOT_H

#if defined(__arm__) && defined(__GNUC__) && !defined(__clang__)
#define HOT __attribute__((optimize("O3")))
#else
#define HOT
#endif

#endif
