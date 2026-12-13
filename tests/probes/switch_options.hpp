// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The switch check under its options: a marker of the project's own, and the
// project's own suggestion in the finding.
enum class Color { Red, Green };

int marked(Color c) {
    switch (c) { // exhaustive by hand: the two colours
    case Color::Red:
        return 0;
    case Color::Green:
        return 1;
    }
    return -1;
}

int unmarked(Color c) {
    switch (c) { // enumeration eliminator: the default marker marks nothing here
    case Color::Red:
        return 0;
    case Color::Green:
        return 1;
    }
    return -1;
}
