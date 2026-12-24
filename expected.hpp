// std::expected (C++23) from scratch, on a C++20 compiler. Room that holds
// either a T (the value) or an E (the error), plus a bool saying which is
// alive. Same lifetime bookkeeping as optional; the difference is that the
// "no value" state is not empty, it carries an error.
//
//   expected<double, int>:  | val_ or err_ (same bytes) | has_value_ | padding |
//
// Left out: expected<void, E>, swap, the && overloads of the monadic
// functions, and transform() to a void result.
#pragma once

#include <cassert>
#include <concepts>
#include <exception>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace koen {

// Marks a value as the error, so expected<int, int> can tell the two apart.
template <typename E>
class unexpected {
public:
    constexpr explicit unexpected(E error) : error_(std::move(error)) {}

    constexpr const E& error() const& noexcept { return error_; }
    constexpr E&       error() &      noexcept { return error_; }
    constexpr E&&      error() &&     noexcept { return std::move(error_); }

private:
    E error_;
};
template <typename E> unexpected(E) -> unexpected<E>;

// Tag: construct the error in place. The int keeps {} from becoming an unexpect_t.
struct unexpect_t {
    explicit constexpr unexpect_t(int) noexcept {}
};
inline constexpr unexpect_t unexpect{0};

// Thrown by value() when an error is alive; carries that error.
template <typename E>
class bad_expected_access : public std::exception {
public:
    explicit bad_expected_access(E error) : error_(std::move(error)) {}
    const char* what() const noexcept override { return "bad expected access"; }
    const E& error() const noexcept { return error_; }

private:
    E error_;
};

namespace detail {
template <typename X> inline constexpr bool is_unexpected = false;
template <typename G> inline constexpr bool is_unexpected<unexpected<G>> = true;
}

template <typename T, typename E>
class expected {
    static_assert(!std::is_reference_v<T> && !std::is_void_v<T>,
                  "expected<void, E> and references are left out of this version");

public:
    using value_type      = T;
    using error_type      = E;
    using unexpected_type = unexpected<E>;

    expected() requires std::default_initializable<T> { construct_value(); }   // a default T, like std

    // The constraints keep this away from things with their own constructor:
    // another expected, an unexpected<G>, and the two tags.
    template <typename U = T>
        requires std::constructible_from<T, U&&>
              && (!std::is_same_v<std::remove_cvref_t<U>, expected>)
              && (!std::is_same_v<std::remove_cvref_t<U>, std::in_place_t>)
              && (!std::is_same_v<std::remove_cvref_t<U>, unexpect_t>)
              && (!detail::is_unexpected<std::remove_cvref_t<U>>)
    expected(U&& value) { construct_value(std::forward<U>(value)); }

    template <typename G>
        requires std::constructible_from<E, const G&>
    expected(const unexpected<G>& u) { construct_error(u.error()); }

    template <typename G>
        requires std::constructible_from<E, G&&>
    expected(unexpected<G>&& u) { construct_error(std::move(u).error()); }

    template <typename... Args>
    explicit expected(std::in_place_t, Args&&... args) { construct_value(std::forward<Args>(args)...); }

    template <typename... Args>
    explicit expected(unexpect_t, Args&&... args) { construct_error(std::forward<Args>(args)...); }

    expected(const expected& other) {
        if (other.has_value_) construct_value(other.val_);
        else                  construct_error(other.err_);
    }

    expected(expected&& other) noexcept(std::is_nothrow_move_constructible_v<T> &&
                                        std::is_nothrow_move_constructible_v<E>) {
        if (other.has_value_) construct_value(std::move(other.val_));
        else                  construct_error(std::move(other.err_));
    }

    ~expected() { destroy(); }

    // Four cases: value<-value and error<-error assign in place; the other two
    // switch sides, which is dangerous: if constructing the new member throws
    // after the old one is destroyed, the expected holds nothing, a state it
    // cannot express. reinit() is written so that cannot happen.
    expected& operator=(const expected& other) {
        if (has_value_ && other.has_value_)        val_ = other.val_;
        else if (!has_value_ && !other.has_value_) err_ = other.err_;
        else if (other.has_value_) { reinit(val_, err_, other.val_); has_value_ = true;  }
        else                       { reinit(err_, val_, other.err_); has_value_ = false; }
        return *this;
    }

    expected& operator=(expected&& other) noexcept(
        std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T> &&
        std::is_nothrow_move_constructible_v<E> && std::is_nothrow_move_assignable_v<E>) {
        if (has_value_ && other.has_value_)        val_ = std::move(other.val_);
        else if (!has_value_ && !other.has_value_) err_ = std::move(other.err_);
        else if (other.has_value_) { reinit(val_, err_, std::move(other.val_)); has_value_ = true;  }
        else                       { reinit(err_, val_, std::move(other.err_)); has_value_ = false; }
        return *this;
    }

    template <typename U = T>
        requires (!std::is_same_v<std::remove_cvref_t<U>, expected>)
              && (!detail::is_unexpected<std::remove_cvref_t<U>>)
              && std::constructible_from<T, U&&> && std::is_assignable_v<T&, U&&>
    expected& operator=(U&& value) {
        if (has_value_) val_ = std::forward<U>(value);
        else { reinit(val_, err_, std::forward<U>(value)); has_value_ = true; }
        return *this;
    }

    template <typename G>
        requires std::constructible_from<E, const G&> && std::is_assignable_v<E&, const G&>
    expected& operator=(const unexpected<G>& u) {
        if (!has_value_) err_ = u.error();
        else { reinit(err_, val_, u.error()); has_value_ = false; }
        return *this;
    }

    // emplace has no fallback plan, so std requires a nothrow constructor here.
    template <typename... Args>
        requires std::is_nothrow_constructible_v<T, Args...>
    T& emplace(Args&&... args) noexcept {
        destroy();
        construct_value(std::forward<Args>(args)...);
        return val_;
    }

    bool has_value() const noexcept { return has_value_; }
    explicit operator bool() const noexcept { return has_value_; }

    // Unchecked, UB when an error is alive in std; the asserts catch that in debug builds.
    T&       operator*()        { assert(has_value_); return val_; }
    const T& operator*()  const { assert(has_value_); return val_; }
    T*       operator->()       { assert(has_value_); return std::addressof(val_); }
    const T* operator->() const { assert(has_value_); return std::addressof(val_); }

    T& value() & {
        if (!has_value_) throw bad_expected_access<E>(err_);
        return val_;
    }
    const T& value() const& {
        if (!has_value_) throw bad_expected_access<E>(err_);
        return val_;
    }
    T&& value() && {
        if (!has_value_) throw bad_expected_access<E>(std::move(err_));
        return std::move(val_);
    }

    E&       error()       { assert(!has_value_); return err_; }
    const E& error() const { assert(!has_value_); return err_; }

    template <typename U>
    T value_or(U&& fallback) const {
        if (has_value_) return val_;
        return static_cast<T>(std::forward<U>(fallback));
    }

    template <typename G>
    E error_or(G&& fallback) const {
        if (!has_value_) return err_;
        return static_cast<E>(std::forward<G>(fallback));
    }

    // Monadic operations: each applies f on one side only, the other side
    // passes through untouched. Chains of these replace
    // `auto r = step(); if (!r) return r.error();`.
    //
    //   and_then(f)         f: T -> expected<U, E>
    //   transform(f)        f: T -> U, wrapped
    //   or_else(f)          f: E -> expected<T, G>
    //   transform_error(f)  f: E -> G, wrapped

    template <typename F>
    auto and_then(F&& f) const& {
        using R = std::remove_cvref_t<std::invoke_result_t<F, const T&>>;
        static_assert(std::is_same_v<typename R::error_type, E>,
                      "and_then: f must return an expected<U, E> with the same E");
        if (has_value_) return std::invoke(std::forward<F>(f), val_);
        return R(unexpect, err_);
    }

    template <typename F>
    auto transform(F&& f) const& {
        using U = std::remove_cvref_t<std::invoke_result_t<F, const T&>>;
        if (has_value_) return expected<U, E>(std::in_place, std::invoke(std::forward<F>(f), val_));
        return expected<U, E>(unexpect, err_);
    }

    template <typename F>
    auto or_else(F&& f) const& {
        using R = std::remove_cvref_t<std::invoke_result_t<F, const E&>>;
        static_assert(std::is_same_v<typename R::value_type, T>,
                      "or_else: f must return an expected<T, G> with the same T");
        if (has_value_) return R(std::in_place, val_);
        return std::invoke(std::forward<F>(f), err_);
    }

    template <typename F>
    auto transform_error(F&& f) const& {
        using G = std::remove_cvref_t<std::invoke_result_t<F, const E&>>;
        if (has_value_) return expected<T, G>(std::in_place, val_);
        return expected<T, G>(unexpect, std::invoke(std::forward<F>(f), err_));
    }

    friend bool operator==(const expected& a, const expected& b) {
        if (a.has_value_ != b.has_value_) return false;
        return a.has_value_ ? a.val_ == b.val_ : a.err_ == b.err_;
    }
    friend bool operator==(const expected& a, const T& value) {
        return a.has_value_ && a.val_ == value;
    }
    template <typename G>
    friend bool operator==(const expected& a, const unexpected<G>& u) {
        return !a.has_value_ && a.err_ == u.error();
    }

private:
    // The flag is set after the constructor finished, so a throwing constructor
    // never leaves a lie behind.
    template <typename... Args>
    void construct_value(Args&&... args) {
        std::construct_at(std::addressof(val_), std::forward<Args>(args)...);
        has_value_ = true;
    }
    template <typename... Args>
    void construct_error(Args&&... args) {
        std::construct_at(std::addressof(err_), std::forward<Args>(args)...);
        has_value_ = false;
    }

    void destroy() noexcept {
        if (has_value_) std::destroy_at(std::addressof(val_));
        else            std::destroy_at(std::addressof(err_));
    }

    // Replace the alive old_member by a New built from args, without ever being
    // left with neither. Three strategies, chosen at compile time:
    //   a) New cannot throw on construction: destroy old, construct new;
    //   b) New cannot throw on move: build it in a temporary first, then swap in;
    //   c) otherwise move old into a backup, try, and on failure move it back.
    // std::expected does the same and requires that at least one is possible.
    template <typename New, typename Old, typename... Args>
    void reinit(New& new_member, Old& old_member, Args&&... args) {
        if constexpr (std::is_nothrow_constructible_v<New, Args...>) {
            std::destroy_at(std::addressof(old_member));
            std::construct_at(std::addressof(new_member), std::forward<Args>(args)...);
        } else if constexpr (std::is_nothrow_move_constructible_v<New>) {
            New temp(std::forward<Args>(args)...);
            std::destroy_at(std::addressof(old_member));
            std::construct_at(std::addressof(new_member), std::move(temp));
        } else {
            static_assert(std::is_nothrow_move_constructible_v<Old>,
                          "reinit needs a nothrow way to construct New or to move Old");
            Old backup(std::move(old_member));
            std::destroy_at(std::addressof(old_member));
            try {
                std::construct_at(std::addressof(new_member), std::forward<Args>(args)...);
            } catch (...) {
                std::construct_at(std::addressof(old_member), std::move(backup));
                throw;
            }
        }
    }

    // The union reserves bytes for the larger of T and E and constructs or
    // destroys nothing by itself.
    union {
        T val_;
        E err_;
    };
    bool has_value_ = false;
};

} // namespace koen
