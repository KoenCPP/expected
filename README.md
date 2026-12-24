# expected

`expected` (C++23) written from scratch on C++20, header-only, namespace `koen`: a union holding either a `T` or an `E`, a bool saying which is alive, and the three-strategy `reinit` that keeps assignment exception-safe. With `unexpected`, `bad_expected_access`, `value_or`, `error_or` and the monadic `and_then`, `transform`, `or_else`, `transform_error`.

`main.cpp` makes the assignment strategies visible with a logging type and checks the strong guarantee with a throwing copy. No dependencies.
