// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The raw-for-each check: a for_each whose lambda captures by reference and
// returns nothing is a loop; other for_each calls are not.
namespace std {
namespace ranges {
struct identity {};
struct for_each_fn {
    template <class R, class F, class P = identity>
        requires(!__is_pointer(F))
    void operator()(R&&, F, P = {}) const {}
    template <class I, class S, class F, class P = identity>
    void operator()(I, S, F, P = {}) const {}
};
inline constexpr for_each_fn for_each;
} // namespace ranges
template <class I, class F>
F for_each(I, I, F f) {
    return f;
}
} // namespace std

struct log {
    int  total = 0;
    void add(const int (&xs)[4]);
};

// Reported.
int sum(const int (&xs)[4]) {
    int total = 0;
    std::ranges::for_each(xs, [&](int x) { total += x; });
    return total;
}

int sum_iterators(const int (&xs)[4]) {
    int total = 0;
    std::for_each(xs, xs + 4, [&total](int x) { total += x; });
    return total;
}

int sum_range_iterators(const int (&xs)[4]) {
    int total = 0;
    std::ranges::for_each(xs, xs + 4, [&](int x) { total += x; });
    return total;
}

void log::add(const int (&xs)[4]) {
    const auto add_one = [this](int x) { total += x; };
    std::ranges::for_each(xs, add_one);
}

void kindless(const int (&xs)[4], int& total) {
    // substrate generic algorithm: adds them up
    std::ranges::for_each(xs, [&](int x) { total += x; });
}

// Not reported.
void by_copy(const int (&xs)[4], int* out) {
    std::ranges::for_each(xs, [out](int x) { *out += x; });
}

void returns_a_value(const int (&xs)[4], int& total) {
    std::ranges::for_each(xs, [&](int x) { return total += x; });
}

void marked(const int (&xs)[4], int& total) {
    // substrate generic algorithm: effect walk, one addition per element
    std::ranges::for_each(xs, [&](int x) { total += x; });
}
