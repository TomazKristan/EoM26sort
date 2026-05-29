/*
 * bench.cpp — reproducible benchmark for EoM26sort.
 *
 * Compiles against EoM26sort.c plus pdqsort.h (Orson Peters) for comparison.
 * Reports best-of-N times across a fixed set of input patterns and sizes.
 *
 * Build:
 *   g++ -O2 -std=c++17 bench.cpp EoM26sort.c -o bench
 *
 * (pdqsort.h must be downloaded separately from https://github.com/orlp/pdqsort
 * and placed alongside this file. Not bundled here for license clarity.)
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <random>
#include <algorithm>
#include "pdqsort.h"
#include "EoM26sort.h"

using clk = std::chrono::high_resolution_clock;

static double timeit(void (*fn)(int*,int), int *a, int n) {
    auto t = clk::now();
    fn(a, n);
    auto e = clk::now();
    return std::chrono::duration<double, std::milli>(e - t).count();
}
static void pdq_w(int *a, int n) { pdqsort(a, a + n); }
static void std_w(int *a, int n) { std::sort(a, a + n); }
static int verify(int *a, int n) {
    for (int i = 1; i < n; i++) if (a[i-1] > a[i]) return 0;
    return 1;
}

static void make_random_K(int *a, int n, uint64_t s, int K) {
    std::mt19937 r(s);
    for (int i = 0; i < n; i++) a[i] = (int)(r() % K);
}
static void make_sorted(int *a, int n)  { for (int i = 0; i < n; i++) a[i] = i; }
static void make_reverse(int *a, int n) { for (int i = 0; i < n; i++) a[i] = n - i; }
static void make_organpipe(int *a, int n) {
    for (int i = 0; i < n/2; i++) a[i] = i;
    for (int i = n/2; i < n; i++) a[i] = n - i;
}
static void make_almost_sorted(int *a, int n, uint64_t s) {
    for (int i = 0; i < n; i++) a[i] = i;
    std::mt19937 r(s);
    int swaps = n / 100;
    for (int x = 0; x < swaps; x++) {
        int i = r() % n, j = r() % n;
        int t = a[i]; a[i] = a[j]; a[j] = t;
    }
}

struct Run {
    const char *desc;
    void (*gen)(int*, int, uint64_t);
    int K;  /* 0 means N/A */
};

int main() {
    const int N = 1000000;
    const int REPS = 11;
    int *base = (int*)malloc(N * sizeof(int));
    int *buf  = (int*)malloc(N * sizeof(int));

    Run runs[] = {
        {"random K=4",        [](int*a,int n,uint64_t s){ make_random_K(a, n, s, 4); },     4},
        {"random K=256",      [](int*a,int n,uint64_t s){ make_random_K(a, n, s, 256); },   256},
        {"random K=10K",      [](int*a,int n,uint64_t s){ make_random_K(a, n, s, 10000); }, 10000},
        {"random K=2^30",     [](int*a,int n,uint64_t s){ make_random_K(a, n, s, (int)(1u<<30)); }, (int)(1u<<30)},
        {"sorted",            [](int*a,int n,uint64_t  ){ make_sorted(a, n); }, 0},
        {"reverse",           [](int*a,int n,uint64_t  ){ make_reverse(a, n); }, 0},
        {"organ-pipe",        [](int*a,int n,uint64_t  ){ make_organpipe(a, n); }, 0},
        {"99% sorted",        [](int*a,int n,uint64_t s){ make_almost_sorted(a, n, s); }, 0},
    };
    int nruns = sizeof(runs)/sizeof(runs[0]);

    void (*sorters[])(int*, int) = { EoM26sort, pdq_w, std_w };
    const char *snames[] = { "EoM26sort", "pdqsort", "std::sort" };

    printf("n = %d, best of %d (ms)\n\n", N, REPS);
    printf("%-18s%14s%14s%14s\n", "input", "EoM26sort", "pdqsort", "std::sort");
    printf("------------------+-------------+-------------+-------------\n");

    for (int r = 0; r < nruns; r++) {
        runs[r].gen(base, N, 0xABCDEF);
        printf("%-18s", runs[r].desc);
        for (int s = 0; s < 3; s++) {
            double best = 1e18;
            for (int rep = 0; rep < REPS; rep++) {
                memcpy(buf, base, N * sizeof(int));
                double t = timeit(sorters[s], buf, N);
                if (!verify(buf, N)) { printf("    WRONG!  "); best = -1; break; }
                if (t < best) best = t;
            }
            if (best < 0) continue;
            printf("%13.3f", best);
        }
        printf("\n");
    }

    /* Correctness sweep */
    printf("\nCorrectness: 10,000 randomized trials...\n");
    std::mt19937 rng(20260601);
    int fails = 0;
    for (int trial = 0; trial < 10000; trial++) {
        int n = 1 + (rng() % 5000);
        int kmax = 1 + (rng() % 100000);
        int *a = (int*)malloc(n*sizeof(int));
        int *b = (int*)malloc(n*sizeof(int));
        int pat = rng() % 5;
        switch (pat) {
            case 0: for (int i=0;i<n;i++) a[i] = (int)(rng() % kmax); break;
            case 1: for (int i=0;i<n;i++) a[i] = i; break;
            case 2: for (int i=0;i<n;i++) a[i] = n-i; break;
            case 3: for (int i=0;i<n;i++) a[i] = (int)(rng() % kmax) - (int)(kmax/2); break;
            case 4: for (int i=0;i<n;i++) a[i] = (i<n/2) ? i : (n-i); break;
        }
        memcpy(b, a, n*sizeof(int));
        EoM26sort(a, n);
        std::sort(b, b + n);
        for (int i = 0; i < n; i++) if (a[i] != b[i]) { fails++; break; }
        free(a); free(b);
    }
    printf("Correctness: 10,000 trials, %d failures.\n", fails);

    free(base); free(buf);
    return 0;
}
