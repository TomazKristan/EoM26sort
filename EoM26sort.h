/*
 * EoM26sort — End of May '26 Sort
 *
 * A pattern- and range-adaptive sort for int arrays. See EoM26sort.c
 * for the full algorithm description, credits, and pdqsort attribution.
 *
 * License: MIT.
 */
#ifndef EOM26SORT_H
#define EOM26SORT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Sorts a[0..n-1] in ascending order, in place.
 * Modifies the array. Returns nothing.
 * Allocates O(K) auxiliary memory only when routing to counting sort
 * (when max-min+1 <= 4*n); otherwise sorts strictly in place. */
void EoM26sort(int *a, int n);

#ifdef __cplusplus
}
#endif

#endif /* EOM26SORT_H */
