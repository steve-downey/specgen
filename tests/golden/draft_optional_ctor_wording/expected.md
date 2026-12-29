::: wording

## Constructors [optional.ctor](){.sref} {-}

[#]{.pnum} The exposition-only variable template `$converts-from-any-cvref$` is used by some constructors for `optional`.

```cpp
template<class T, class W>
constexpr bool $converts-from-any-cvref$ =  // exposition only
  disjunction_v<is_constructible<T, W&>, is_convertible<W&, T>,
                is_constructible<T, W>, is_convertible<W, T>,
                is_constructible<T, const W&>, is_convertible<const W&, T>,
                is_constructible<T, const W>, is_convertible<const W, T>>;
```

```cpp
constexpr optional() noexcept;
constexpr optional(nullopt_t) noexcept;
```

[#]{.pnum} *Postconditions*: `*this` does not contain a value.

[#]{.pnum} *Remarks*: No contained value is initialized. For every object type `T` these constructors are constexpr constructors ([dcl.constexpr](){.sref}).

```cpp
constexpr optional(const optional& rhs);
```

[#]{.pnum} *Effects*: If `rhs` contains a value, direct-non-list-initializes `$val$` with `rhs.$val$`.

[#]{.pnum} *Postconditions*: `rhs.has_value() == this->has_value()`.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: This constructor is defined as deleted unless `is_copy_constructible_v<T>` is `true`. If `is_trivially_copy_constructible_v<T>` is `true`, this constructor is trivial.

```cpp
constexpr optional(optional&& rhs) noexcept($see below$);
```

[#]{.pnum} *Constraints*: `is_move_constructible_v<T>` is `true`.

[#]{.pnum} *Effects*: If `rhs` contains a value, direct-non-list-initializes `$val$` with `std::move(rhs.$val$)`. `rhs.has_value()` is unchanged.

[#]{.pnum} *Postconditions*: `rhs.has_value() == this->has_value()`.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: The exception specification is equivalent to `is_nothrow_move_constructible_v<T>`. If `is_trivially_move_constructible_v<T>` is `true`, this constructor is trivial.

```cpp
template<class... Args> constexpr explicit optional(in_place_t, Args&&... args);
```

[#]{.pnum} *Constraints*: `is_constructible_v<T, Args...>` is `true`.

[#]{.pnum} *Effects*: Direct-non-list-initializes `$val$` with `std::forward<Args>(args)...`.

[#]{.pnum} *Postconditions*: `*this` contains a value.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: If `T`'s constructor selected for the initialization is a constexpr constructor, this constructor is a constexpr constructor.

```cpp
template<class U, class... Args>
  constexpr explicit optional(in_place_t, initializer_list<U> il, Args&&... args);
```

[#]{.pnum} *Constraints*: `is_constructible_v<T, initializer_list<U>&, Args...>` is `true`.

[#]{.pnum} *Effects*: Direct-non-list-initializes `$val$` with `il, std::forward<Args>(args)...`.

[#]{.pnum} *Postconditions*: `*this` contains a value.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: If `T`'s constructor selected for the initialization is a constexpr constructor, this constructor is a constexpr constructor.

```cpp
template<class U = remove_cv_t<T>> constexpr explicit($see below$) optional(U&& v);
```

[#]{.pnum} *Constraints*:

- [#.#]{.pnum} `is_constructible_v<T, U>` is `true`,
- [#.#]{.pnum} `is_same_v<remove_cvref_t<U>, in_place_t>` is `false`,
- [#.#]{.pnum} `is_same_v<remove_cvref_t<U>, optional>` is `false`, and
- [#.#]{.pnum} if `T` is *cv* `bool`, `remove_cvref_t<U>` is not a specialization of `optional`.

[#]{.pnum} *Effects*: Direct-non-list-initializes `$val$` with `std::forward<U>(v)`.

[#]{.pnum} *Postconditions*: `*this` contains a value.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: If `T`'s selected constructor is a constexpr constructor, this constructor is a constexpr constructor. The expression inside `explicit` is equivalent to:

```cpp
!is_convertible_v<U, T>
```

```cpp
template<class U> constexpr explicit($see below$) optional(const optional<U>& rhs);
```

[#]{.pnum} *Constraints*:

- [#.#]{.pnum} `is_constructible_v<T, const U&>` is `true`, and
- [#.#]{.pnum} if `T` is not *cv* `bool`, `$converts-from-any-cvref$<T, optional<U>>` is `false`.

[#]{.pnum} *Effects*: If `rhs` contains a value, direct-non-list-initializes `$val$` with `rhs.operator*()`.

[#]{.pnum} *Postconditions*: `rhs.has_value() == this->has_value()`.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: The expression inside `explicit` is equivalent to:

```cpp
!is_convertible_v<const U&, T>
```

```cpp
template<class U> constexpr explicit($see below$) optional(optional<U>&& rhs);
```

[#]{.pnum} *Constraints*:

- [#.#]{.pnum} `is_constructible_v<T, U>` is `true`, and
- [#.#]{.pnum} if `T` is not *cv* `bool`, `$converts-from-any-cvref$<T, optional<U>>` is `false`.

[#]{.pnum} *Effects*: If `rhs` contains a value, direct-non-list-initializes `$val$` with `std::move(rhs).operator*()`. `rhs.has_value()` is unchanged.

[#]{.pnum} *Postconditions*: `rhs.has_value() == this->has_value()`.

[#]{.pnum} *Throws*: Any exception thrown by the selected constructor of `T`.

[#]{.pnum} *Remarks*: The expression inside `explicit` is equivalent to:

```cpp
!is_convertible_v<U, T>
```

:::
