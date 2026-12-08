::: wording

## Load and store functions [simd.loadstore](){.sref} {-}

```cpp
template<class V = void, ranges::contiguous_range R>
  constexpr auto unchecked_load(R&& r);
```

[#]{.pnum} Let `U` be `ranges::range_value_t<R>`, `W` be `conditional_t<is_void_v<V>, basic_vec<U>, V>`, and `T` be `typename W::value_type`.

[#]{.pnum} *Constraints*: `R` models `sized_range`.

[#]{.pnum} *Mandates*: `same_as<remove_cvref_t<W>, W>` is satisfied and `$explicitly-convertible-to$<U, T>` is satisfied.

[#]{.pnum} *Returns*: A `W` object whose element `i` is `static_cast<T>(ranges::data(r)[i])`, for each `i` in the range [`0`, `W::size()`).

:::
