::: wording

## Class template basic_format_arg [format.arg](){.sref} {-}

```cpp
namespace std {
  template<class Context>
  class handle {
  public:
    template<class T> explicit handle(T& val) noexcept;

  private:
    const void* $ptr_$;                       // exposition only
    void (*$format_$)(Context&, const void*); // exposition only
  };
}
```

```cpp
template<class T>
  explicit handle(T& val) noexcept;
```

[#]{.pnum} Let `TD` be `remove_const_t<T>` and `TQ` be `conditional_t<$formattable-with$<const TD, Context>, const TD, TD>`.

[#]{.pnum} *Mandates*: `$formattable-with$<TQ, Context>` is satisfied.

[#]{.pnum} *Effects*: Initializes `$ptr_$` with `addressof(val)` and `$format_$` with

```cpp
[](Context& ctx, const void* ptr) {
  ctx.format(*const_cast<TQ*>(static_cast<const TD*>(ptr)));
}
```

:::
