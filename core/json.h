// A JSON value: null, true or false, a number, a string, an array, or an object whose keys stay in the order of
// the alphabet. Reads the text of RFC 8259, with // and /* */ comments when asked, and writes it back.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iosfwd>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace theseus {

namespace json_detail {
template <class T, class = void> struct is_map : std::false_type {};
template <class T>
struct is_map<T, std::void_t<typename T::key_type, typename T::mapped_type>>
    : std::is_convertible<std::string, typename T::key_type> {};
} // namespace json_detail

class Json {
public:
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;

    enum class value_t : std::uint8_t { null, object, array, string, boolean, number_integer, number_unsigned, number_float };

    // Bad text, a missing key or index, or a value of the wrong type.
    struct exception : std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : v_(b) {}
    template <class T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
    Json(T n) {
        if constexpr (std::is_signed_v<T>)
            v_ = static_cast<std::int64_t>(n);
        else
            v_ = static_cast<std::uint64_t>(n);
    }
    template <class T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
    Json(T x) : v_(static_cast<double>(x)) {}
    Json(const char *s) : v_(std::string(s)) {}
    Json(std::string s) : v_(std::move(s)) {}
    Json(std::string_view s) : v_(std::string(s)) {}
    Json(Array a) : v_(std::move(a)) {}
    Json(Object o) : v_(std::move(o)) {}
    // Pairs of a string and a value make an object, anything else an array: {{"a", 1}} is {"a": 1}.
    Json(std::initializer_list<Json> list);
    // A vector, list or set of anything that makes a value.
    template <class C, class E = typename C::value_type,
              std::enable_if_t<!std::is_convertible_v<C, std::string_view> && std::is_constructible_v<Json, E> &&
                                   !std::is_same_v<C, Array> && !std::is_same_v<C, Json>,
                               int> = 0>
    Json(const C &list) : v_(Array(list.begin(), list.end())) {}
    // A map from strings to anything that makes a value.
    template <class M, std::enable_if_t<json_detail::is_map<M>::value && !std::is_same_v<M, Object> &&
                                            std::is_constructible_v<Json, typename M::mapped_type>,
                                        int> = 0>
    Json(const M &map) : v_(Object()) {
        for (const auto &[k, v] : map)
            std::get<Object>(v_).emplace(k, v);
    }

    static Json array(std::initializer_list<Json> list = {}) { return Array(list.begin(), list.end()); }
    static Json object(std::initializer_list<Json> list = {});

    // Throws exception with the line and column of the first fault.
    static Json parse(std::string_view text, bool comments = false);
    static Json parse(std::istream &in, bool comments = false);
    // Compact with no indent, else one item on each line.
    std::string dump(int indent = -1) const;

    value_t type() const { return static_cast<value_t>(v_.index()); }
    bool is_null() const { return type() == value_t::null; }
    bool is_boolean() const { return type() == value_t::boolean; }
    bool is_number() const { return is_number_integer() || is_number_float(); }
    bool is_number_integer() const { return type() == value_t::number_integer || type() == value_t::number_unsigned; }
    bool is_number_unsigned() const { return type() == value_t::number_unsigned; }
    bool is_number_float() const { return type() == value_t::number_float; }
    bool is_string() const { return type() == value_t::string; }
    bool is_array() const { return type() == value_t::array; }
    bool is_object() const { return type() == value_t::object; }
    bool is_primitive() const { return !is_array() && !is_object(); }
    bool is_structured() const { return is_array() || is_object(); }
    const char *type_name() const;

    // Arrays and objects count their items, null is empty, anything else counts one.
    std::size_t size() const;
    bool empty() const { return size() == 0; }
    void clear(); // keeps the type

    template <class T> T get() const;
    const std::string &str() const; // of a string, without a copy
    // So that "std::string s = j" and "double d = j" work, as with get().
    template <class T, std::enable_if_t<!std::is_pointer_v<T> && !std::is_same_v<T, Json> && !std::is_same_v<T, char> &&
                                            !std::is_same_v<T, std::string_view> &&
                                            !std::is_same_v<T, std::initializer_list<char>>,
                                        int> = 0>
    operator T() const {
        return get<T>();
    }
    template <class T> T value(std::string_view key, const T &otherwise) const;
    std::string value(std::string_view key, const char *otherwise) const { return value(key, std::string(otherwise)); }

    // A null becomes an object or an array when used as one.
    Json &operator[](std::string_view key);
    const Json &operator[](std::string_view key) const { return at(key); }
    Json &operator[](std::size_t i);
    const Json &operator[](std::size_t i) const { return at(i); }
    Json &at(std::string_view key);
    const Json &at(std::string_view key) const;
    Json &at(std::size_t i);
    const Json &at(std::size_t i) const;
    Json &front() { return at(0); }
    const Json &front() const { return at(0); }
    Json &back() { return at(size() - 1); }
    const Json &back() const { return at(size() - 1); }

    bool contains(std::string_view key) const { return is_object() && object_().count(key); }
    std::size_t count(std::string_view key) const { return contains(key) ? 1 : 0; }
    std::size_t erase(std::string_view key);
    void erase(std::size_t i);
    void push_back(Json j);
    template <class... A> Json &emplace_back(A &&...a) { return array_().emplace_back(std::forward<A>(a)...); }
    // Copies the items of another object over these.
    void update(const Json &other);

    // The key and value of each item of an object, for "for (auto &[key, value] : j.items())".
    Object &items();
    const Object &items() const;

    // Iterates over the values of an array or object, or over the one value of anything else but null.
    template <bool Const> class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Json;
        using difference_type = std::ptrdiff_t;
        using pointer = std::conditional_t<Const, const Json *, Json *>;
        using reference = std::conditional_t<Const, const Json &, Json &>;
        using ObjectIt = std::conditional_t<Const, Object::const_iterator, Object::iterator>;
        using ArrayIt = std::conditional_t<Const, Array::const_iterator, Array::iterator>;

        Iterator() = default;
        Iterator(pointer of, ObjectIt o) : of_(of), place_(o) {}
        Iterator(pointer of, ArrayIt a) : of_(of), place_(a) {}
        Iterator(pointer of, bool past) : of_(of), place_(past) {}
        operator Iterator<true>() const {
            if (auto *o = std::get_if<1>(&place_))
                return {of_, typename Iterator<true>::ObjectIt(*o)};
            if (auto *a = std::get_if<2>(&place_))
                return {of_, typename Iterator<true>::ArrayIt(*a)};
            return {of_, std::get<3>(place_)};
        }

        reference operator*() const {
            if (auto *o = std::get_if<1>(&place_))
                return (*o)->second;
            if (auto *a = std::get_if<2>(&place_))
                return **a;
            return *of_;
        }
        pointer operator->() const { return &**this; }
        reference value() const { return **this; }
        const std::string &key() const {
            if (auto *o = std::get_if<1>(&place_))
                return (*o)->first;
            throw exception("only the items of an object have keys");
        }
        Iterator &operator++() {
            if (auto *o = std::get_if<1>(&place_))
                ++*o;
            else if (auto *a = std::get_if<2>(&place_))
                ++*a;
            else
                std::get<3>(place_) = true;
            return *this;
        }
        Iterator operator++(int) {
            Iterator was = *this;
            ++*this;
            return was;
        }
        bool operator==(const Iterator &o) const { return place_ == o.place_; }

    private:
        friend class Json;
        pointer of_ = nullptr;
        std::variant<std::monostate, ObjectIt, ArrayIt, bool> place_;
    };
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    iterator begin();
    iterator end();
    const_iterator begin() const;
    const_iterator end() const;
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    iterator find(std::string_view key);
    const_iterator find(std::string_view key) const;
    iterator erase(const_iterator it);
    std::pair<iterator, bool> emplace(std::string key, Json j);
    // Puts the values from first to last into an array before at.
    iterator insert(const_iterator at, const_iterator first, const_iterator last);
    iterator insert(const_iterator at, Json j);

    // Numbers are equal if their values are, whatever their types.
    friend bool operator==(const Json &a, const Json &b);
    friend bool operator<(const Json &a, const Json &b);
    // Exact matches, so that "j == 5" does not also mean "int(j) == 5".
    template <class S, std::enable_if_t<std::is_scalar_v<S>, int> = 0> friend bool operator==(const Json &a, S b) {
        return a == Json(b);
    }
    friend std::ostream &operator<<(std::ostream &, const Json &);

private:
    std::variant<std::nullptr_t, Object, Array, std::string, bool, std::int64_t, std::uint64_t, double> v_;

    [[noreturn]] void wrong(const char *wanted) const;
    Object &object_();
    const Object &object_() const;
    Array &array_();
    const Array &array_() const;
    double number_() const;
};

template <class T> T Json::get() const {
    using U = std::remove_cv_t<T>;
    if constexpr (std::is_same_v<U, Json>) {
        return *this;
    } else if constexpr (std::is_same_v<U, bool>) {
        if (!is_boolean())
            wrong("boolean");
        return std::get<bool>(v_);
    } else if constexpr (std::is_arithmetic_v<U>) {
        if (auto *i = std::get_if<std::int64_t>(&v_))
            return static_cast<U>(*i);
        if (auto *u = std::get_if<std::uint64_t>(&v_))
            return static_cast<U>(*u);
        return static_cast<U>(number_());
    } else if constexpr (std::is_same_v<U, std::string>) {
        if (!is_string())
            wrong("string");
        return std::get<std::string>(v_);
    } else if constexpr (json_detail::is_map<U>::value) {
        U out;
        for (const auto &[k, v] : object_())
            out.emplace(k, v.template get<typename U::mapped_type>());
        return out;
    } else {
        U out;
        for (const Json &e : array_())
            out.insert(out.end(), e.template get<typename U::value_type>());
        return out;
    }
}

template <class T> T Json::value(std::string_view key, const T &otherwise) const {
    if (!is_object())
        wrong("object");
    auto it = object_().find(key);
    return it == object_().end() ? otherwise : it->second.template get<T>();
}

} // namespace theseus
