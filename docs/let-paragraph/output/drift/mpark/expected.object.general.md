::: wording

## General [expected.object.general](){.sref} {-}

```cpp
namespace std {
  template<class T, class E>
  class expected {
  public:
    // @[expected.object.monadic](){.sref}@, monadic operations
    template<class F> constexpr auto and_then(F&& f) const&;

  private:
    union {
      T $val$;  // exposition only
      E $unex$; // exposition only
    };
  };
}
```

:::
