::: wording

## Monadic operations [expected.object.monadic](){.sref} {-}

```cpp
template<class F>
  constexpr auto and_then(F&& f) const&;
```

[#]{.pnum} Let `U` be `remove_cvref_t<invoke_result_t<F, T&>>`.

[#]{.pnum} *Mandates*: `is_same_v<typename U::error_type, E>` is `true`.

[#]{.pnum} *Effects*: Equivalent to:

```cpp
using U = remove_cvref_t<invoke_result_t<F, const T&>>;

if (has_value())
  return invoke(std::forward<F>(f), $val$);
else
  return U(unexpect, error());
```

:::
