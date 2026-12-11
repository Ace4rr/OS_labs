#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "contracts.h"

static int *read_array(const char *p) {
    int cap = 16, n = 0;
    int *arr = malloc((size_t)(cap + 1) * sizeof(int));
    if (!arr) {
        perror("malloc");
        return NULL;
    }
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        errno = 0;
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p || (*end && !isspace((unsigned char)*end)) ||
            errno == ERANGE || v < INT_MIN || v > INT_MAX) {
            fprintf(stderr, "Invalid integer in array\n");
            free(arr);
            return NULL;
        }
        if (n == cap) {
            cap *= 2;
            int *tmp = realloc(arr, (size_t)(cap + 1) * sizeof(int));
            if (!tmp) {
                perror("realloc");
                free(arr);
                return NULL;
            }
            arr = tmp;
        }
        arr[++n] = (int)v;
        p = end;
    }
    if (n == 0) {
        free(arr);
        return NULL;
    }
    arr[0] = n;
    return arr;
}

int main(void) {
    printf("PID: %d\n", getpid());
    char line[1024];
    while (fgets(line, sizeof(line), stdin) != NULL) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) continue;

        int cmd = 0, off = 0;
        if (sscanf(p, "%d%n", &cmd, &off) != 1 ||
            (p[off] && !isspace((unsigned char)p[off]))) {
            printf("Commands: 1 A deltaX | 2 a1 a2 ...\n");
            continue;
        }
        p += off;

        if (cmd == 1) {
            float a = 0.0f, dx = 0.0f;
            if (sscanf(p, "%f %f", &a, &dx) != 2 || dx == 0.0f) {
                fprintf(stderr, "Usage: 1 A deltaX (deltaX != 0)\n");
                continue;
            }
            printf("Derivative = %.6f\n", Derivative(a, dx));
        } else if (cmd == 2) {
            int *arr = read_array(p);
            if (!arr) {
                fprintf(stderr, "Usage: 2 a1 a2 ...\n");
                continue;
            }
            Sort(arr);
            for (int i = 1; i <= arr[0]; i++) {
                printf("%d%c", arr[i], i == arr[0] ? '\n' : ' ');
            }
            free(arr);
        } else {
            printf("Commands: 1 A deltaX | 2 a1 a2 ...\n");
        }
    }
    return 0;
}
