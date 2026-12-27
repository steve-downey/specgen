// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The neighbour-read check: an index from iota that reads the element beside
// its own is reported; writes, other indices and marked lines are not.
namespace std {
using size_t = decltype(sizeof 0);
namespace ranges {
struct iota_view {};
struct transform_closure {};
struct iota_fn {
    template <class A, class B>
    iota_view operator()(A, B) const {
        return {};
    }
};
struct transform_fn {
    template <class F>
    transform_closure operator()(F) const {
        return {};
    }
    template <class R, class F>
    int operator()(R, F) const {
        return 0;
    }
};
struct filter_fn {
    template <class F>
    transform_closure operator()(F) const {
        return {};
    }
};
struct for_each_fn {
    template <class R, class F>
    void operator()(R, F) const {}
};
inline int operator|(iota_view, transform_closure) { return 0; }
inline constexpr for_each_fn for_each;
namespace views {
inline constexpr iota_fn      iota;
inline constexpr transform_fn transform;
inline constexpr filter_fn    filter;
} // namespace views
} // namespace ranges
namespace views = ranges::views;
} // namespace std

int use(int);
template <class R, class S, class F>
int script(R, S, F) {
    return 0;
}
template <class F>
int apply(F) {
    return 0;
}

// Reported.
int rising(const int (&xs)[5]) {
    return std::views::iota(0, 4) | std::views::filter([&](int i) { return xs[i + 1] > xs[i]; });
}

void previous(const int (&xs)[5]) {
    std::ranges::for_each(std::views::iota(1, 5), [&](int i) { use(xs[i - 1]); });
}

void through_variable(const int (&xs)[5]) {
    const auto indices = std::views::iota(0, 4);
    std::ranges::for_each(indices, [&](int i) { use(xs[i + 1]); });
}

int handed_iotas(const int (&xs)[5], const int (&ys)[5]) {
    return script(std::views::iota(1, 5), std::views::iota(0, 5), [&](int i, int j) { return xs[i - 1] == ys[j]; });
}

// Not reported.
void written(int (&xs)[5]) {
    std::ranges::for_each(std::views::iota(0, 4), [&](int i) { xs[i + 1] = xs[i]; });
}

int not_from_iota(const int (&xs)[5]) {
    return apply([&](int end) { return xs[end - 1]; });
}

int loop_variable(const int (&xs)[5]) {
    int total = 0;
    // substrate generic algorithm: cursor scan over the pairs
    for (int i = 1; i < 5; ++i)
        total += xs[i] - xs[i - 1];
    return total;
}

int marked(const int (&xs)[5]) {
    return std::views::iota(0, 4) | std::views::filter([&](int i) {
               return xs[i + 1] > 0; // substrate generic algorithm: awaiting rewrite to adjacent
           });
}
