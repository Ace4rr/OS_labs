#include <math.h>
#include "contracts.h"

float Derivative(float A, float deltaX) {
    if (deltaX == 0.0f) return NAN;
    return (cosf(A + deltaX) - cosf(A)) / deltaX;
}

int *Sort(int *array) {
    if (!array || array[0] <= 1) return array;
    int n = array[0];
    for (int i = 1; i < n; i++) {
        int swapped = 0;
        for (int j = 1; j <= n - i; j++) {
            if (array[j] > array[j + 1]) {
                int tmp = array[j];
                array[j] = array[j + 1];
                array[j + 1] = tmp;
                swapped = 1;
            }
        }
        if (!swapped) break;
    }
    return array;
}
