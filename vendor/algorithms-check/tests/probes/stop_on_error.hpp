// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The stop-on-first-error message: loops that return an error from their own
// function get the short-circuit advice; other loops get the general one.
namespace std {
template <class E>
class unexpected {
  public:
    explicit unexpected(E e);
};
template <class T, class E>
class expected {
  public:
    expected(T value);
    template <class G>
    expected(unexpected<G> error);
};
} // namespace std

bool valid(int x);

// Stops at its first error: the short-circuit advice.
std::expected<int, int> sum_for(const int* first, const int* last) {
    int total = 0;
    for (const int* p = first; p != last; ++p) {
        if (!valid(*p))
            return std::unexpected(*p);
        total += *p;
    }
    return total;
}

std::expected<int, int> sum_range(const int (&xs)[4]) {
    int total = 0;
    for (int x : xs) {
        if (!valid(x))
            return std::unexpected<int>{x};
        total += x;
    }
    return total;
}

template <class T>
std::expected<T, T> first_valid(const T* first, const T* last) {
    while (first != last) {
        if (!valid(*first))
            return std::unexpected(*first);
        ++first;
    }
    return T{};
}

// The return leaves only the lambda: the general advice.
int lambda_inside(const int* first, const int* last) {
    int total = 0;
    for (const int* p = first; p != last; ++p) {
        auto check = [](int x) -> std::expected<int, int> {
            if (!valid(x))
                return std::unexpected(x);
            return x;
        };
        total += *p;
        (void)check;
    }
    return total;
}

// No error: the general advice.
int plain(const int* first, const int* last) {
    int total = 0;
    for (const int* p = first; p != last; ++p)
        total += *p;
    return total;
}

// Marked: nothing.
std::expected<int, int> marked(const int* first, const int* last) {
    int total = 0;
    // substrate generic algorithm: implements fold_left_short over pointers
    for (const int* p = first; p != last; ++p) {
        if (!valid(*p))
            return std::unexpected(*p);
        total += *p;
    }
    return total;
}
