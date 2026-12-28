```cpp
namespace std {
  class gadget {
  public:
    // @[gad.ctor](){.sref}@, constructors
    gadget();
    explicit gadget(int n);
  };
}
```

::: wording

## Constructors [gad.ctor](){.sref} {-}

[#]{.pnum} The header's own words.

[#]{.pnum} *Remarks*: Every constructor of `gadget` is like this.

```cpp
gadget();
```

[#]{.pnum} *Effects*: Makes a gadget.

[#]{.pnum} *Preconditions*: `n` is positive.

```cpp
explicit gadget(int n);
```

[#]{.pnum} *Effects*: Makes a gadget of `n` parts.

:::
