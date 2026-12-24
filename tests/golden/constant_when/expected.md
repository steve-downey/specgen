::: wording

## Function template `reinterpret_bits` [demo.cast](){.sref} {-}

```cpp
template<class To, class From>
  constexpr To reinterpret_bits(const From& from) noexcept;
```

[#]{.pnum} *Mandates*: `sizeof(To) == sizeof(From)` is `true`.

[#]{.pnum} *Constant When*: `To`, `From`, and the types of all subobjects of `To` and `From` are not union types.

[#]{.pnum} *Returns*: An object of type `To` with the value representation of `from`.

:::
