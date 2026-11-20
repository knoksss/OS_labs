#include "contract.h"
#include <math.h>

/* Forward difference; Euclid's algorithm. */
float Derivative(float A, float deltaX) {
    if (!isfinite(A) || !isfinite(deltaX) || deltaX == 0.0f) return NAN;
    return (cosf(A + deltaX) - cosf(A)) / deltaX;
}

int GCF(int A, int B) {
    if (A <= 0 || B <= 0) return 0;
    while (B != 0) {
        int remainder = A % B;
        A = B;
        B = remainder;
    }
    return A;
}
