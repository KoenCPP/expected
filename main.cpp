// Tests for koen::expected. Tracer logs every special member call so the
// reinit strategies become visible; Bomb throws on copy to test the strong
// exception guarantee of assignment.
#include "expected.hpp"

#undef NDEBUG                           // the asserts are the tests, keep them in Release too
#include <cassert>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

struct Tracer {
    static inline std::string log;
    std::string name;

    Tracer(std::string n) : name(std::move(n)) { log += "ctor(" + name + ") "; }
    Tracer(const Tracer& o) : name(o.name)     { log += "copy(" + name + ") "; }
    Tracer(Tracer&& o) noexcept : name(o.name) { log += "move(" + name + ") "; }
    Tracer& operator=(const Tracer& o) { name = o.name; log += "copy=(" + name + ") "; return *this; }
    Tracer& operator=(Tracer&& o) noexcept { name = o.name; log += "move=(" + name + ") "; return *this; }
    ~Tracer() { log += "dtor(" + name + ") "; }
};

// Throws on copy while armed. The flag is set at run time so the optimiser
// cannot prove the throw unconditional and warn about unreachable code after it.
struct Bomb {
    static inline bool armed = false;
    Bomb() = default;
    Bomb(const Bomb&) { if (armed) throw std::runtime_error("boom"); }
    Bomb& operator=(const Bomb&) = default;
};

// Typical use: parsing can fail, and the caller wants to know why.
static koen::expected<int, std::string> parse_int(const std::string& text)
{
    if (text.empty()) return koen::unexpected("empty input");
    int value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return koen::unexpected("not a digit: " + std::string(1, c));
        value = value * 10 + (c - '0');
    }
    return value;
}

static void test_default_holds_a_value()
{
    koen::expected<int, std::string> e;
    assert(e.has_value());
    assert(e && *e == 0);
}

static void test_value_and_error_construction()
{
    koen::expected<int, std::string> ok = 42;
    assert(ok && *ok == 42 && ok.value() == 42);

    koen::expected<int, std::string> bad = koen::unexpected("nope");
    assert(!bad);
    assert(bad.error() == "nope");

    koen::expected<std::string, int> in_place(std::in_place, 3, 'x');
    assert(in_place->size() == 3);

    koen::expected<std::string, int> in_place_error(koen::unexpect, 7);
    assert(!in_place_error && in_place_error.error() == 7);
}

static void test_value_throws_and_carries_the_error()
{
    koen::expected<int, std::string> bad = koen::unexpected("boom");
    bool threw = false;
    try {
        (void)bad.value();
    } catch (const koen::bad_expected_access<std::string>& ex) {
        threw = true;
        assert(ex.error() == "boom");
    }
    assert(threw);
}

static void test_value_or_and_error_or()
{
    koen::expected<int, std::string> ok = 1, bad = koen::unexpected("e");
    assert(ok.value_or(9) == 1);
    assert(bad.value_or(9) == 9);
    assert(ok.error_or("fine") == "fine");
    assert(bad.error_or("fine") == "e");
}

static void test_assignment_four_rows()
{
    koen::expected<Tracer, std::string> a(std::in_place, "A"), b(std::in_place, "B");
    koen::expected<Tracer, std::string> e1(koen::unexpect, "e1"), e2(koen::unexpect, "e2");

    Tracer::log.clear();
    a = b;                                                    // value <- value: copy assignment
    assert(Tracer::log == "copy=(B) ");

    Tracer::log.clear();
    e1 = b;                                                   // error <- value: reinit strategy b
    assert(Tracer::log == "copy(B) move(B) dtor(B) ");       // copy into a temporary, move in, temporary dies
    assert(e1 && e1->name == "B");

    Tracer::log.clear();
    a = e2;                                                   // value <- error: the Tracer dies
    assert(Tracer::log == "dtor(B) ");
    assert(!a && a.error() == "e2");

    Tracer::log.clear();
    e2 = koen::unexpected("e3");                              // error <- error: string assignment
    assert(Tracer::log.empty());
    assert(e2.error() == "e3");
}

static void test_failed_assignment_leaves_target_unchanged()
{
    koen::expected<Bomb, int> target(koen::unexpect, 5);
    koen::expected<Bomb, int> source(std::in_place);

    Bomb::armed = true;
    bool threw = false;
    try {
        target = source;                                      // reinit strategy c: backup the int, restore it
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Bomb::armed = false;
    assert(threw);
    assert(!target && target.error() == 5);                   // as if nothing happened
}

static void test_emplace()
{
    koen::expected<int, std::string> e = koen::unexpected("x");
    e.emplace(5);
    assert(e && *e == 5);
}

static void test_monadic_chain()
{
    const auto halve = [](int x) -> koen::expected<int, std::string> {
        if (x % 2 != 0) return koen::unexpected("odd");
        return x / 2;
    };
    const auto to_text = [](int x) { return std::to_string(x); };

    auto r1 = parse_int("84").and_then(halve).transform(to_text);
    assert(r1 && *r1 == "42");

    auto r2 = parse_int("7").and_then(halve).transform(to_text);   // halve fails, transform is skipped
    assert(!r2 && r2.error() == "odd");

    auto r3 = parse_int("x1").and_then(halve).transform(to_text);  // parse fails, both are skipped
    assert(!r3 && r3.error() == "not a digit: x");

    auto r4 = parse_int("").or_else([](const std::string&) -> koen::expected<int, std::string> {
        return -1;
    });
    assert(r4 && *r4 == -1);

    auto r5 = parse_int("").transform_error([](const std::string& e) { return e.size(); });
    assert(!r5 && r5.error() == std::string("empty input").size());
}

static void test_comparison()
{
    koen::expected<int, std::string> a = 1, b = 1, c = 2, err = koen::unexpected("e");
    assert(a == b);
    assert(a != c);
    assert(a != err);
    assert(a == 1);
    assert(err == koen::unexpected("e"));
}

static void test_typical_use()
{
    assert(parse_int("123") == 123);
    assert(parse_int("12a").error() == "not a digit: a");
}

static void test_size()
{
    static_assert(sizeof(koen::expected<char, char>)  == 2);
    static_assert(sizeof(koen::expected<double, int>) == sizeof(double) + alignof(double));
    static_assert(sizeof(koen::expected<int, double>) == sizeof(double) + alignof(double));
}

int main()
{
    test_default_holds_a_value();
    test_value_and_error_construction();
    test_value_throws_and_carries_the_error();
    test_value_or_and_error_or();
    test_assignment_four_rows();
    test_failed_assignment_leaves_target_unchanged();
    test_emplace();
    test_monadic_chain();
    test_comparison();
    test_typical_use();
    test_size();
    std::cout << "All tests passed.\n";
}
