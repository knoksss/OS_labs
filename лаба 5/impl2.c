#include "contract.h"
#include <math.h>

/* Central difference; trial of all possible divisors in descending order. */
float Derivative(float A, float deltaX) {
    if (!isfinite(A) || !isfinite(deltaX) || deltaX == 0.0f) return NAN;
    return (cosf(A + deltaX) - cosf(A - deltaX)) / (2.0f * deltaX);
}

int GCF(int A, int B) {
    if (A <= 0 || B <= 0) return 0;
    int limit = A < B ? A : B;
    for (int d = limit; d >= 1; --d)
        if (A % d == 0 && B % d == 0) return d;
    return 1;
}
