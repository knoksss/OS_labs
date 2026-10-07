#include <errno.h>
#include <stddef.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <time.h>
#include <unistd.h>
typedef pthread_t HANDLE;
typedef pthread_mutex_t CRITICAL_SECTION;
typedef pthread_cond_t CONDITION_VARIABLE;
#define InitializeCriticalSection(p) pthread_mutex_init((p), NULL)
#define DeleteCriticalSection(p) pthread_mutex_destroy(p)
#define InitializeConditionVariable(p) pthread_cond_init((p), NULL)
#define EnterCriticalSection(p) pthread_mutex_lock(p)
#define LeaveCriticalSection(p) pthread_mutex_unlock(p)
#define SleepConditionVariableCS(c, m, timeout) pthread_cond_wait((c), (m))
#define WakeConditionVariable(p) pthread_cond_signal(p)
#define WakeAllConditionVariable(p) pthread_cond_broadcast(p)
#define GetCurrentProcessId() getpid()
static void sleep_ms(size_t ms) {
    struct timespec delay = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    while (nanosleep(&delay, &delay) == -1 && errno == EINTR) {}
}
#define Sleep(ms) sleep_ms(ms)
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The main thread is worker 0; --threads limits the total computing threads. */
typedef struct Solver Solver;
typedef struct {
    Solver *solver;
    size_t id;
} Worker;

struct Solver {
    double *a;
    size_t n, stride, pivot, count;
    HANDLE *handles;
    Worker *workers;
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE start, done;
    unsigned generation;
    size_t finished;
    int stop;
};

static double seconds_now(void);

static void eliminate(Solver *s, size_t id) {
    size_t k = s->pivot;
    const double *pivot_row = s->a + k * s->stride;
    for (size_t i = k + 1 + id; i < s->n; i += s->count) {
        double *row = s->a + i * s->stride;
        double factor = row[k] / pivot_row[k];
        row[k] = 0.0;
        for (size_t j = k + 1; j <= s->n; ++j)
            row[j] -= factor * pivot_row[j];
    }
}

#ifdef _WIN32
static DWORD WINAPI worker_main(void *arg) {
#else
static void *worker_main(void *arg) {
#endif
    Worker *w = (Worker *)arg;
    Solver *s = w->solver;
    unsigned seen = 0;
    for (;;) {
        EnterCriticalSection(&s->lock);
        while (!s->stop && s->generation == seen)
            SleepConditionVariableCS(&s->start, &s->lock, INFINITE);
        if (s->stop) {
            LeaveCriticalSection(&s->lock);
            break;
        }
        seen = s->generation;
        LeaveCriticalSection(&s->lock);

        eliminate(s, w->id);

        EnterCriticalSection(&s->lock);
        if (++s->finished == s->count - 1)
            WakeConditionVariable(&s->done);
        LeaveCriticalSection(&s->lock);
    }
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static void close_pool(Solver *s, size_t created) {
    EnterCriticalSection(&s->lock);
    s->stop = 1;
    WakeAllConditionVariable(&s->start);
    LeaveCriticalSection(&s->lock);
    for (size_t i = 0; i < created; ++i) {
#ifdef _WIN32
        WaitForSingleObject(s->handles[i], INFINITE);
        CloseHandle(s->handles[i]);
#else
        pthread_join(s->handles[i], NULL);
#endif
    }
    DeleteCriticalSection(&s->lock);
#ifndef _WIN32
    pthread_cond_destroy(&s->start);
    pthread_cond_destroy(&s->done);
#endif
    free(s->handles);
    free(s->workers);
}

/* Return 0 on success, 1 for singular matrix, 2 for a thread error. */
static int solve(double *a, size_t n, size_t requested, double *x,
                 size_t hold_ms, double *hold_seconds) {
    Solver s = {0};
    s.a = a;
    s.n = n;
    s.stride = n + 1;
    s.count = requested < n ? requested : n;
    InitializeCriticalSection(&s.lock);
    InitializeConditionVariable(&s.start);
    InitializeConditionVariable(&s.done);
    s.handles = calloc(s.count - 1, sizeof(*s.handles));
    s.workers = calloc(s.count - 1, sizeof(*s.workers));
    if (s.count > 1 && (!s.handles || !s.workers)) {
        close_pool(&s, 0);
        return 2;
    }
    size_t created = 0;
    for (size_t i = 1; i < s.count; ++i) {
        s.workers[i - 1] = (Worker){&s, i};
#ifdef _WIN32
        s.handles[i - 1] = CreateThread(NULL, 0, worker_main,
                                         &s.workers[i - 1], 0, NULL);
        int failed = !s.handles[i - 1];
#else
        int failed = pthread_create(&s.handles[i - 1], NULL, worker_main,
                                    &s.workers[i - 1]) != 0;
#endif
        if (failed) {
            close_pool(&s, created);
            return 2;
        }
        ++created;
    }
    if (hold_ms) {
        double hold_start = seconds_now();
        Sleep(hold_ms);
        *hold_seconds = seconds_now() - hold_start;
    }

    int result = 0;
    for (size_t k = 0; k < n; ++k) {
        size_t best = k;
        for (size_t i = k + 1; i < n; ++i)
            if (fabs(a[i * s.stride + k]) > fabs(a[best * s.stride + k]))
                best = i;
        double scale = 0.0;
        for (size_t j = k; j < n; ++j)
            if (fabs(a[best * s.stride + j]) > scale)
                scale = fabs(a[best * s.stride + j]);
        if (scale == 0.0 || fabs(a[best * s.stride + k]) <= 1e-12 * scale) {
            result = 1;
            break;
        }
        if (best != k) {
            for (size_t j = 0; j <= n; ++j) {
                double tmp = a[k * s.stride + j];
                a[k * s.stride + j] = a[best * s.stride + j];
                a[best * s.stride + j] = tmp;
            }
        }
        s.pivot = k;
        if (s.count > 1) {
            EnterCriticalSection(&s.lock);
            s.finished = 0;
            ++s.generation;
            WakeAllConditionVariable(&s.start);
            LeaveCriticalSection(&s.lock);
        }
        eliminate(&s, 0);
        if (s.count > 1) {
            EnterCriticalSection(&s.lock);
            while (s.finished != s.count - 1)
                SleepConditionVariableCS(&s.done, &s.lock, INFINITE);
            LeaveCriticalSection(&s.lock);
        }
    }
    if (!result) {
        for (size_t i = n; i-- > 0;) {
            double rhs = a[i * s.stride + n];
            for (size_t j = i + 1; j < n; ++j)
                rhs -= a[i * s.stride + j] * x[j];
            x[i] = rhs / a[i * s.stride + i];
        }
    }
    close_pool(&s, created);
    return result;
}

static int positive_size(const char *s, size_t *out) {
    char *end;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno || !*s || *end || *s == '-' || v == 0 || v > SIZE_MAX)
        return 0;
    *out = (size_t)v;
    return 1;
}

static double seconds_now(void) {
#ifdef _WIN32
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
#endif
}

static void usage(const char *program) {
    fprintf(stderr,
            "Usage: %s --threads T (--input FILE | --generate N) [--repeats R] [--hold-ms M]\n"
            "Input: N, followed by N rows of N coefficients and one right-hand side.\n",
            program);
}

int main(int argc, char **argv) {
    size_t threads = 0, n = 0, repeats = 1, hold_ms = 0;
    const char *input = NULL;
    int generated = 0;
    for (int i = 1; i < argc; ++i) {
        if (i + 1 >= argc) { usage(argv[0]); return 1; }
        const char *value = argv[++i];
        if (!strcmp(argv[i - 1], "--threads")) {
            if (!positive_size(value, &threads) || threads > 256) { usage(argv[0]); return 1; }
        } else if (!strcmp(argv[i - 1], "--input")) {
            input = value;
        } else if (!strcmp(argv[i - 1], "--generate")) {
            if (!positive_size(value, &n)) { usage(argv[0]); return 1; }
            generated = 1;
        } else if (!strcmp(argv[i - 1], "--repeats")) {
            if (!positive_size(value, &repeats)) { usage(argv[0]); return 1; }
        } else if (!strcmp(argv[i - 1], "--hold-ms")) {
            if (!positive_size(value, &hold_ms) || hold_ms > 60000) { usage(argv[0]); return 1; }
        } else { usage(argv[0]); return 1; }
    }
    if (!threads || (input != NULL) == generated) { usage(argv[0]); return 1; }

    FILE *f = NULL;
    if (input) {
        f = fopen(input, "r");
        if (!f || fscanf(f, "%zu", &n) != 1 || !n) {
            fprintf(stderr, "Cannot read matrix size from %s\n", input);
            if (f) fclose(f);
            return 1;
        }
    }
    if (n == SIZE_MAX || n > (SIZE_MAX / sizeof(double)) / (n + 1)) {
        fprintf(stderr, "Matrix is too large\n");
        if (f) fclose(f);
        return 1;
    }
    size_t cells = n * (n + 1);
    double *original = malloc(cells * sizeof(double));
    double *working = malloc(cells * sizeof(double));
    double *x = malloc(n * sizeof(double));
    if (!original || !working || !x) {
        fprintf(stderr, "Not enough memory\n");
        if (f) fclose(f);
        free(original); free(working); free(x);
        return 1;
    }
    if (f) {
        for (size_t i = 0; i < cells; ++i)
            if (fscanf(f, "%lf", &original[i]) != 1 || !isfinite(original[i])) {
                fprintf(stderr, "Expected %zu finite matrix values\n", cells);
                fclose(f); free(original); free(working); free(x);
                return 1;
            }
        fclose(f);
    } else {
        /* Strict row diagonal dominance gives a reproducible system with x = 1. */
        for (size_t i = 0; i < n; ++i) {
            double sum_abs = 0.0, rhs = 0.0;
            for (size_t j = 0; j < n; ++j) {
                unsigned v = (unsigned)(((uint64_t)(i + 1) * 1664525u +
                                         (uint64_t)(j + 1) * 1013904223u) % 101);
                double a = i == j ? 0.0 : ((double)v - 50.0) / 100.0;
                original[i * (n + 1) + j] = a;
                sum_abs += fabs(a);
                rhs += a;
            }
            original[i * (n + 1) + i] = sum_abs + 1.0;
            original[i * (n + 1) + n] = rhs + sum_abs + 1.0;
        }
    }

    printf("pid=%lu n=%zu threads=%zu repeats=%zu\n", (unsigned long)GetCurrentProcessId(),
           n, threads < n ? threads : n, repeats);
    fflush(stdout);
    double elapsed = 0.0;
    for (size_t r = 0; r < repeats; ++r) {
        memcpy(working, original, cells * sizeof(double));
        double start = seconds_now();
        double held = 0.0;
        int status = solve(working, n, threads, x, r == 0 ? hold_ms : 0, &held);
        elapsed += seconds_now() - start - held;
        if (status) {
            fprintf(stderr, "%s\n", status == 1 ? "Matrix is singular or nearly singular"
                                                  : "Cannot create worker threads");
            free(original); free(working); free(x);
            return 2;
        }
    }
    double max_residual = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double lhs = 0.0;
        for (size_t j = 0; j < n; ++j)
            lhs += original[i * (n + 1) + j] * x[j];
        double residual = fabs(lhs - original[i * (n + 1) + n]);
        if (residual > max_residual) max_residual = residual;
    }
    printf("time_seconds=%.9f max_residual=%.3e\n", elapsed / repeats, max_residual);
    if (input)
        for (size_t i = 0; i < n; ++i)
            printf("x[%zu]=%.12g\n", i + 1, x[i]);
    else {
        double max_error = 0.0;
        for (size_t i = 0; i < n; ++i)
            if (fabs(x[i] - 1.0) > max_error) max_error = fabs(x[i] - 1.0);
        printf("max_error_vs_one=%.3e\n", max_error);
    }
    free(original); free(working); free(x);
    return 0;
}
