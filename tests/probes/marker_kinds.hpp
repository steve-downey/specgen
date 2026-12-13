// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// A marker's reason opens with its kind; each kind passes, and every way of
// missing one is a finding.
void kinds(int n) {
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: implements fold_left
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: scatter into the table
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: effect walk
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: tree walk, the children
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: cursor scan; quotes nest
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: awaiting rewrite as find_if
    // substrate generic algorithm: effect walk over the block
    // form, whose reason goes on below.
    for (int i = 0; i != n; ++i) { }
}

void missing(int n) {
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: a scan with no kind
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm -- cursor scan
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: implements
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: scatters
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: Effect walk
    // substrate generic algorithm:
    // cursor scan, its kind on the line after the marker.
    for (int i = 0; i != n; ++i) { }
}
