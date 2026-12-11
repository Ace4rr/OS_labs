#include <math.h>
#include "contracts.h"

float Derivative(float A, float deltaX) {
    if (deltaX == 0.0f) return NAN;
    return (cosf(A + deltaX) - cosf(A - deltaX)) / (2.0f * deltaX);
}

static void quicksort(int *a, int low, int high) {
    if (low >= high) return;
    int pivot = a[low + (high - low) / 2];
    int i = low - 1;
    int j = high + 1;
    while (1) {
        do { i++; } while (a[i] < pivot);
        do { j--; } while (a[j] > pivot);
        if (i >= j) break;
        int tmp = a[i];
        a[i] = a[j];
        a[j] = tmp;
    }
    quicksort(a, low, j);
    quicksort(a, j + 1, high);
}

int *Sort(int *array) {
    if (!array || array[0] <= 1) return array;
    quicksort(array, 1, array[0]);
    return array;
}
