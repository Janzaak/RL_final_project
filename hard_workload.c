/*
 * hard_workload.c -- Branch-predictor stress test for ChampSim (Project 2, Part 4)
 *
 * Computation: a Monte-Carlo "bit statistics" experiment.  A xorshift64*
 * pseudo-random generator produces 64-bit words; for every bit position k we
 * count how often that bit is 1 (a per-bit population histogram), and at the
 * end we print the observed frequency of every bit (should be ~0.5) together
 * with a checksum.  This is a real, verifiable computation (a simple
 * randomness test of the generator).
 *
 * Why it is hard for branch predictors:
 *   - Every bit is examined with its OWN conditional branch
 *     (`if (r & (1ULL << k)) hist[k]++;`), unrolled 64 times, so each static
 *     branch sees an i.i.d. Bernoulli(0.5) outcome stream.  No history-based
 *     or counter-based predictor can beat 50% accuracy on such a stream.
 *   - The branch body is a conditional store to memory (hist[k]++).  The C11
 *     memory model forbids the compiler from inventing a store on the
 *     not-taken path, so -O2 cannot if-convert it into cmov/setcc/adc:
 *     each `if` stays a real `test/bt + jcc`.
 *   - The hot loop lives in a noinline/noipa function that receives hist[]
 *     and the PRNG state through possibly-aliasing pointers, so gcc cannot
 *     promote hist[] into registers either.  Each branch body is therefore a
 *     single `addq $1, mem`, giving ~180 dynamic instructions and ~32
 *     mispredictions per iteration -> expected bimodal MPKI ~178
 *     (measured 177.8 on a 20M-instruction trace, 2M warmup + 15M sim).
 *
 * Build:  gcc -O2 -std=c11 hard_workload.c -o hard_workload
 * Run:    ./hard_workload [iterations]      (default 4000000, ~720M instrs)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define DEFAULT_ITERS 4000000UL

/* Per-bit histogram: hist[k] = number of samples whose bit k was 1. */
static uint64_t hist[64];

/* xorshift64* (Vigna): fast, full-period 64-bit PRNG. */
static inline uint64_t next_rand(uint64_t *s)
{
  uint64_t x = *s;
  x ^= x >> 12;
  x ^= x << 25;
  x ^= x >> 27;
  *s = x;
  return x * 0x2545F4914F6CDD1DULL;
}

/* One data-dependent branch per bit position. */
#define B(k) if (r & (1ULL << (k))) h[k]++;
#define B8(k) B(k) B(k + 1) B(k + 2) B(k + 3) B(k + 4) B(k + 5) B(k + 6) B(k + 7)

/*
 * Hot kernel.  `h` and `s` are both uint64_t pointers that may alias, and the
 * PRNG state is written back through `s` every iteration.  This prevents the
 * compiler from promoting h[] into registers (store motion), so each branch
 * body stays a single `addq $1, mem` instruction -> maximal branch density.
 */
__attribute__((noinline, noipa)) static uint64_t kernel(uint64_t *h, uint64_t *s, unsigned long iters)
{
  uint64_t checksum = 0;
  for (unsigned long i = 0; i < iters; i++) {
    uint64_t r = next_rand(s);
    checksum += r >> 59;
    B8(0) B8(8) B8(16) B8(24) B8(32) B8(40) B8(48) B8(56)
  }
  return checksum;
}

int main(int argc, char **argv)
{
  unsigned long iters = DEFAULT_ITERS;
  if (argc > 1) {
    iters = strtoul(argv[1], NULL, 10);
    if (iters == 0)
      iters = DEFAULT_ITERS;
  }

  static uint64_t state = 0x9E3779B97F4A7C15ULL;
  uint64_t checksum = kernel(hist, &state, iters);

  /* Report results so the computation is observable (and cannot be removed). */
  uint64_t total_ones = 0;
  printf("samples: %lu\n", iters);
  for (int k = 0; k < 64; k++) {
    total_ones += hist[k];
    printf("bit %2d: P(1) = %.5f%s", k, (double)hist[k] / (double)iters, (k % 4 == 3) ? "\n" : "   ");
  }
  printf("overall P(1) = %.6f, checksum = %llu\n", (double)total_ones / (64.0 * (double)iters),
         (unsigned long long)checksum);
  return 0;
}
