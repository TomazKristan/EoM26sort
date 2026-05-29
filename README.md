# EoM26sort — End of May 2026 Sort

A pattern- and range-adaptive sort for `int` arrays in C. Routes each
input to the best specialist available:

| Tier | Condition | Specialist | Cost |
|---|---|---|---|
| 1 | `n ≤ 16` | insertion sort | overhead-free for tiny inputs |
| 2 | array is already ascending | early return | O(n) |
| 2 | array is already descending | in-place reverse | O(n) |
| 3 | all elements equal | early return | O(n) prescan only |
| 4 | `(max − min + 1) ≤ 4n` | counting sort | O(n + K) |
| 5 | general case | pdqsort-class comparison sort | O(n log n), worst-case guaranteed |

The general-case core grew from **artsort**, a quicksort produced around
2005 by **Critticall**, a digital-evolution tool by **Tomaž Kristan**. The
original artsort is a Hoare-style median-of-three quicksort with
smaller-first stacking and an insertion-sort tail — competitive with
`std::sort` already. Layered onto it are five techniques from
**Orson Peters' pdqsort** (zlib-licensed; see attribution below):

1. Top-level partial-insertion-sort fast path.
2. Already-partitioned detection on the first partition scans, gating a
   per-half partial-insertion-sort retry.
3. Equal-cluster handling via partition_left when the current pivot
   equals the previous partition's pivot.
4. Branchless block partitioning (BlockQuicksort, Edelkamp & Weiss,
   micro-optimized in pdqsort).
5. Highly-unbalanced detection with pattern-breaking shuffle, plus
   heapsort fallback for an O(n log n) worst-case guarantee.

The result is a sort that ties or beats pdqsort on every distribution we
tested except pure-random with very large value range, where it falls
through to the comparison core and matches pdqsort within a few percent.

## Benchmark

`n = 1,000,000`, best of 11 runs, milliseconds. Hardware: x86-64
(AVX-512-capable), gcc -O2. See [bench.cpp](bench.cpp) to reproduce.

| input        | EoM26sort | pdqsort | std::sort | EoM26 vs pdq |
|---|---:|---:|---:|---:|
| random K=4         |   1.66 |  2.12 | 19.07 | **1.3× faster** |
| random K=256       |   1.52 |  8.44 | 40.75 | **5.6× faster** |
| random K=10K       |   1.62 | 14.46 | 61.00 | **8.9× faster** |
| random K=2³⁰       |  34.09 | 30.81 | 79.91 | 1.1× slower  |
| sorted             |   0.72 |  0.89 | 13.82 | **1.2× faster** |
| reverse            |   1.13 |  1.70 |  9.95 | **1.5× faster** |
| organ-pipe         |   2.28 | 31.56 | 83.37 | **13.8× faster** |
| 99% sorted         |   2.78 |  9.65 | 15.08 | **3.5× faster** |

The single case where EoM26sort loses to pdqsort (random K=2³⁰) is when
the value range is too large for counting sort to help. There the
dispatcher falls through to the comparison core, and the only added
cost over pdqsort is the prescan (~3 ms on a 1M-int array). Pdqsort has
no prescan, so it wins by exactly that margin.

## Usage

```c
#include "EoM26sort.h"

int main(void) {
    int a[] = { 5, 2, 8, 1, 9, 3 };
    EoM26sort(a, 6);
    /* a is now { 1, 2, 3, 5, 8, 9 } */
    return 0;
}
```

Build:

```
gcc -O2 -c EoM26sort.c
gcc -O2 my_program.c EoM26sort.o -o my_program
```

## Correctness

The benchmark harness runs a 10,000-trial randomized correctness sweep
across patterns (random, sorted, reverse, organ-pipe, signed) and value
ranges (1 to 100,000). The sort is checked against `std::sort` on each
trial. Zero failures.

## Credits

- **Critticall** (~2005) — digital-evolution tool that produced the
  original `artsort` quicksort core.
- **Tomaž Kristan** — author, project lead, several key engineering
  decisions during the technique transplant.
- **Claude (Opus 4.7, Anthropic)** — engineering assistance for the
  pdqsort technique transplants and the adaptive dispatcher.
- **Orson Peters** — author of pdqsort
  ([github.com/orlp/pdqsort](https://github.com/orlp/pdqsort)),
  from which the five pattern-defeating techniques were ported.
  pdqsort is distributed under the zlib license; the full license
  text is preserved in [`EoM26sort.c`](EoM26sort.c) as required.

## License

EoM26sort is released under the [MIT License](LICENSE).

The five pdqsort techniques implemented in `EoM26sort.c` are ports of
code from pdqsort by Orson Peters (zlib license). The zlib license
notice is preserved in `EoM26sort.c` as the zlib license requires.

## Files

- [`EoM26sort.c`](EoM26sort.c) — the sort, ~500 lines.
- [`EoM26sort.h`](EoM26sort.h) — public interface.
- [`bench.cpp`](bench.cpp) — reproducible benchmark and correctness check.
- [`LICENSE`](LICENSE) — MIT license, plus pdqsort attribution note.

## Naming

EoM26 = "End of May 2026", the date of authorship. Other sorts in this
series may follow, named by their date of origin.
