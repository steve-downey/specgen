// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The type-dispatch check: a generic visitor that tests the type it was
// handed is reported; a test of anything else is not.
namespace std {
template <class... Ts>
class variant {
  public:
    template <class F>
    int visit(F&& f) {
        return 0;
    }
};
template <class F, class... Vs>
int visit(F&& f, Vs&&... vs) {
    return 0;
}
template <class A, class B>
inline constexpr bool is_same_v = false;
template <class A, class B>
concept same_as = is_same_v<A, B>;
template <class T>
struct remove_cvref {
    using type = T;
};
template <class T>
using remove_cvref_t = typename remove_cvref<T>::type;
} // namespace std

struct circle {};
struct square {};
using shape = std::variant<circle, square>;

template <class... Fs>
struct overloaded : Fs... {
    using Fs::operator()...;
};

// Reported: each chain once, at its first if.
int by_decltype(shape s) {
    return std::visit(
        [](const auto& x) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(x)>, circle>)
                return 1;
            else if constexpr (std::is_same_v<std::remove_cvref_t<decltype(x)>, square>)
                return 2;
            else
                return 0;
        },
        s);
}

int by_template_parameter(shape s) {
    return s.visit([]<class T>(const T&) {
        if constexpr (std::same_as<T, circle>)
            return 1;
        else
            return 2;
    });
}

int through_variable(shape s) {
    const auto visitor = [](auto x) {
        if constexpr (std::same_as<decltype(x), circle>)
            return 1;
        return 2;
    };
    return std::visit(visitor, s);
}

template <class S>
int in_template(S s) {
    return std::visit(
        [](const auto& x) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(x)>, circle>)
                return 1;
            return 2;
        },
        s);
}

// Not reported.
int overload_set(shape s) {
    return std::visit(overloaded{[](circle) { return 1; }, [](square) { return 2; }}, s);
}

template <class Body>
int enclosing_parameter(shape s) {
    return std::visit(
        [](const auto&) {
            if constexpr (std::same_as<Body, circle>)
                return 1;
            return 2;
        },
        s);
}

int not_visited(circle c) {
    const auto f = [](const auto& x) {
        if constexpr (std::same_as<decltype(x), const circle&>)
            return 1;
        return 2;
    };
    return f(c);
}

int marked(shape s) {
    return std::visit(
        [](const auto& x) {
            // type dispatch: the alternatives share one case but for a tag
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(x)>, circle>)
                return 1;
            return 2;
        },
        s);
}
