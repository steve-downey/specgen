// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// With no kinds, a marker needs only to be there: its reason is free text.
void no_kinds(int n) {
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: any reason at all
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm
    for (int i = 0; i != n; ++i) { }
}
