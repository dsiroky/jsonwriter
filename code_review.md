# Code review: `jsonwriter/writer.hpp`

Scope: `jsonwriter/writer.hpp`, with `jsonwriter/int.hpp` and the vendored dragonbox where `writer.hpp` depends on them, plus `test.cpp`.

The core escaping and number formatting are correct. There are two real output bugs, one crash on a null pointer, one way to produce invalid JSON, and a few UB and performance issues.

Items marked **confirmed** were reproduced with a small program built with `-fsanitize=address,undefined`, in both debug and `NDEBUG` builds. The existing test suite was not run: the googletest submodule is not checked out and gtest is not installed on the review machine.

## Bugs

### 2. A null `const char*` crashes (`writer.hpp:607`, confirmed)

`std::string_view{nullptr}` calls `strlen(nullptr)`, so ASan/UBSan report a null argument and it segfaults:

```cpp
const char* p = nullptr;
write(o, p);
```

**Fix:** write `null`. None of the tests reach this path: every `"..."` in `test.cpp` goes through `char[N]`.

### 3. `ObjectProxy` can produce invalid JSON without any warning (`writer.hpp:902-935`, confirmed)

- `obj["k"]; obj["j"] = 1;` gives `{"k":,"j":1}`.
- `auto&& p = obj["k"]; p = 1; p = 2;` gives `"k":12`.

**Fix:** To be decided: use [[nodiscard]] or have the proxy track in debug builds whether a value was written and assert on the next key or in the destructor.

### 4. A moved-from `SimpleBuffer` can't be reused, and `SimpleBuffer<0>` doesn't work at all (`writer.hpp:282`, `146`, `255`, confirmed)

`other.reset_data(nullptr, 0, 0)` leaves the moved-from buffer null:

- **Debug builds:** `clear()` followed by a write fails `assert(m_ptr != nullptr)`.
- **Release builds:** the write calls `memcpy(dst, nullptr, 0)`, which UBSan reports as UB.

**Fix:** `other.reset_data(other.m_static.data(), 0, other.m_static.size())`. It costs nothing and leaves the buffer valid and empty, the usual guarantee after a move. The `orig.begin() == nullptr` checks in the tests (`test.cpp:78,95,114,132`) would need updating.

`SimpleBuffer<0>` hits the same assert on its first write, because a zero-size `std::array::data()` is null in libstdc++. Add `static_assert(INITIAL_FIXED_CAPACITY > 0)`.

## Undefined behaviour and portability

### 5. Formal ODR violation (`writer.hpp:362`)

`static constexpr EscapeMaps escape_maps` has internal linkage, but the inline functions `write_escaped_char` and `write_escaped` use it with a runtime index, so each translation unit's definition refers to a different object.

**Fix:** change it to `inline constexpr`.

### 6. Wrong template argument to dragonbox (`writer.hpp:548`, `737`, confirmed)

`jkj::dragonbox::max_output_string_length` is templated on the format (`ieee754_binary32`/`ieee754_binary64`), not on `float`/`double`. `max_output_string_length<float>` therefore returns 24, the double size. Today that only over-reserves, so it's safe, but it relies on dragonbox's `is_same` fallback.

**Fix:** pass the format type.

### 7. Integer types wider than 64 bits are silently truncated

`FormatInt::itostr_to` casts to `uint64_t`, and `scalar_list_width` hard-codes 20. In `gnu++17` mode `is_integral_v<__int128>` is true, so it compiles and prints wrong values.

**Fix:** add `static_assert(sizeof(T) <= 8)`.

### 8. Missing includes

- `assert` (line 146 and others) only works because dragonbox happens to include `<cassert>`.
- `std::string` (line 611) is never included; it arrives through libstdc++'s `<stdexcept>`.

**Fix:** add `<cassert>` and `<string>`.

### 9. Mixing `JSONWRITER_NONFINITE` values across translation units is an ODR violation

`write_float_no_grow` differs between the modes. The build keeps them separate, but the README should say so.

## Performance (contradicts "no inherent allocations")

### 10. Scalar lists reserve a full 256-element chunk even for one element (`writer.hpp:806-821`, confirmed)

- `write(o, std::vector<int>{1})` raises the capacity from 1024 to 5377.
- A one-element `vector<double>` raises it to 6401.

So any numeric container written into a default `SimpleBuffer` goes to the heap.

**Fix:** for sized containers, reserve `min(remaining, 256) * width`.

## Minor

- **Fast path ignores user formatters:** `is_scalar_list_element` skips user full specializations such as `Formatter<uint8_t>`, so `vector<uint8_t>` and a single `uint8_t` can format differently.
- **Callback restrictions:** `List`/`Object` call the callback on a const object, so `mutable` lambdas fail with an unclear error. The `std::function` static_assert also rejects move-only callables that would otherwise work.
- **`HasWriteFunction` gaps:** overloaded or templated `write` members aren't detected. A non-const `write` on a const object is a hard error instead of falling back to `Formatter`.
- **`SimpleBuffer::realloc` is public** (`writer.hpp:246`), while the base class declares it protected. Calling it directly with a bad `data_size` reads out of bounds.
- **Ambiguous overload:** `Buffer::consume(0)` doesn't compile because it matches both the `size_t` and `char*` overloads.
- **Invalid UTF-8 passes through unchanged** (the test even expects `\xff` in the output). RFC 8259 requires UTF-8, so this should be documented.

## Verified correct

- The string escaping slack: `6n + 8` per block covers the final 8-byte write and the closing quote. The key path reserves `6n + 12` and needs at most `6n + 4`.
- The SSE2 control-character check (`subs_epu8`) and the NEON check (`vcltq_u8`) both compare unsigned, so bytes ≥ 0x80 aren't escaped.
- Integer reservations of `digits10 + 2` are exact at `INT8/16/32/64_MIN`, and `INT64_MIN` negation is overflow-safe.
- Float output (`-0E0`, `1E21`, `5E-324`) is valid JSON.
- Empty strings, empty containers and empty objects are correct.

## Test coverage

- **`CustomEnumLabel` asserts invalid JSON** (`test.cpp:1105`): it expects `green` without quotes, and the example teaches users to do the same.
- **Not tested at all:**
  - the `const char*` path and null pointers;
  - char arrays that aren't literals;
  - `std::string_view` passed directly;
  - reusing a moved-from buffer;
  - empty `List`/`Object` callbacks;
  - a `List` inside an `Object` and vice versa;
  - the buffer state after an exception in the middle of a list.
- **Overruns in `SimpleBuffer` go unnoticed.** Its static storage is inside the object, so ASan can't detect writes past the reserved space there. `GuardedBuffer` is the only real check, and it's only used for strings and keys. Run it over:
  - integer limits for every width;
  - `INT64_MIN` inside a vector (exactly 20 characters);
  - the longest double, e.g. `-2.2250738585072014E-308` (24 characters), in vectors crossing the 256-element chunk boundary;
  - `bool` and `float` lists.
- **Integers:** only `42` is tested for most widths, with no min/max for `int8`/`int16`/`uint16`, and no `signed char`, `unsigned char`, `wchar_t` or `char16_t`.
- **NEON:** that path only runs if CI has an ARM64 job.
- **Output is never parsed.** `3rdparty/json` (nlohmann) is already vendored. A randomized test that builds nested structures and parses the output back would catch problems like #3 and the enum test.
