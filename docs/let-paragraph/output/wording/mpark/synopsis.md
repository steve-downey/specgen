```{=latex}
\begingroup\RecustomVerbatimEnvironment{Highlighting}{Verbatim}{commandchars=\\\{\},fontsize=\small}
```

```cpp
namespace std {
  template<class T, class Context>
  concept $formattable-with$ = requires(T& t, Context& ctx) { ctx.format(t); }; // exposition only
}
```

```cpp
namespace std {
  template<class From, class To>
  concept $explicitly-convertible-to$ = requires(From from) { static_cast<To>(from); };
                                                                               // exposition only
}
```

```{=latex}
\endgroup
```
