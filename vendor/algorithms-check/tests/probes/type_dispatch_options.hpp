// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The type-dispatch check under options: a project's own visit function, and
// its own marker.
namespace app {
template <class F, class V>
int match(F&& f, V&& v) {
    return 0;
}
} // namespace app
namespace std {
template <class A, class B>
concept same_as = __is_same(A, B);
} // namespace std

struct circle {};
struct square {};
struct shape {};

int reported(shape s) {
    return app::match(
        [](auto x) {
            if constexpr (std::same_as<decltype(x), circle>)
                return 1;
            return 2;
        },
        s);
}

int marked(shape s) {
    return app::match(
        [](auto x) {
            // dispatch: one case differs
            if constexpr (std::same_as<decltype(x), circle>)
                return 1;
            return 2;
        },
        s);
}
