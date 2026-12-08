::: wording

## Monadic operations [expected.object.monadic](){.sref} {-}

```cpp
template<class F>
  constexpr auto and_then(F&& f) &;
```

[#]{.pnum} Let `U` be `remove_cvref_t<invoke_result_t<F, decltype(($val$))>>`.

[#]{.pnum} *Constraints*: `is_constructible_v<E, E&>` is `true`.

[#]{.pnum} *Mandates*: `U` is a specialization of `expected` and `is_same_v<typename U::error_type, E>` is `true`.

[#]{.pnum} *Effects*: Equivalent to:

```cpp
if (has_value())
  return invoke(std::forward<F>(f), $val$);
else
  return U(unexpect, error());
```

:::
