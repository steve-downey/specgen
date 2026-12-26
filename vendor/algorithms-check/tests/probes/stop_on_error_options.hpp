// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The stop-on-first-error message under options: a project's own error
// template, and its own advice.
namespace app {
template <class E>
struct failure {
    E error;
};
template <class T>
struct result {
    result(T value);
    template <class E>
    result(failure<E> error);
};
} // namespace app

bool valid(int x);

app::result<int> sum(const int* first, const int* last) {
    int total = 0;
    for (const int* p = first; p != last; ++p) {
        if (!valid(*p))
            return app::failure<int>{*p};
        total += *p;
    }
    return total;
}
