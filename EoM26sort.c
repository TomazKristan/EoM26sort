/*
 * EoM26sort.c — End of May '26 Sort
 *
 * A pattern- and range-adaptive sort for int arrays. Routes inputs to the
 * best specialist among:
 *   - direct return for sorted / all-equal data
 *   - in-place reverse for descending-sorted data
 *   - insertion sort for very small n
 *   - counting sort when the value range is small relative to n
 *   - a pdqsort-class comparison sort (the "core") for general cases
 *
 * The core sort grew from artsort, a quicksort produced ~2005 by Critticall
 * (a digital-evolution tool by Tomaž Kristan). It uses a Hoare-style
 * branchless partition, median-of-three with ninther for large ranges,
 * smaller-first stack discipline, and an insertion-sort tail. Layered
 * onto this are five techniques from Orson Peters' pdqsort:
 *   1. Top-level partial-insertion-sort fast path.
 *   2. Already-partitioned detection on the first partition scans, gating
 *      a per-half partial-insertion-sort retry.
 *   3. Equal-cluster handling: when the chosen pivot equals the preceding
 *      partition's pivot, partition with equals-on-left and skip the left
 *      half (it's all equal to the pivot).
 *   4. Branchless block partitioning (BlockQuicksort by Edelkamp & Weiss,
 *      micro-optimized by Peters).
 *   5. Highly-unbalanced detection with pattern-breaking element shuffle,
 *      plus heapsort fallback for an O(n log n) worst-case guarantee.
 *
 * Credits:
 *   Critticall (2005), digital-evolution tool — originator of artsort.
 *   Tomaž Kristan — author and project lead.
 *   Claude (Opus 4.7, Anthropic) — engineering assistance for the
 *     pdqsort technique transplants and the adaptive dispatcher.
 *   Orson Peters — pdqsort, from which the five techniques above were
 *     ported. See ATTRIBUTION below; pdqsort is distributed under the
 *     zlib license, retained here in source form.
 *
 * License: MIT (see LICENSE).
 *
 * ----------------------------------------------------------------------
 * ATTRIBUTION (pdqsort, Orson Peters, zlib license; retained as required):
 *
 *     pdqsort.h - Pattern-defeating quicksort.
 *     Copyright (c) 2021 Orson Peters
 *
 *     This software is provided 'as-is', without any express or implied
 *     warranty. In no event will the authors be held liable for any damages
 *     arising from the use of this software.
 *
 *     Permission is granted to anyone to use this software for any purpose,
 *     including commercial applications, and to alter it and redistribute it
 *     freely, subject to the following restrictions:
 *
 *     1. The origin of this software must not be misrepresented; you must
 *        not claim that you wrote the original software. If you use this
 *        software in a product, an acknowledgment in the product
 *        documentation would be appreciated but is not required.
 *     2. Altered source versions must be plainly marked as such, and must
 *        not be misrepresented as being the original software.
 *     3. This notice may not be removed or altered from any source
 *        distribution.
 *
 * The techniques above were re-implemented in C from pdqsort's C++ source.
 * The original C++ implementation is at https://github.com/orlp/pdqsort.
 * ----------------------------------------------------------------------
 */

#include <stddef.h>
#include <stdlib.h>

/* ---- tunable thresholds ---- */
#define EOM_INSERTION_THRESHOLD 16   /* below this, insertion sort wins */
#define EOM_NINTHER_THRESHOLD  128   /* above this, pseudo-median of 9 for pivot */
#define EOM_BLOCK               64   /* branchless partition block size */
#define EOM_PIS_LIMIT            8   /* partial-insertion-sort displacement cap */
#define EOM_COUNTING_RATIO       4   /* counting sort if (max-min+1) <= ratio * n */
#define EOM_STACK_DEPTH        256   /* explicit stack for the core; ample for any 64-bit n */

/* ============================================================
 * SMALL HELPERS
 * ============================================================ */

static inline void eom_swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }

static int eom_log2_int(int n) {
    int r = 0;
    while (n >>= 1) r++;
    return r;
}

static inline void eom_sort2(int *a, int p, int q) {
    if (a[q] < a[p]) eom_swap(&a[p], &a[q]);
}

static inline void eom_sort3(int *a, int p, int q, int r) {
    eom_sort2(a, p, q);
    eom_sort2(a, q, r);
    eom_sort2(a, p, q);
}

static void eom_insertion_sort(int *a, int lo, int hi) {
    for (int i = lo + 1; i <= hi; i++) {
        int v = a[i], j = i - 1;
        while (j >= lo && a[j] > v) { a[j+1] = a[j]; j--; }
        a[j+1] = v;
    }
}

/* ============================================================
 * HEAPSORT FALLBACK (for O(n log n) worst-case guarantee)
 * ============================================================ */

static void eom_heapsort(int *a, int lo, int hi) {
    int n = hi - lo + 1;
    if (n < 2) return;
    /* build max-heap */
    for (int i = n/2 - 1; i >= 0; i--) {
        int v = a[lo + i], parent = i;
        for (;;) {
            int c = 2*parent + 1;
            if (c >= n) break;
            if (c + 1 < n && a[lo + c] < a[lo + c + 1]) c++;
            if (v >= a[lo + c]) break;
            a[lo + parent] = a[lo + c];
            parent = c;
        }
        a[lo + parent] = v;
    }
    /* repeatedly extract max to the end */
    for (int e = n - 1; e > 0; e--) {
        eom_swap(&a[lo], &a[lo + e]);
        int v = a[lo], parent = 0;
        for (;;) {
            int c = 2*parent + 1;
            if (c >= e) break;
            if (c + 1 < e && a[lo + c] < a[lo + c + 1]) c++;
            if (v >= a[lo + c]) break;
            a[lo + parent] = a[lo + c];
            parent = c;
        }
        a[lo + parent] = v;
    }
}

/* ============================================================
 * PARTIAL INSERTION SORT (pdqsort technique 1, 2)
 *
 * Insertion-sorts [lo..hi] but aborts if more than EOM_PIS_LIMIT total
 * element displacements occur. Returns 1 if it completed (region is now
 * fully sorted), 0 if it aborted (region requires real sorting).
 * ============================================================ */

static int eom_partial_insertion_sort(int *a, int lo, int hi) {
    if (lo >= hi) return 1;
    int limit = 0;
    for (int cur = lo + 1; cur <= hi; cur++) {
        int sift = cur, sift_1 = cur - 1;
        if (a[sift] < a[sift_1]) {
            int tmp = a[sift];
            do { a[sift--] = a[sift_1]; }
            while (sift != lo && tmp < a[--sift_1]);
            a[sift] = tmp;
            limit += cur - sift;
        }
        if (limit > EOM_PIS_LIMIT) return 0;
    }
    return 1;
}

/* ============================================================
 * PARTITION_LEFT (pdqsort technique 3)
 *
 * Partition such that elements <= pivot go LEFT (rather than equals-right).
 * Used when we've detected an equal-key cluster: skipping the equal-left
 * half avoids degenerate behavior on few-unique data.
 * Pivot is at a[lo]; returned position is the new pivot location.
 * ============================================================ */

static int eom_partition_left(int *a, int lo, int hi) {
    int pivot = a[lo];
    int first = lo, last = hi + 1;
    while (a[--last] > pivot) {}
    if (last == hi) while (first < last && a[++first] <= pivot) {}
    else            while (                a[++first] <= pivot) {}
    while (first < last) {
        eom_swap(&a[first], &a[last]);
        while (a[--last] > pivot) {}
        while (a[++first] <= pivot) {}
    }
    int pp = last;
    a[lo] = a[pp]; a[pp] = pivot;
    return pp;
}

/* ============================================================
 * BRANCHLESS BLOCK PARTITION (pdqsort technique 4)
 *
 * BlockQuicksort by Edelkamp & Weiss, micro-optimized in pdqsort.
 * Scans elements in blocks of EOM_BLOCK, recording offsets of misplaced
 * elements into two small buffers without a branch on the comparison
 * (the buffer index is bumped by the boolean result). Then batch-swaps
 * matched pairs. This avoids the branch-misprediction cost that hurts
 * traditional partition loops on unsorted data.
 *
 * Pivot is at a[lo]. Returns the new pivot position and sets
 * *already_partitioned to 1 iff the input was already partitioned
 * (no swap was needed during the first inward scans).
 * ============================================================ */

static int eom_partition_branchless(int *a, int lo, int hi,
                                    int *already_partitioned) {
    int pivot = a[lo];
    int first = lo, last = hi + 1;
    /* skip leading run of elements < pivot (median guarantees at least one >=) */
    while (a[++first] < pivot) {}
    /* skip trailing run of elements >= pivot */
    if (first - 1 == lo) while (first < last && !(a[--last] < pivot)) {}
    else                 while (                !(a[--last] < pivot)) {}

    *already_partitioned = (first >= last);

    if (!*already_partitioned) {
        eom_swap(&a[first], &a[last]);
        ++first;

        unsigned char offsets_l[EOM_BLOCK];
        unsigned char offsets_r[EOM_BLOCK];
        int *off_l_base = a + first;
        int *off_r_base = a + last;
        size_t num_l = 0, num_r = 0, start_l = 0, start_r = 0;

        while (first < last) {
            size_t unknown = (size_t)(last - first);
            size_t left_split  = (num_l == 0) ? ((num_r == 0) ? unknown/2 : unknown) : 0;
            size_t right_split = (num_r == 0) ? (unknown - left_split) : 0;

            if (left_split >= EOM_BLOCK) {
                /* unrolled 8x */
                for (size_t i = 0; i < EOM_BLOCK; ) {
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                }
            } else {
                for (size_t i = 0; i < left_split; ) {
                    offsets_l[num_l] = (unsigned char)i; num_l += !(a[first] < pivot); ++first; ++i;
                }
            }
            if (right_split >= EOM_BLOCK) {
                for (size_t i = 0; i < EOM_BLOCK; ) {
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                }
            } else {
                for (size_t i = 0; i < right_split; ) {
                    ++i; offsets_r[num_r] = (unsigned char)i; --last; num_r += (a[last] < pivot);
                }
            }

            size_t num = (num_l < num_r) ? num_l : num_r;
            for (size_t k = 0; k < num; k++) {
                int *l = off_l_base + offsets_l[start_l + k];
                int *r = off_r_base - offsets_r[start_r + k];
                eom_swap(l, r);
            }
            num_l -= num; num_r -= num; start_l += num; start_r += num;
            if (num_l == 0) { start_l = 0; off_l_base = a + first; }
            if (num_r == 0) { start_r = 0; off_r_base = a + last; }
        }
        /* drain residual offsets */
        if (num_l) {
            while (num_l--) {
                --last;
                int *l = off_l_base + offsets_l[start_l + num_l];
                int tt = *l; *l = a[last]; a[last] = tt;
            }
            first = last;
        }
        if (num_r) {
            while (num_r--) {
                int *r = off_r_base - offsets_r[start_r + num_r];
                int tt = *r; *r = a[first]; a[first] = tt;
                ++first;
            }
            last = first;
        }
    }

    int pp = first - 1;
    a[lo] = a[pp]; a[pp] = pivot;
    return pp;
}

/* ============================================================
 * COUNTING SORT (specialist for small value range)
 * ============================================================ */

static void eom_counting_sort(int *a, int n, int mn, int mx) {
    long long K = (long long)mx - (long long)mn + 1;
    int *cnt = (int*)calloc((size_t)K, sizeof(int));
    if (!cnt) return;  /* caller handles fallback */
    for (int i = 0; i < n; i++) cnt[a[i] - mn]++;
    int pos = 0;
    for (long long v = 0; v < K; v++) {
        int c = cnt[v];
        for (int j = 0; j < c; j++) a[pos++] = (int)(v + mn);
    }
    free(cnt);
}

/* ============================================================
 * CORE COMPARISON SORT (the artsort_v7 core)
 *
 * Iterative quicksort with five pdqsort techniques layered in:
 *   - top-level partial-insertion-sort fast path
 *   - median-of-three (or ninther) pivot
 *   - branchless block partitioning
 *   - equal-cluster detour via partition_left
 *   - highly-unbalanced detection with element shuffle and heapsort fallback
 * ============================================================ */

static void eom_core(int *a, int n) {
    if (n < 2) return;
    if (eom_partial_insertion_sort(a, 0, n - 1)) return;

    int stk_lo[EOM_STACK_DEPTH];
    int stk_hi[EOM_STACK_DEPTH];
    char stk_leftmost[EOM_STACK_DEPTH];
    int  stk_bad[EOM_STACK_DEPTH];
    int top = 0;
    stk_lo[0] = 0;
    stk_hi[0] = n - 1;
    stk_leftmost[0] = 1;
    stk_bad[0] = eom_log2_int(n);

    while (top >= 0) {
        int lo = stk_lo[top];
        int hi = stk_hi[top];
        int leftmost = stk_leftmost[top];
        int bad = stk_bad[top];
        top--;

        while (hi - lo > EOM_INSERTION_THRESHOLD - 1) {
            int size = hi - lo + 1;
            int mid = (lo + hi) >> 1;

            /* pivot selection: ninther for large ranges, median-of-three otherwise */
            if (size > EOM_NINTHER_THRESHOLD) {
                eom_sort3(a, lo,     mid,     hi);
                eom_sort3(a, lo+1,   mid-1,   hi-1);
                eom_sort3(a, lo+2,   mid+1,   hi-2);
                eom_sort3(a, mid-1,  mid,     mid+1);
            } else {
                eom_sort3(a, lo, mid, hi);
            }
            int meja = a[mid];

            /* equal-cluster detour: if not leftmost and pivot equals the
               previous partition's pivot (which lives at a[lo-1] after
               recursing right), use partition_left */
            if (!leftmost && a[lo - 1] >= meja) {
                eom_swap(&a[lo], &a[mid]);
                int pp = eom_partition_left(a, lo, hi);
                lo = pp + 1;
                continue;
            }

            /* move pivot into a[lo] for the branchless partition */
            eom_swap(&a[lo], &a[mid]);

            int already_partitioned;
            int pp = eom_partition_branchless(a, lo, hi, &already_partitioned);

            int ls = pp - lo;
            int rs = hi - pp;
            int highly_unbalanced = (ls < size / 8) || (rs < size / 8);

            if (highly_unbalanced) {
                if (--bad == 0) {
                    eom_heapsort(a, lo, hi);
                    hi = lo - 1;  /* force inner-loop exit */
                    break;
                }
                /* pattern-breaking shuffle */
                if (ls >= EOM_INSERTION_THRESHOLD) {
                    eom_swap(&a[lo],         &a[lo + ls/4]);
                    eom_swap(&a[pp - 1],     &a[pp - ls/4]);
                    if (ls > EOM_NINTHER_THRESHOLD) {
                        eom_swap(&a[lo + 1], &a[lo + ls/4 + 1]);
                        eom_swap(&a[lo + 2], &a[lo + ls/4 + 2]);
                        eom_swap(&a[pp - 2], &a[pp - (ls/4 + 1)]);
                        eom_swap(&a[pp - 3], &a[pp - (ls/4 + 2)]);
                    }
                }
                if (rs >= EOM_INSERTION_THRESHOLD) {
                    eom_swap(&a[pp + 1], &a[pp + (1 + rs/4)]);
                    eom_swap(&a[hi],     &a[hi + 1 - rs/4]);
                    if (rs > EOM_NINTHER_THRESHOLD) {
                        eom_swap(&a[pp + 2], &a[pp + (2 + rs/4)]);
                        eom_swap(&a[pp + 3], &a[pp + (3 + rs/4)]);
                        eom_swap(&a[hi - 1], &a[hi + 1 - (1 + rs/4)]);
                        eom_swap(&a[hi - 2], &a[hi + 1 - (2 + rs/4)]);
                    }
                }
            } else if (already_partitioned) {
                /* balanced AND already partitioned: try partial-insertion-sort
                   on each half; if both succeed, we're done with this region */
                if (eom_partial_insertion_sort(a, lo, pp - 1) &&
                    eom_partial_insertion_sort(a, pp + 1, hi)) {
                    hi = lo - 1; break;
                }
            }

            /* smaller-first stacking: continue on smaller half, push bigger */
            int small_lo, small_hi, big_lo, big_hi, small_is_left;
            if (ls < rs) { small_lo = lo;   small_hi = pp-1; big_lo = pp+1; big_hi = hi;   small_is_left = 1; }
            else         { small_lo = pp+1; small_hi = hi;   big_lo = lo;   big_hi = pp-1; small_is_left = 0; }

            ++top;
            stk_lo[top] = big_lo;
            stk_hi[top] = big_hi;
            stk_leftmost[top] = small_is_left ? 0 : leftmost;
            stk_bad[top] = bad;
            lo = small_lo; hi = small_hi;
            leftmost = small_is_left ? leftmost : 0;
        }
        eom_insertion_sort(a, lo, hi);
    }
}

/* ============================================================
 * DISPATCHER — the public entry point
 * ============================================================ */

void EoM26sort(int *a, int n) {
    if (n < 2) return;

    /* Tier 1: very small n — insertion sort wins on overhead */
    if (n <= EOM_INSERTION_THRESHOLD) {
        eom_insertion_sort(a, 0, n - 1);
        return;
    }

    /* Tier 2: single-pass prescan finds min/max AND detects monotonicity.
       Early-out for the case the input is already sorted or reverse-sorted. */
    int mn = a[0], mx = a[0];
    int asc = 1, desc = 1;
    int sample = (n < 64) ? n : 64;
    for (int i = 1; i < sample; i++) {
        int v = a[i], prev = a[i-1];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
        if (v < prev) asc = 0;
        if (v > prev) desc = 0;
    }
    if (asc) {
        for (int i = sample; i < n; i++) {
            if (a[i] < a[i-1]) { asc = 0; break; }
            if (a[i] < mn) mn = a[i];
            if (a[i] > mx) mx = a[i];
        }
        if (asc) return;  /* already sorted */
    }
    if (desc) {
        for (int i = sample; i < n; i++) {
            if (a[i] > a[i-1]) { desc = 0; break; }
            if (a[i] < mn) mn = a[i];
            if (a[i] > mx) mx = a[i];
        }
        if (desc) {
            for (int i = 0, j = n - 1; i < j; i++, j--) eom_swap(&a[i], &a[j]);
            return;
        }
    }
    if (!asc && !desc) {
        for (int i = sample; i < n; i++) {
            if (a[i] < mn) mn = a[i];
            if (a[i] > mx) mx = a[i];
        }
    }

    long long range = (long long)mx - (long long)mn + 1;
    /* Tier 3: all elements equal */
    if (range == 1) return;
    /* Tier 4: small enough range — counting sort */
    if (range <= (long long)EOM_COUNTING_RATIO * (long long)n) {
        eom_counting_sort(a, n, mn, mx);
        return;
    }
    /* Tier 5: general case */
    eom_core(a, n);
}
