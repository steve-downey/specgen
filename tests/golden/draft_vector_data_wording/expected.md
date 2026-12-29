::: wording

## Data [vector.data](){.sref} {-}

```cpp
constexpr T*       data() noexcept;
constexpr const T* data() const noexcept;
```

[#]{.pnum} *Returns*: A pointer such that `[data(), data() + size())` is a valid range. For a non-empty vector, `data() == addressof(front())` is `true`.

[#]{.pnum} *Complexity*: Constant time.

:::
