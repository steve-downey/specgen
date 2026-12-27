// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The index-only-iota check: indices used only to read elements, then
// dropped, are reported; indices kept, written through, offset or used
// otherwise are not.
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
struct identity {};
struct for_each_fn {
    template <class R, class F, class P = identity>
    void operator()(R, F, P = {}) const {}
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

// Reported.
int piped(const int (&xs)[4]) {
    return std::views::iota(std::size_t{0}, std::size_t{4}) | std::views::transform([&](std::size_t i) { return xs[i] * 2; });
}

int called(const int (&xs)[4], const int (&ys)[4]) {
    return std::views::transform(std::views::iota(0, 4), [&](int i) { return xs[i] + ys[i]; });
}

void walked(const int (&xs)[4]) {
    const auto show = [&](int i) { use(xs[i]); };
    std::ranges::for_each(std::views::iota(0, 4), show);
}

// Not reported.
int kept(const int (&xs)[4]) {
    return std::views::iota(0, 4) | std::views::filter([&](int i) { return xs[i] > 0; });
}

void written_through(int (&xs)[4]) {
    std::ranges::for_each(std::views::iota(0, 4), [&](int i) { xs[i] = 0; });
}

int offset(const int (&xs)[5]) {
    return std::views::iota(0, 4) | std::views::transform([&](int i) { return xs[i + 1] - xs[i]; });
}

int used_otherwise(const int (&xs)[4]) {
    return std::views::iota(0, 4) | std::views::transform([&](int i) { return xs[i] * i; });
}

int counted() {
    return std::views::iota(0, 4) | std::views::transform([](int) { return 1; });
}

int marked(const int (&xs)[4]) {
    // substrate generic algorithm: awaiting rewrite to transform over xs
    return std::views::iota(0, 4) | std::views::transform([&](int i) { return xs[i]; });
}
