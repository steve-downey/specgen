// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The census reports; it never judges. A loop is reported with its marker's
// reason, marked or not, and a neighbour read with its index.
int census(const int* xs, int n) {
    int total = 0;
    for (int i = 0; i != n; ++i) { total += xs[i]; } // substrate generic algorithm: implements sum
    // substrate generic algorithm: cursor scan over the block
    // form, whose reason goes on below.
    while (total > n) { total -= n; }
    for (int i = 1; i != n; ++i) { total += xs[i - 1]; }
    return total;
}
