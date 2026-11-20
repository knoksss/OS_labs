#ifndef CONTRACT_H
#define CONTRACT_H

#if defined(_WIN32) && defined(BUILD_LIBRARY)
#define LIB_API __declspec(dllexport)
#else
#define LIB_API
#endif

LIB_API float Derivative(float A, float deltaX);
LIB_API int GCF(int A, int B);

typedef float (*DerivativeFn)(float, float);
typedef int (*GCFFn)(int, int);

#endif
