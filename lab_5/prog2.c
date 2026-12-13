#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef float (*deriv_fn)(float, float);
typedef int *(*sort_fn)(int *);

static int load_lib(const char *path, void **handle, deriv_fn *deriv, sort_fn *sort) {
    if (*handle) {
        if (dlclose(*handle) != 0) fprintf(stderr, "dlclose: %s\n", dlerror());
        *handle = NULL;
    }
    void *h = dlopen(path, RTLD_LAZY);
    if (!h) {
        fprintf(stderr, "dlopen(%s): %s\n", path, dlerror());
        return -1;
    }
    dlerror();
    *(void **)deriv = dlsym(h, "Derivative");
    const char *err = dlerror();
    if (err) {
        fprintf(stderr, "dlsym(Derivative): %s\n", err);
        dlclose(h);
        return -1;
    }
    *(void **)sort = dlsym(h, "Sort");
    err = dlerror();
    if (err) {
        fprintf(stderr, "dlsym(Sort): %s\n", err);
        dlclose(h);
        return -1;
    }
    *handle = h;
    return 0;
}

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
#ifdef __APPLE__
    const char *libs[2] = {"./libimpl1.dylib", "./libimpl2.dylib"};
#else
    const char *libs[2] = {"./libimpl1.so", "./libimpl2.so"};
#endif
    void *handle = NULL;
    deriv_fn deriv = NULL;
    sort_fn sort = NULL;
    int idx = 0;

    if (load_lib(libs[idx], &handle, &deriv, &sort) != 0) return 1;
    printf("PID: %d\n", getpid());

    char line[1024];
    while (fgets(line, sizeof(line), stdin) != NULL) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) continue;

        int cmd = 0, off = 0;
        if (sscanf(p, "%d%n", &cmd, &off) != 1 ||
            (p[off] && !isspace((unsigned char)p[off]))) {
            printf("Commands: 0 | 1 A deltaX | 2 a1 a2 ...\n");
            continue;
        }
        p += off;

        if (cmd == 0) {
            idx = 1 - idx;
            if (load_lib(libs[idx], &handle, &deriv, &sort) != 0) return 1;
            printf("Loaded %s\n", libs[idx]);
        } else if (cmd == 1) {
            float a = 0.0f, dx = 0.0f;
            if (sscanf(p, "%f %f", &a, &dx) != 2 || dx == 0.0f) {
                fprintf(stderr, "Usage: 1 A deltaX (deltaX != 0)\n");
                continue;
            }
            printf("Derivative = %.6f\n", deriv(a, dx));
        } else if (cmd == 2) {
            int *arr = read_array(p);
            if (!arr) {
                fprintf(stderr, "Usage: 2 a1 a2 ...\n");
                continue;
            }
            sort(arr);
            for (int i = 1; i <= arr[0]; i++) {
                printf("%d%c", arr[i], i == arr[0] ? '\n' : ' ');
            }
            free(arr);
        } else {
            printf("Commands: 0 | 1 A deltaX | 2 a1 a2 ...\n");
        }
    }
    if (handle && dlclose(handle) != 0) fprintf(stderr, "dlclose: %s\n", dlerror());
    return 0;
}
