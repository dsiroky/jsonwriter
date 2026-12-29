#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "jsonwriter/writer.hpp"

int main(int argc, char* argv[])
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

static std::string to_str(const jsonwriter::Buffer& b) { return std::string{b.begin(), b.end()}; }

static std::vector<char> long_data{std::invoke([]() {
    std::vector<char> v(10000);
    for (size_t i{0}; i < v.size(); ++i) {
        v[i] = static_cast<char>(i);
    }
    return v;
})};

static_assert(std::is_nothrow_move_constructible_v<jsonwriter::SimpleBuffer<>>);
static_assert(std::is_nothrow_move_assignable_v<jsonwriter::SimpleBuffer<>>);

static_assert(jsonwriter::detail::max_float_output_string_length<float> == 15);
static_assert(jsonwriter::detail::max_float_output_string_length<double> == 24);

//==========================================================================

TEST(TestJsonBuffer, GrowConsume)
{
    jsonwriter::SimpleBuffer out{};

    out.make_room(10);
    EXPECT_GE(out.room(), 10u);
    EXPECT_GE(out.capacity(), 10u);
    out.consume(std::copy_n(long_data.begin(), 10, out.working_end()));
    EXPECT_EQ((std::string_view{out.data(), 10}), (std::string_view{long_data.data(), 10}));

    out.make_room(100);
    EXPECT_GE(out.room(), 100u);
    EXPECT_GE(out.capacity(), 110u);
    EXPECT_EQ((std::string_view{out.data(), 10}), (std::string_view{long_data.data(), 10}));

    out.make_room(1000);
    EXPECT_GE(out.room(), 1000u);
    EXPECT_GE(out.capacity(), 1010u);
    EXPECT_EQ((std::string_view{out.data(), 10}), (std::string_view{long_data.data(), 10}));

    out.consume(std::copy_n(long_data.begin() + 10, 900 - 10, out.working_end()));
    EXPECT_EQ((std::string_view{out.data(), 900}), (std::string_view{long_data.data(), 900}));

    out.make_room(10000);
    EXPECT_GE(out.room(), 10000u);
    EXPECT_GE(out.capacity(), 10900u);
    EXPECT_EQ((std::string_view{out.data(), 900}), (std::string_view{long_data.data(), 900}));
}

TEST(TestJsonBuffer, Move)
{
    {
        jsonwriter::SimpleBuffer orig{};
        orig.make_room(10);
        orig.consume(std::copy_n(long_data.begin(), 10, orig.working_end()));

        {
            jsonwriter::SimpleBuffer newbuf{std::move(orig)};
            EXPECT_EQ(newbuf.size(), 10u);
            EXPECT_EQ((std::string_view{newbuf.data(), 10}),
                      (std::string_view{long_data.data(), 10}));

            EXPECT_EQ(orig.size(), 0u);
            EXPECT_NE(orig.begin(), nullptr);
            EXPECT_EQ(orig.capacity(), 1024u);
        }
    }

    {
        jsonwriter::SimpleBuffer orig{};
        orig.make_room(10);
        orig.consume(std::copy_n(long_data.begin(), 10, orig.working_end()));

        {
            jsonwriter::SimpleBuffer newbuf{};
            newbuf = std::move(orig);
            EXPECT_EQ(newbuf.size(), 10u);
            EXPECT_EQ((std::string_view{newbuf.data(), 10}),
                      (std::string_view{long_data.data(), 10}));

            EXPECT_EQ(orig.size(), 0u);
            EXPECT_NE(orig.begin(), nullptr);
            EXPECT_EQ(orig.capacity(), 1024u);
        }
    }
}

TEST(TestJsonBuffer, MoveDynamic)
{
    const auto data = std::string_view{long_data.data(), long_data.size()};

    // move construction transfers the dynamic storage
    {
        jsonwriter::SimpleBuffer orig{};
        orig.make_room(data.size());
        orig.consume(std::copy_n(data.begin(), data.size(), orig.working_end()));

        jsonwriter::SimpleBuffer newbuf{std::move(orig)};
        EXPECT_EQ((std::string_view{newbuf.data(), newbuf.size()}), data);

        EXPECT_EQ(orig.size(), 0u);
        EXPECT_NE(orig.begin(), nullptr);
        EXPECT_EQ(orig.capacity(), 1024u);
    }

    // move assignment of a static buffer into a grown buffer
    {
        jsonwriter::SimpleBuffer orig{};
        orig.make_room(10);
        orig.consume(std::copy_n(long_data.begin(), 10, orig.working_end()));

        jsonwriter::SimpleBuffer newbuf{};
        newbuf.make_room(data.size());
        newbuf.consume(std::copy_n(data.begin(), data.size(), newbuf.working_end()));

        newbuf = std::move(orig);
        EXPECT_EQ((std::string_view{newbuf.data(), newbuf.size()}),
                  (std::string_view{long_data.data(), 10}));

        EXPECT_EQ(orig.size(), 0u);
        EXPECT_NE(orig.begin(), nullptr);
        EXPECT_EQ(orig.capacity(), 1024u);

        // the destination must still be growable after the move
        newbuf.make_room(data.size());
        newbuf.consume(std::copy_n(data.begin(), data.size(), newbuf.working_end()));
        EXPECT_EQ(newbuf.size(), 10 + data.size());
        EXPECT_EQ((std::string_view{newbuf.data() + 10, data.size()}), data);
    }
}

TEST(TestJsonBuffer, MovedFromIsReusable)
{
    {
        jsonwriter::SimpleBuffer orig{};
        orig.make_room(10);
        orig.consume(std::copy_n(long_data.begin(), 10, orig.working_end()));

        jsonwriter::SimpleBuffer moved{std::move(orig)};
        EXPECT_EQ(moved.size(), 10u);

        jsonwriter::write(orig, 42);
        EXPECT_EQ(to_str(orig), "42");
    }

    {
        jsonwriter::SimpleBuffer orig{};
        orig.make_room(10);
        orig.consume(std::copy_n(long_data.begin(), 10, orig.working_end()));

        jsonwriter::SimpleBuffer moved{};
        moved = std::move(orig);
        EXPECT_EQ(moved.size(), 10u);

        jsonwriter::write(orig, 43);
        EXPECT_EQ(to_str(orig), "43");
    }
}

namespace {
template<typename C, typename V, typename = void>
struct CanContextSet : std::false_type
{ };

template<typename C, typename V>
struct CanContextSet<C, V, std::void_t<decltype(std::declval<C&>().set(std::declval<V>()))>>
    : std::true_type
{ };
} // namespace

static_assert(CanContextSet<jsonwriter::Context, int&>::value);
static_assert(!CanContextSet<jsonwriter::Context, int&&>::value);

TEST(TestJsonContext, SetGetReset)
{
    int value{42};
    jsonwriter::Context context{};
    EXPECT_FALSE(context.has_value());

    context.set(value);
    EXPECT_TRUE(context.has_value());
    EXPECT_EQ(&context.get<int>(), &value);
    EXPECT_EQ(context.try_get<int>(), &value);

    context.reset();
    EXPECT_FALSE(context.has_value());
}

TEST(TestJsonContext, EmptyContextAccess)
{
    jsonwriter::Context context{};
    EXPECT_THROW((void)context.get<int>(), std::bad_cast);
    EXPECT_EQ(context.try_get<int>(), nullptr);
}

TEST(TestJsonContext, MismatchedTypeAccess)
{
    int value{42};
    jsonwriter::Context context{};
    context.set(value);

    EXPECT_THROW((void)context.get<double>(), std::bad_cast);
    EXPECT_EQ(context.try_get<double>(), nullptr);
    EXPECT_EQ(context.try_get<int>(), &value);
}

TEST(TestJsonContext, ConstCorrectness)
{
    const int value{42};
    jsonwriter::Context context{};
    context.set(value);

    EXPECT_EQ(&context.get<const int>(), &value);
    EXPECT_EQ(context.try_get<const int>(), &value);
    EXPECT_THROW((void)context.get<int>(), std::bad_cast);
    EXPECT_EQ(context.try_get<int>(), nullptr);

    const jsonwriter::Context& const_context = context;
    EXPECT_EQ(&const_context.get<int>(), &value);
    EXPECT_EQ(const_context.try_get<int>(), &value);

    int mutable_value{7};
    context.set(mutable_value);
    EXPECT_EQ(&const_context.get<int>(), &mutable_value);
    EXPECT_EQ(&context.get<const int>(), &mutable_value);
    EXPECT_EQ(&context.get<int>(), &mutable_value);
}

TEST(TestJsonContext, MoveTransfersAndClearsSource)
{
    int value{42};
    jsonwriter::Context source{};
    source.set(value);

    jsonwriter::Context moved{std::move(source)};
    EXPECT_FALSE(source.has_value());
    EXPECT_EQ(moved.try_get<int>(), &value);

    jsonwriter::Context assigned{};
    assigned = std::move(moved);
    EXPECT_FALSE(moved.has_value());
    EXPECT_EQ(assigned.try_get<int>(), &value);

    source.set(value);
    assigned = std::move(source);
    EXPECT_FALSE(source.has_value());
    EXPECT_EQ(assigned.try_get<int>(), &value);
}

TEST(TestJsonBuffer, MoveConstructionPreservesContext)
{
    std::string context{"hello"};
    jsonwriter::SimpleBuffer orig{};
    orig.context.set(context);

    jsonwriter::SimpleBuffer newbuf{std::move(orig)};

    ASSERT_TRUE(newbuf.context.has_value());
    EXPECT_EQ(&newbuf.context.get<std::string>(), &context);
    EXPECT_FALSE(orig.context.has_value());
}

TEST(TestJsonBuffer, MoveAssignmentPreservesContext)
{
    std::string context{"hello"};
    jsonwriter::SimpleBuffer orig{};
    orig.context.set(context);
    jsonwriter::SimpleBuffer newbuf{};

    newbuf = std::move(orig);

    ASSERT_TRUE(newbuf.context.has_value());
    EXPECT_EQ(&newbuf.context.get<std::string>(), &context);
    EXPECT_FALSE(orig.context.has_value());
}

TEST(TestJsonBuffer, ClearPreservesContext)
{
    int value{42};
    jsonwriter::SimpleBuffer out{};
    out.context.set(value);
    out.append('x');

    out.clear();

    EXPECT_EQ(out.size(), 0u);
    EXPECT_EQ(out.context.try_get<int>(), &value);
}

TEST(TestJsonBuffer, Clear)
{
    jsonwriter::SimpleBuffer out{};
    out.make_room(10);
    out.consume(std::copy_n(long_data.begin(), 10, out.working_end()));

    out.clear();

    EXPECT_EQ(out.size(), 0u);
    EXPECT_EQ(out.begin(), out.end());

    out.make_room(5);
    out.consume(std::copy_n(long_data.begin(), 5, out.working_end()));
    EXPECT_EQ((std::string_view{out.begin(), out.size()}), (std::string_view{long_data.data(), 5}));
}

TEST(TestJsonBuffer, ConsumeZero)
{
    jsonwriter::SimpleBuffer out{};
    out.consume(0);
    EXPECT_EQ(out.size(), 0u);

    out.make_room(1);
    char* const p = out.working_end();
    *p = 'x';
    out.consume(p + 1);
    EXPECT_EQ(out.size(), 1u);
}

//==========================================================================

TEST(TestJsonWriter, Char)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, char{'A'});
        EXPECT_EQ(to_str(out), "\"A\"");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, char{'"'});
        EXPECT_EQ(to_str(out), "\"\\\"\"");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, char{'\\'});
        EXPECT_EQ(to_str(out), "\"\\\\\"");
    }
}

TEST(TestJsonWriter, Integers)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 0);
        EXPECT_EQ(to_str(out), "0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, -345);
        EXPECT_EQ(to_str(out), "-345");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, uint64_t{18446744073709551615ull});
        EXPECT_EQ(to_str(out), "18446744073709551615");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<int64_t>::max());
        EXPECT_EQ(to_str(out), "9223372036854775807");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<int64_t>::min());
        EXPECT_EQ(to_str(out), "-9223372036854775808");
    }

    // Values around digit-count boundaries exercise every output length.
    const auto g = [](auto value, const char* expected) {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, value);
        EXPECT_EQ(to_str(out), expected);
    };
    g(int64_t{1}, "1");
    g(int64_t{-1}, "-1");
    g(int64_t{9}, "9");
    g(int64_t{10}, "10");
    g(int64_t{-9}, "-9");
    g(int64_t{-10}, "-10");
    g(int64_t{99}, "99");
    g(int64_t{100}, "100");
    g(int64_t{999999999999999999}, "999999999999999999");
    g(int64_t{-999999999999999999}, "-999999999999999999");
    g(std::numeric_limits<int32_t>::min(), "-2147483648");
    g(std::numeric_limits<uint32_t>::max(), "4294967295");

    {
        jsonwriter::FormatInt format_int{};
        const auto str = format_int.itostr(std::numeric_limits<int64_t>::min());
        EXPECT_EQ(std::string{str}, "-9223372036854775808");
    }

    const auto f = [](auto value) {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, value);
        EXPECT_EQ(to_str(out), "42");
    };

    f(int8_t{42});
    f(uint8_t{42});
    f(int16_t{42});
    f(uint16_t{42});
    f(int32_t{42});
    f(uint32_t{42});
    f(int64_t{42});
    f(uint64_t{42});

    f(static_cast<signed short>(42));
    f(static_cast<short>(42));
    f(static_cast<unsigned short>(42));

    f(static_cast<signed int>(42));
    f(static_cast<int>(42));
    f(static_cast<unsigned int>(42));

    f(static_cast<signed long>(42));
    f(static_cast<long>(42));
    f(static_cast<unsigned long>(42));

    f(static_cast<signed long int>(42));
    f(static_cast<long int>(42));
    f(static_cast<unsigned long int>(42));

    f(static_cast<signed long long>(42));
    f(static_cast<long long>(42));
    f(static_cast<unsigned long long>(42));

    f(static_cast<signed long int>(42));
    f(static_cast<long long int>(42));
    f(static_cast<unsigned long long int>(42));
}

TEST(TestJsonWriter, Floats)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 0.0);
        EXPECT_EQ(to_str(out), "0E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 3.5);
        EXPECT_EQ(to_str(out), "3.5E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 3.5f);
        EXPECT_EQ(to_str(out), "3.5E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 36.6472f);
        EXPECT_EQ(to_str(out), "3.66472E1");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, -123.456e-67);
        EXPECT_EQ(to_str(out), "-1.23456E-65");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 3.141592653589793);
        EXPECT_EQ(to_str(out), "3.141592653589793E0");
    }

    // negative zero keeps its sign
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, -0.0);
        EXPECT_EQ(to_str(out), "-0E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, -0.0f);
        EXPECT_EQ(to_str(out), "-0E0");
    }

    // negative values
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, -1.0);
        EXPECT_EQ(to_str(out), "-1E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, -1.0f);
        EXPECT_EQ(to_str(out), "-1E0");
    }

    // integral values are written in exponent notation, never with a trailing ".0"
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1.0);
        EXPECT_EQ(to_str(out), "1E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 100.0);
        EXPECT_EQ(to_str(out), "1E2");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1e15);
        EXPECT_EQ(to_str(out), "1E15");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1e16);
        EXPECT_EQ(to_str(out), "1E16");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1e21);
        EXPECT_EQ(to_str(out), "1E21");
    }

    // shortest representation that round-trips, so 0.3 becomes "3E-1"
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 0.1);
        EXPECT_EQ(to_str(out), "1E-1");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 0.3);
        EXPECT_EQ(to_str(out), "3E-1");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 0.3f);
        EXPECT_EQ(to_str(out), "3E-1");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 0.30000000000000004);
        EXPECT_EQ(to_str(out), "3.0000000000000004E-1");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1.0 / 3.0);
        EXPECT_EQ(to_str(out), "3.333333333333333E-1");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1.0f / 3.0f);
        EXPECT_EQ(to_str(out), "3.3333334E-1");
    }

    // smallest step above 1.0, the densest part of the exponent range
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1.0000000000000002); // nextafter(1.0, 2.0)
        EXPECT_EQ(to_str(out), "1.0000000000000002E0");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 1.0000001f); // nextafter(1.0f, 2.0f)
        EXPECT_EQ(to_str(out), "1.0000001E0");
    }

    // integers beyond the mantissa width are rounded to the nearest representable value
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 9007199254740993.0); // 2^53 + 1, not representable
        EXPECT_EQ(to_str(out), "9.007199254740992E15");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, 123456790.0f);
        EXPECT_EQ(to_str(out), "1.2345679E8");
    }

    // machine epsilon
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<double>::epsilon());
        EXPECT_EQ(to_str(out), "2.220446049250313E-16");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<float>::epsilon());
        EXPECT_EQ(to_str(out), "1.1920929E-7");
    }

    // largest finite values
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<double>::max());
        EXPECT_EQ(to_str(out), "1.7976931348623157E308");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<double>::lowest());
        EXPECT_EQ(to_str(out), "-1.7976931348623157E308");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<float>::max());
        EXPECT_EQ(to_str(out), "3.4028235E38");
    }

    // smallest normal values
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<double>::min());
        EXPECT_EQ(to_str(out), "2.2250738585072014E-308");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<float>::min());
        EXPECT_EQ(to_str(out), "1.1754944E-38");
    }

    // subnormals
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<double>::denorm_min());
        EXPECT_EQ(to_str(out), "5E-324");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::numeric_limits<float>::denorm_min());
        EXPECT_EQ(to_str(out), "1E-45");
    }

    // JSON cannot represent infinity or NaN, see JSONWRITER_NONFINITE
    const auto expect_nonfinite = [](const auto value) {
        jsonwriter::SimpleBuffer out{};
#if JSONWRITER_NONFINITE == JSONWRITER_NONFINITE_NULL
        jsonwriter::write(out, value);
        EXPECT_EQ(to_str(out), "null");
#elif JSONWRITER_NONFINITE == JSONWRITER_NONFINITE_ABORT
        EXPECT_DEATH(jsonwriter::write(out, value), "");
#else
        EXPECT_THROW(jsonwriter::write(out, value), std::domain_error);
#endif
    };
    expect_nonfinite(std::numeric_limits<double>::infinity());
    expect_nonfinite(-std::numeric_limits<double>::infinity());
    expect_nonfinite(std::numeric_limits<double>::quiet_NaN());
    expect_nonfinite(-std::numeric_limits<double>::quiet_NaN());
    expect_nonfinite(std::numeric_limits<double>::signaling_NaN());
    expect_nonfinite(std::numeric_limits<float>::infinity());
    expect_nonfinite(-std::numeric_limits<float>::infinity());
    expect_nonfinite(std::numeric_limits<float>::quiet_NaN());
    expect_nonfinite(-std::numeric_limits<float>::quiet_NaN());
    expect_nonfinite(std::numeric_limits<float>::signaling_NaN());
}

TEST(TestJsonWriter, Bool)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, true);
        EXPECT_EQ(to_str(out), "true");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, false);
        EXPECT_EQ(to_str(out), "false");
    }
}

/// Independent reference implementation of the string escaping rules: quote,
/// backslash and control characters are escaped, everything else is copied.
static std::string to_json_string(const std::string_view raw)
{
    std::string out{"\""};
    for (const char ch : raw) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    constexpr char hex_digits[] = "0123456789abcdef";
                    out += "\\u00";
                    out += hex_digits[(c >> 4) & 0xf];
                    out += hex_digits[c & 0xf];
                } else {
                    out += ch;
                }
        }
    }
    out += '"';
    return out;
}

/// Buffer that allocates a sentinel filled guard band after its capacity, so a
/// write past the end of the reserved space is detectable without sanitizers.
class GuardedBuffer : public jsonwriter::Buffer
{
public:
    GuardedBuffer() { realloc(0, 8); }

    /// False if anything wrote past begin() + capacity(), now or before a
    /// reallocation.
    [[nodiscard]] bool ok() const noexcept { return !m_guard_violated && guard_intact(); }

protected:
    void realloc(const size_t data_size, const size_t new_capacity) override
    {
        // Catch an overrun of the storage that is about to be released.
        if (!guard_intact()) {
            m_guard_violated = true;
        }

        auto storage = std::make_unique<char[]>(new_capacity + GUARD_SIZE);
        ::memset(storage.get() + new_capacity, GUARD_BYTE, GUARD_SIZE);
        if (data_size > 0) {
            ::memcpy(storage.get(), begin(), data_size);
        }

        m_storage = std::move(storage);
        set_data(m_storage.get(), data_size, new_capacity);
    }

private:
    static constexpr size_t GUARD_SIZE{16};
    static constexpr unsigned char GUARD_BYTE{0xA5};

    [[nodiscard]] bool guard_intact() const noexcept
    {
        if (!m_storage) {
            return true;
        }
        for (size_t i{0}; i < GUARD_SIZE; ++i) {
            const auto byte = static_cast<unsigned char>(m_storage[capacity() + i]);
            if (byte != GUARD_BYTE) {
                return false;
            }
        }
        return true;
    }

    std::unique_ptr<char[]> m_storage;
    bool m_guard_violated{false};
};

TEST(TestJsonWriter, IntegerExtremes)
{
    const auto check = [](const auto value) {
        using T = std::remove_cv_t<decltype(value)>;

        GuardedBuffer out{};
        jsonwriter::write(out, value);

        std::string expected;
        if constexpr (std::is_signed_v<T>) {
            expected = std::to_string(static_cast<long long>(value));
        } else {
            expected = std::to_string(static_cast<unsigned long long>(value));
        }
        EXPECT_EQ(to_str(out), expected);
        EXPECT_TRUE(out.ok());
    };

    check(std::numeric_limits<int8_t>::min());
    check(std::numeric_limits<int8_t>::max());
    check(std::numeric_limits<uint8_t>::min());
    check(std::numeric_limits<uint8_t>::max());
    check(std::numeric_limits<int16_t>::min());
    check(std::numeric_limits<int16_t>::max());
    check(std::numeric_limits<uint16_t>::min());
    check(std::numeric_limits<uint16_t>::max());
    check(std::numeric_limits<int32_t>::min());
    check(std::numeric_limits<int32_t>::max());
    check(std::numeric_limits<uint32_t>::min());
    check(std::numeric_limits<uint32_t>::max());
    check(std::numeric_limits<int64_t>::min());
    check(std::numeric_limits<int64_t>::max());
    check(std::numeric_limits<uint64_t>::min());
    check(std::numeric_limits<uint64_t>::max());
    check(std::numeric_limits<signed char>::min());
    check(std::numeric_limits<unsigned char>::max());
    check(std::numeric_limits<wchar_t>::min());
    check(std::numeric_limits<wchar_t>::max());
    check(std::numeric_limits<char16_t>::min());
    check(std::numeric_limits<char16_t>::max());
}

TEST(TestJsonWriter, ConstCharPointer)
{
    const char* const null_pointer = nullptr;
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, null_pointer);
    EXPECT_EQ(to_str(out), "null");

    const char* const text = "hello";
    out.clear();
    jsonwriter::write(out, text);
    EXPECT_EQ(to_str(out), "\"hello\"");

    const char* const escaped = "a\"b\n";
    out.clear();
    jsonwriter::write(out, escaped);
    EXPECT_EQ(to_str(out), "\"a\\\"b\\n\"");
}

TEST(TestJsonWriter, Strings)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, "");
        EXPECT_EQ(to_str(out), "\"\"");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, "ab\"\t\f\r\n\b\\de\x01\x1f ř\xff漢語zzz");
        EXPECT_EQ(to_str(out), "\"ab\\\"\\t\\f\\r\\n\\b\\\\de\\u0001\\u001f ř\xff漢語zzz\"");
    }
}

TEST(TestJsonWriter, StringEscapeEveryPosition)
{
    // One escape at every offset of a string spanning several bulk blocks, so
    // each scalar tail and SIMD block position is covered deterministically.
    for (const char escaped : {'"', '\\', '\x01'}) {
        for (size_t pos{0}; pos < 80; ++pos) {
            std::string raw(80, 'x');
            raw[pos] = escaped;

            jsonwriter::SimpleBuffer out{};
            jsonwriter::write(out, raw);
            EXPECT_EQ(to_str(out), to_json_string(raw)) << "pos=" << pos;
        }
    }
}

TEST(TestJsonWriter, StringsEscapingBoundaries)
{
    // Strings are written in fixed size bulk blocks (64 characters), so put a
    // two byte and a six byte escape around every block boundary and at the
    // very end of the input.
    constexpr size_t lengths[] = {1, 15, 16, 17, 63, 64, 65, 127, 128, 129};
    constexpr char escaped_chars[] = {'"', '\x01'};

    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::string_view{});
        EXPECT_EQ(to_str(out), "\"\"");
    }

    for (const size_t len : lengths) {
        for (const char escaped : escaped_chars) {
            for (const size_t escape_pos : {size_t{0}, len / 2, len - 1}) {
                std::string raw(len, 'x');
                raw[escape_pos] = escaped;

                jsonwriter::SimpleBuffer out{};
                jsonwriter::write(out, std::string_view{raw});
                EXPECT_EQ(to_str(out), to_json_string(raw))
                    << "len=" << len << " char=" << static_cast<int>(escaped)
                    << " escape_pos=" << escape_pos;
            }
        }
    }
}

TEST(TestJsonWriter, StringsEscapingAllBytes)
{
    // Includes the embedded NUL, the remaining control characters, ASCII and
    // bytes >= 0x80, which must be copied through unmodified.
    std::string raw;
    for (int i{0}; i < 256; ++i) {
        raw.push_back(static_cast<char>(i));
    }

    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, std::string_view{raw});
    EXPECT_EQ(to_str(out), to_json_string(raw));
}

TEST(TestJsonWriter, StringsEscapingWorstCaseBulk)
{
    // '\x01' always expands to the six byte `\u0001`, so a full bulk of 64 of
    // them is the widest write the formatter can make: the last escape starts
    // at 63 * 6 and the word sized copy adds EscapeMaps::MAX_LEN bytes.
    for (const size_t len : {size_t{64}, size_t{65}, size_t{128}, size_t{192}}) {
        const std::string raw(len, '\x01');

        GuardedBuffer out{};
        jsonwriter::write(out, std::string_view{raw});
        EXPECT_EQ(to_str(out), to_json_string(raw)) << "len=" << len;
        EXPECT_TRUE(out.ok()) << "len=" << len;
    }
}

TEST(TestJsonWriter, StringsEscapingRandom)
{
    // Differential test against the independent reference implementation, with
    // lengths that cross bulk boundaries and a deterministic random seed.
    std::mt19937 engine{12345};
    std::uniform_int_distribution<int> byte_dist{0, 255};
    std::uniform_int_distribution<size_t> len_dist{0, 300};

    for (int iteration{0}; iteration < 200; ++iteration) {
        std::string raw(len_dist(engine), '\0');
        for (auto& ch : raw) {
            ch = static_cast<char>(byte_dist(engine));
        }

        jsonwriter::SimpleBuffer<8> out{};
        jsonwriter::write(out, std::string_view{raw});
        ASSERT_EQ(to_str(out), to_json_string(raw)) << "iteration=" << iteration;
    }
}

TEST(TestJsonWriter, StringsEscapingSmallBuffer)
{
    // Force several reallocations while writing escaped data, then keep using
    // the same buffer.
    std::string raw;
    for (int i{0}; i < 300; ++i) {
        raw.push_back(static_cast<char>(i % 0x20));
    }

    jsonwriter::SimpleBuffer<8> out{};
    jsonwriter::write(out, std::string_view{raw});
    EXPECT_EQ(to_str(out), to_json_string(raw));

    jsonwriter::write(out, "a\tb");
    EXPECT_EQ(to_str(out), to_json_string(raw) + to_json_string("a\tb"));
}

TEST(TestJsonWriter, Optional)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::nullopt);
        EXPECT_EQ(to_str(out), "null");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<int>{});
        EXPECT_EQ(to_str(out), "null");
    }

    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<std::string>{});
        EXPECT_EQ(to_str(out), "null");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<int>{2349});
        EXPECT_EQ(to_str(out), "2349");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<std::string>{"abc"});
        EXPECT_EQ(to_str(out), "\"abc\"");
    }

    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<bool>{});
        EXPECT_EQ(to_str(out), "null");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<bool>{false});
        EXPECT_EQ(to_str(out), "false");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::optional<bool>{true});
        EXPECT_EQ(to_str(out), "true");
    }
}

TEST(TestJsonWriter, ListLikeContainers)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, jsonwriter::empty_list);
        EXPECT_EQ(to_str(out), "[]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        // initializer list
        jsonwriter::write(out, {33, 44});
        EXPECT_EQ(to_str(out), "[33,44]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::initializer_list<int>{33, 44});
        EXPECT_EQ(to_str(out), "[33,44]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, {"ab", "c", "de\rf"});
        EXPECT_EQ(to_str(out), "[\"ab\",\"c\",\"de\\rf\"]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::vector<std::string>{"ab", "c", "de\rf"});
        EXPECT_EQ(to_str(out), "[\"ab\",\"c\",\"de\\rf\"]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::array<int, 3>{{33, 44, 999}});
        EXPECT_EQ(to_str(out), "[33,44,999]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::deque<int>{33, 44, 999});
        EXPECT_EQ(to_str(out), "[33,44,999]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::forward_list<int>{33, 44, 999});
        EXPECT_EQ(to_str(out), "[33,44,999]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::list<int>{33, 44, 999});
        EXPECT_EQ(to_str(out), "[33,44,999]");
    }
}

TEST(TestJsonWriter, ScalarListChunkBoundaries)
{
    const auto expected = [](const size_t count) {
        std::string s{"["};
        for (size_t i{0}; i < count; ++i) {
            if (i != 0) {
                s += ',';
            }
            s += std::to_string(i);
        }
        s += ']';
        return s;
    };

    for (const size_t count : {0u, 1u, 255u, 256u, 257u, 1000u}) {
        std::vector<int> values(count);
        for (size_t i{0}; i < count; ++i) {
            values[i] = static_cast<int>(i);
        }

        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, values);
        EXPECT_EQ(to_str(out), expected(count)) << "count=" << count;
    }
}

TEST(TestJsonWriter, ScalarListReservesOnlyRemaining)
{
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, std::vector<int>{1});
    EXPECT_EQ(out.capacity(), 1024u);

    out.clear();
    jsonwriter::write(out, std::vector<double>{1.0});
    EXPECT_EQ(out.capacity(), 1024u);
}

TEST(TestJsonWriter, GuardedScalarListWorstCases)
{
    // INT64_MIN is exactly 20 characters; filling the chunks with it makes
    // the output approach the reserved width, so any under-reservation trips
    // the guard band.
    std::vector<int64_t> ints(300, std::numeric_limits<int64_t>::min());

    GuardedBuffer ints_out{};
    jsonwriter::write(ints_out, ints);
    std::string ints_expected{"["};
    for (size_t i{0}; i < ints.size(); ++i) {
        if (i != 0) {
            ints_expected += ',';
        }
        ints_expected += std::to_string(ints[i]);
    }
    ints_expected += ']';
    EXPECT_EQ(to_str(ints_out), ints_expected);
    EXPECT_TRUE(ints_out.ok());

    // The longest double is 24 characters: -2.2250738585072014E-308.
    std::vector<double> doubles(300, -2.2250738585072014E-308);

    GuardedBuffer doubles_out{};
    jsonwriter::write(doubles_out, doubles);
    std::string doubles_expected{"["};
    for (size_t i{0}; i < doubles.size(); ++i) {
        if (i != 0) {
            doubles_expected += ',';
        }
        doubles_expected += "-2.2250738585072014E-308";
    }
    doubles_expected += ']';
    EXPECT_EQ(to_str(doubles_out), doubles_expected);
    EXPECT_TRUE(doubles_out.ok());

    // bool and float lists take the same chunked path. false is the 5-character
    // bool case, and -1.38420065E-17 is the 15-character float case.
    GuardedBuffer bool_out{};
    jsonwriter::write(bool_out, std::vector<bool>(300, false));
    EXPECT_TRUE(bool_out.ok());

    GuardedBuffer float_out{};
    jsonwriter::write(float_out, std::vector<float>(300, -1.38420065E-17f));
    EXPECT_TRUE(float_out.ok());
}

TEST(TestJsonWriter, ScalarListValues)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::vector<bool>{true, false, true});
        EXPECT_EQ(to_str(out), "[true,false,true]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::vector<double>{1.5, -2.25});
        EXPECT_EQ(to_str(out), "[1.5E0,-2.25E0]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::array<float, 2>{{0.5f, 3.5f}});
        EXPECT_EQ(to_str(out), "[5E-1,3.5E0]");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::list<unsigned>{1, 2});
        EXPECT_EQ(to_str(out), "[1,2]");
    }
    {
        // char keeps its string semantics and must not take the numeric path
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, std::vector<char>{'a', 'b'});
        EXPECT_EQ(to_str(out), "[\"a\",\"b\"]");
    }
}

TEST(TestJsonWriter, ScalarListNonFinite)
{
    const std::vector<double> values{1.0, std::numeric_limits<double>::infinity(), 2.0};
    jsonwriter::SimpleBuffer out{};
#if JSONWRITER_NONFINITE == JSONWRITER_NONFINITE_NULL
    jsonwriter::write(out, values);
    EXPECT_EQ(to_str(out), "[1E0,null,2E0]");
#elif JSONWRITER_NONFINITE == JSONWRITER_NONFINITE_ABORT
    EXPECT_DEATH(jsonwriter::write(out, values), "");
#else
    EXPECT_THROW(jsonwriter::write(out, values), std::domain_error);
#endif
}

TEST(TestJsonWriter, List)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, jsonwriter::List([](auto& list) {
                              list.push_back(33);
                              list.push_back("abc");
                              list.push_back(true);
                              list.push_back({1, 2, 3});
                          }));
        EXPECT_EQ(to_str(out), "[33,\"abc\",true,[1,2,3]]");
    }
}

static void add_keys(jsonwriter::ObjectProxy& object) { object["aaa"] = "bbb"; }

static auto get_object()
{
    jsonwriter::Object obj{[](auto& object) { object["x"] = 5; }};
    return obj;
}

TEST(TestJsonWriter, Objects)
{
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, jsonwriter::empty_object);
        EXPECT_EQ(to_str(out), "{}");
    }
    {
        int some_value{42};
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, jsonwriter::Object{[some_value](auto& object) {
                              object["k1"] = "c\tdžř漢語";
                              object["k\n2"] = {3, 5, 6};
                              object["k3"] = 87;
                              object["k4"] = {"\\"};
                              object["k5"] = some_value;
                              object["k6"] = 3.5;
                          }});
        EXPECT_EQ(to_str(out), "{\"k1\":\"c\\tdžř漢語\",\"k\\n2\":[3,5,6],\"k3\":87,\"k4\":["
                               "\"\\\\\"],\"k5\":42,\"k6\":3.5E0}");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, jsonwriter::Object{[](auto& object) {
                              object["k1"] = "cd";
                              object["k2"] = jsonwriter::Object{[](auto& nested_object) {
                                  nested_object["o1"] = {1, 2};
                                  nested_object["o2"] = false;
                                  nested_object["o\r3"] = "i\no";
                              }};
                              object["k3"] = false;
                          }});
        EXPECT_EQ(to_str(out), "{\"k1\":\"cd\",\"k2\":{\"o1\":[1,2],\"o2\":false,\"o\\r3\":"
                               "\"i\\no\"},\"k3\":false}");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, jsonwriter::Object{[](auto& object) { add_keys(object); }});
        EXPECT_EQ(to_str(out), "{\"aaa\":\"bbb\"}");
    }
    {
        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, get_object());
        EXPECT_EQ(to_str(out), "{\"x\":5}");
    }
}

TEST(TestJsonWriter, MutableAndMoveOnlyCallbacks)
{
    int calls{0};
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, jsonwriter::List{[&calls](auto& list) mutable {
                          ++calls;
                          list.push_back(1);
                      }});
    EXPECT_EQ(to_str(out), "[1]");
    EXPECT_EQ(calls, 1);

    out.clear();
    jsonwriter::write(out, jsonwriter::List{[token = std::make_unique<int>(7)](auto& list) {
                                    list.push_back(*token);
                                }});
    EXPECT_EQ(to_str(out), "[7]");

    out.clear();
    jsonwriter::write(out, jsonwriter::Object{[token = std::make_unique<int>(8)](auto& object) {
                                      object["k"] = *token;
                                  }});
    EXPECT_EQ(to_str(out), "{\"k\":8}");

    int object_calls{0};
    out.clear();
    jsonwriter::write(out, jsonwriter::Object{[&object_calls](auto& object) mutable {
                          ++object_calls;
                          object["k"] = 1;
                      }});
    EXPECT_EQ(to_str(out), "{\"k\":1}");
    EXPECT_EQ(object_calls, 1);
}

TEST(TestJsonWriter, EmptyCallbacks)
{
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, jsonwriter::List{[](auto&) { }});
    EXPECT_EQ(to_str(out), "[]");

    out.clear();
    jsonwriter::write(out, jsonwriter::Object{[](auto&) { }});
    EXPECT_EQ(to_str(out), "{}");
}

TEST(TestJsonWriter, NestedListAndObject)
{
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, jsonwriter::List{[](auto& list) {
              list.push_back(jsonwriter::Object{[](auto& object) { object["a"] = 1; }});
          }});
    EXPECT_EQ(to_str(out), "[{\"a\":1}]");

    out.clear();
    jsonwriter::write(out, jsonwriter::Object{[](auto& object) {
              object["list"] = jsonwriter::List{[](auto& list) { list.push_back(1); }};
          }});
    EXPECT_EQ(to_str(out), "{\"list\":[1]}");
}

TEST(TestJsonWriter, ExceptionLeavesBufferReusable)
{
    jsonwriter::SimpleBuffer out{};
    EXPECT_THROW(
        jsonwriter::write(out, jsonwriter::List{[](auto& list) {
                  list.push_back(1);
                  throw std::runtime_error{"boom"};
              }}),
        std::runtime_error);

    out.clear();
    jsonwriter::write(out, 42);
    EXPECT_EQ(to_str(out), "42");
}

TEST(TestJsonWriter, ObjectKeyWidths)
{
    const auto check = [&](const std::string_view key, const bool first) {
        GuardedBuffer out{};
        jsonwriter::write(out, jsonwriter::Object{[&](auto& object) {
                              if (!first) {
                                  object["head"] = 0;
                              }
                              object[key] = 1;
                              object["tail"] = 2;
                          }});

        const std::string prefix{first ? "{" : "{\"head\":0,"};
        EXPECT_EQ(to_str(out), prefix + to_json_string(key) + ":1,\"tail\":2}");
        EXPECT_TRUE(out.ok());
    };

    const char specials[]{'"', '\\', '\b', '\f', '\n', '\r', '\t', '\x01', '\x1f'};
    const size_t lengths[]{0, 1, 7, 8, 15, 16, 17, 63, 64, 65, 127, 128, 129, 200};

    for (const size_t len : lengths) {
        for (const char special : specials) {
            std::string key(len, 'a');
            const size_t positions[]{size_t{0}, len / 2, len == 0 ? size_t{0} : len - 1};
            for (const size_t pos : positions) {
                if (pos < len) {
                    key[pos] = special;
                }
                for (const bool first : {true, false}) {
                    check(key, first);
                }
            }
        }
        // Escape-free key of the same width exercises the bulk copy path.
        for (const bool first : {true, false}) {
            check(std::string(len, 'a'), first);
        }
    }

    // Maximum expansion: every character escapes to six bytes. This is the only
    // key shape that reaches the worst case reservation of the fused path (128
    // characters) and of the Formatter<std::string_view> fallback (more than
    // 128). The GuardedBuffer above turns an undersized reservation into a test
    // failure instead of a silent overrun.
    constexpr size_t MAX_FUSED_KEY{128};  // must match ObjectProxy::operator[]
    const size_t max_expansion_lengths[]{16, MAX_FUSED_KEY, MAX_FUSED_KEY + 1, 200};
    for (const size_t len : max_expansion_lengths) {
        for (const char special : {'"', '\n', '\x01'}) {
            for (const bool first : {true, false}) {
                check(std::string(len, special), first);
            }
        }
    }

    // Embedded NUL: std::string_view carries the length, so the key must be
    // escaped from the size rather than from the terminating NUL.
    for (const bool first : {true, false}) {
        check(std::string_view{"a\0b", 3}, first);
    }
}

TEST(TestJsonWriter, ListOutlivesCallbackTemporary)
{
    std::weak_ptr<int> lifetime;
    const auto make_list = [&lifetime] {
        const auto token = std::make_shared<int>(42);
        lifetime = token;
        return jsonwriter::List{[token](auto& list) { list.push_back(*token); }};
    };

    const auto list = make_list();
    EXPECT_FALSE(lifetime.expired());

    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, list);
    EXPECT_EQ(to_str(out), "[42]");
}

TEST(TestJsonWriter, ObjectOutlivesCallbackTemporary)
{
    std::weak_ptr<int> lifetime;
    const auto make_object = [&lifetime] {
        const auto token = std::make_shared<int>(42);
        lifetime = token;
        return jsonwriter::Object{[token](auto& object) { object["k"] = *token; }};
    };

    const auto object = make_object();
    EXPECT_FALSE(lifetime.expired());

    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, object);
    EXPECT_EQ(to_str(out), "{\"k\":42}");
}

enum class SomeEnum { RED, GREEN, BLUE };

template<>
struct jsonwriter::Formatter<SomeEnum>
{
    static void write(Buffer& buffer, const SomeEnum value)
    {
        switch (value) {
            case SomeEnum::RED:
                buffer.append("\"red\"");
                return;
            case SomeEnum::GREEN:
                buffer.append("\"green\"");
                return;
            case SomeEnum::BLUE:
                buffer.append("\"blue\"");
                return;
            default:
                buffer.append("\"n/a\"");
                return;
        }
    }
};

TEST(TestJsonWriter, CustomEnumLabel)
{
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, SomeEnum::GREEN);
    EXPECT_EQ(to_str(out), "\"green\"");
}

struct SomeStruct
{
    int a{42};
};

template<>
struct jsonwriter::Formatter<SomeStruct>
{
    static void write(Buffer& buffer, const SomeStruct& value)
    {
        jsonwriter::write(buffer, jsonwriter::Object{[&value, &buffer](auto& object) {
                              object["a"] = value.a;
                              object["ctx"] = buffer.context.get<std::string>();
                          }});
    }
};

TEST(TestJsonWriter, CustomStructWithContext)
{
    std::string context{"hello"};
    jsonwriter::SimpleBuffer out{};
    out.context.set(context);
    jsonwriter::write(out, SomeStruct{});
    EXPECT_EQ(to_str(out), "{\"a\":42,\"ctx\":\"hello\"}");
}

TEST(TestJsonWriter, CustomStructWithBuiltInFormatter)
{
    struct OtherStruct
    {
        int b{666};

        void write(jsonwriter::Buffer& buffer)
        {
            jsonwriter::write(buffer,
                              jsonwriter::Object{[this](auto& object) { object["b"] = b; }});
        }
    };

    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, OtherStruct{});
    EXPECT_EQ(to_str(out), "{\"b\":666}");
}

TEST(TestJsonWriter, CustomStructWithBuiltInFormatter_Const)
{
    struct OtherStruct
    {
        int b{666};

        void write(jsonwriter::Buffer& buffer) const
        {
            jsonwriter::write(buffer,
                              jsonwriter::Object{[this](auto& object) { object["b"] = b; }});
        }
    };

    jsonwriter::SimpleBuffer out{};
    const OtherStruct s{};
    jsonwriter::write(out, s);
    EXPECT_EQ(to_str(out), "{\"b\":666}");
}

struct OverloadedWrite
{
    void write(jsonwriter::Buffer& buffer) { buffer.append("member"); }
    void write(int) { }
};

struct TemplatedWrite
{
    template<typename B>
    void write(B& buffer) { buffer.append("member"); }
};

struct NonConstWrite
{
    void write(jsonwriter::Buffer&) { }
};

template<>
struct jsonwriter::Formatter<NonConstWrite>
{
    static void write(Buffer& buffer, const NonConstWrite&) { buffer.append("formatter"); }
};

TEST(TestJsonWriter, WriteMemberDetection)
{
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, OverloadedWrite{});
    EXPECT_EQ(to_str(out), "member");

    out.clear();
    jsonwriter::write(out, TemplatedWrite{});
    EXPECT_EQ(to_str(out), "member");

    out.clear();
    const NonConstWrite value{};
    jsonwriter::write(out, value);
    EXPECT_EQ(to_str(out), "formatter");
}

TEST(TestJsonWriterDeathTest, ObjectKeyWithoutValue)
{
#ifndef NDEBUG
    jsonwriter::SimpleBuffer out{};
    jsonwriter::ObjectProxy proxy{out};
    EXPECT_DEATH(
        {
            auto&& pending = proxy["k"];
            (void)pending;
        },
        "ObjectProxy key without a value");
#endif
}

TEST(TestJsonWriterDeathTest, ObjectKeyAssignedTwice)
{
#ifndef NDEBUG
    jsonwriter::SimpleBuffer out{};
    jsonwriter::ObjectProxy proxy{out};
    EXPECT_DEATH(
        {
            auto&& value = proxy["k"];
            value = 1;
            value = 2;
        },
        "ObjectProxy value assigned twice");
#endif
}

#ifdef NDEBUG
TEST(TestJsonWriter, ObjectKeyAssignedTwiceKeepsFirstValue)
{
    jsonwriter::SimpleBuffer out{};
    jsonwriter::write(out, jsonwriter::Object{[](auto& object) {
                          auto&& value = object["k"];
                          value = 1;
                          value = 2;
                      }});
    EXPECT_EQ(to_str(out), "{\"k\":1}");
}
#endif

struct JsonValue
{
    const nlohmann::json& value;
};

template<>
struct jsonwriter::Formatter<JsonValue>
{
    static void write(Buffer& buffer, const JsonValue& wrapped)
    {
        const auto& value = wrapped.value;
        switch (value.type()) {
            case nlohmann::json::value_t::null:
                jsonwriter::write(buffer, std::nullopt);
                break;
            case nlohmann::json::value_t::boolean:
                jsonwriter::write(buffer, value.get<bool>());
                break;
            case nlohmann::json::value_t::number_integer:
                jsonwriter::write(buffer, value.get<int64_t>());
                break;
            case nlohmann::json::value_t::number_unsigned:
                jsonwriter::write(buffer, value.get<uint64_t>());
                break;
            case nlohmann::json::value_t::number_float:
                jsonwriter::write(buffer, value.get<double>());
                break;
            case nlohmann::json::value_t::string:
                jsonwriter::write(buffer, std::string_view{value.get_ref<const std::string&>()});
                break;
            case nlohmann::json::value_t::array:
                jsonwriter::write(buffer, jsonwriter::List{[&value](auto& list) {
                                      for (const auto& element : value) {
                                          list.push_back(JsonValue{element});
                                      }
                                  }});
                break;
            case nlohmann::json::value_t::object:
                jsonwriter::write(buffer, jsonwriter::Object{[&value](auto& object) {
                                      for (auto it = value.begin(); it != value.end(); ++it) {
                                          object[it.key()] = JsonValue{it.value()};
                                      }
                                  }});
                break;
            case nlohmann::json::value_t::binary:
            case nlohmann::json::value_t::discarded:
            default:
                break;
        }
    }
};

static nlohmann::json random_json(std::mt19937& engine, const int depth)
{
    std::uniform_int_distribution<int> kind_distribution{0, depth < 3 ? 7 : 5};
    switch (kind_distribution(engine)) {
        case 0:
            return nlohmann::json{};
        case 1: {
            std::uniform_int_distribution<int> bool_distribution{0, 1};
            return bool_distribution(engine) != 0;
        }
        case 2: {
            std::uniform_int_distribution<int64_t> integer_distribution{
                std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()};
            return integer_distribution(engine);
        }
        case 3: {
            std::uniform_int_distribution<uint64_t> integer_distribution{
                std::numeric_limits<uint64_t>::min(), std::numeric_limits<uint64_t>::max()};
            return integer_distribution(engine);
        }
        case 4: {
            std::uniform_int_distribution<uint64_t> bits_distribution;
            uint64_t bits;
            double value;
            do {
                bits = bits_distribution(engine);
                std::memcpy(&value, &bits, sizeof(value));
            } while (!std::isfinite(value));
            return value;
        }
        case 5: {
            static constexpr char charset[] =
                "abcdefghijklmnopqrstuvwxyz0123456789\"\\\n\x01";
            std::uniform_int_distribution<size_t> length_distribution{0, 20};
            std::uniform_int_distribution<size_t> char_distribution{0, sizeof(charset) - 2};
            std::string result(length_distribution(engine), 'a');
            for (char& ch : result) {
                ch = charset[char_distribution(engine)];
            }
            return result;
        }
        case 6: {
            std::uniform_int_distribution<size_t> size_distribution{0, 4};
            nlohmann::json result = nlohmann::json::array();
            const size_t count = size_distribution(engine);
            for (size_t i{0}; i < count; ++i) {
                result.push_back(random_json(engine, depth + 1));
            }
            return result;
        }
        case 7: {
            std::uniform_int_distribution<size_t> size_distribution{0, 4};
            nlohmann::json result = nlohmann::json::object();
            const size_t count = size_distribution(engine);
            for (size_t i{0}; i < count; ++i) {
                result["k" + std::to_string(i)] = random_json(engine, depth + 1);
            }
            return result;
        }
        default:
            return nlohmann::json{};
    }
}

TEST(TestJsonWriter, RoundTripThroughNlohmann)
{
    std::mt19937 engine{424242};
    for (int iteration{0}; iteration < 500; ++iteration) {
        const auto expected = random_json(engine, 0);

        jsonwriter::SimpleBuffer out{};
        jsonwriter::write(out, JsonValue{expected});

        const auto parsed = nlohmann::json::parse(std::string{out.begin(), out.end()});
        EXPECT_EQ(parsed, expected) << "iteration=" << iteration
                                     << " output=" << to_str(out);
    }
}
