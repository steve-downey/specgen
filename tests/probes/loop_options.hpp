// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The loop check under its options: a marker of the project's own, its own
// kinds, and its own word for the kind that names what a loop implements.
// The default marker marks nothing here.
void options(int n) {
    for (int i = 0; i != n; ++i) { } // raw loop: uses fold_left
    for (int i = 0; i != n; ++i) { } // raw loop: walks the list
    for (int i = 0; i != n; ++i) { } // raw loop: uses
    for (int i = 0; i != n; ++i) { } // raw loop: implements fold_left
    for (int i = 0; i != n; ++i) { } // substrate generic algorithm: effect walk
}
