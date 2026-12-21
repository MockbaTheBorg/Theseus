// SPDX-License-Identifier: AGPL-3.0-or-later
#include "json.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <istream>
#include <iterator>
#include <ostream>

namespace theseus {

namespace {

constexpr int kDeepest = 1000; // arrays and objects inside each other

class Reader {
public:
    Reader(std::string_view text, bool comments) : s_(text), comments_(comments) {}

    Json all() {
        Json j = value(0);
        space();
        if (at_ < s_.size())
            fail("text after the end of the value");
        return j;
    }

private:
    std::string_view s_;
    bool comments_;
    std::size_t at_ = 0;

    [[noreturn]] void fail(const std::string &what) const {
        int line = 1, column = 1;
        for (std::size_t i = 0; i < at_ && i < s_.size(); i++, column++)
            if (s_[i] == '\n')
                line++, column = 0;
        throw Json::exception("line " + std::to_string(line) + ", column " + std::to_string(column) + ": " + what);
    }

    void space() {
        while (at_ < s_.size()) {
            const char c = s_[at_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                at_++;
            } else if (comments_ && c == '/' && at_ + 1 < s_.size() && s_[at_ + 1] == '/') {
                at_ = s_.find('\n', at_);
                if (at_ == std::string_view::npos)
                    at_ = s_.size();
            } else if (comments_ && c == '/' && at_ + 1 < s_.size() && s_[at_ + 1] == '*') {
                const auto end = s_.find("*/", at_ + 2);
                if (end == std::string_view::npos)
                    fail("comment without its end");
                at_ = end + 2;
            } else {
                return;
            }
        }
    }

    bool take(char c) {
        space();
        if (at_ < s_.size() && s_[at_] == c)
            return at_++, true;
        return false;
    }

    void expect(char c, const char *where) {
        if (!take(c))
            fail(std::string("expected '") + c + "' " + where);
    }

    Json value(int depth) {
        if (depth > kDeepest)
            fail("arrays and objects too deep inside each other");
        space();
        if (at_ >= s_.size())
            fail("expected a value");
        const char c = s_[at_];
        if (c == '{') {
            at_++;
            Json::Object o;
            if (take('}'))
                return o;
            do {
                space();
                if (at_ >= s_.size() || s_[at_] != '"')
                    fail("expected a key in quotes");
                std::string key = string();
                expect(':', "after the key");
                o[std::move(key)] = value(depth + 1);
            } while (take(','));
            expect('}', "or ',' in the object");
            return o;
        }
        if (c == '[') {
            at_++;
            Json::Array a;
            if (take(']'))
                return a;
            do
                a.push_back(value(depth + 1));
            while (take(','));
            expect(']', "or ',' in the array");
            return a;
        }
        if (c == '"')
            return string();
        if (c == '-' || (c >= '0' && c <= '9'))
            return number();
        for (auto [word, j] : {std::pair<std::string_view, Json>{"true", true}, {"false", false}, {"null", nullptr}})
            if (s_.substr(at_, word.size()) == word) {
                at_ += word.size();
                return j;
            }
        fail("expected a value");
    }

    unsigned hex4() {
        if (at_ + 4 > s_.size())
            fail("expected four hexadecimal digits");
        unsigned u = 0;
        auto [end, err] = std::from_chars(s_.data() + at_, s_.data() + at_ + 4, u, 16);
        if (err != std::errc() || end != s_.data() + at_ + 4)
            fail("expected four hexadecimal digits");
        at_ += 4;
        return u;
    }

    static void utf8(std::string &out, unsigned u) {
        if (u < 0x80) {
            out += static_cast<char>(u);
        } else if (u < 0x800) {
            out += static_cast<char>(0xC0 | u >> 6);
            out += static_cast<char>(0x80 | (u & 0x3F));
        } else if (u < 0x10000) {
            out += static_cast<char>(0xE0 | u >> 12);
            out += static_cast<char>(0x80 | (u >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (u & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | u >> 18);
            out += static_cast<char>(0x80 | (u >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (u >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (u & 0x3F));
        }
    }

    std::string string() {
        at_++; // the opening quote
        std::string out;
        for (;;) {
            if (at_ >= s_.size())
                fail("string without its closing quote");
            const char c = s_[at_++];
            if (c == '"')
                return out;
            if (static_cast<unsigned char>(c) < 0x20)
                fail("control character in a string");
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= s_.size())
                fail("string without its closing quote");
            switch (const char e = s_[at_++]) {
            case '"': case '\\': case '/': out += e; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned u = hex4();
                if (u >= 0xD800 && u < 0xDC00) {
                    if (s_.substr(at_, 2) != "\\u")
                        fail("half of a surrogate pair");
                    at_ += 2;
                    const unsigned low = hex4();
                    if (low < 0xDC00 || low >= 0xE000)
                        fail("half of a surrogate pair");
                    u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                } else if (u >= 0xDC00 && u < 0xE000) {
                    fail("half of a surrogate pair");
                }
                utf8(out, u);
                break;
            }
            default: at_--, fail("unknown escape in a string");
            }
        }
    }

    Json number() {
        const std::size_t start = at_;
        auto digits = [&] {
            const std::size_t from = at_;
            while (at_ < s_.size() && s_[at_] >= '0' && s_[at_] <= '9')
                at_++;
            if (at_ == from)
                fail("expected a digit");
        };
        bool whole = true;
        if (s_[at_] == '-')
            at_++;
        if (at_ < s_.size() && s_[at_] == '0')
            at_++;
        else
            digits();
        if (at_ < s_.size() && s_[at_] == '.')
            at_++, digits(), whole = false;
        if (at_ < s_.size() && (s_[at_] == 'e' || s_[at_] == 'E')) {
            at_++, whole = false;
            if (at_ < s_.size() && (s_[at_] == '+' || s_[at_] == '-'))
                at_++;
            digits();
        }
        const char *first = s_.data() + start, *last = s_.data() + at_;
        if (whole) {
            if (*first == '-') {
                std::int64_t i;
                if (std::from_chars(first, last, i).ec == std::errc())
                    return i;
            } else {
                std::uint64_t u;
                if (std::from_chars(first, last, u).ec == std::errc())
                    return u;
            }
        }
        double d;
        auto [end, err] = std::from_chars(first, last, d);
        if (err == std::errc::result_out_of_range)
            fail("number too big");
        return d;
    }
};

// The shortest text that reads back as the same double, as 12.5, 0.001, 3.0 or 1e-05.
void write_double(std::string &out, double d) {
    if (!std::isfinite(d)) {
        out += "null";
        return;
    }
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof buf, d, std::chars_format::scientific);
    std::string_view s(buf, static_cast<std::size_t>(r.ptr - buf));
    if (s.front() == '-')
        out += '-', s.remove_prefix(1);
    const auto e = s.find('e');
    std::string digits;
    for (char c : s.substr(0, e))
        if (c != '.')
            digits += c;
    int exponent = 0;
    std::from_chars(s.data() + e + 2, s.data() + s.size(), exponent);
    if (s[e + 1] == '-')
        exponent = -exponent;
    const int k = static_cast<int>(digits.size()), n = exponent + 1; // the value is 0.digits times 10 to the n
    if (k <= n && n <= 15) {
        out += digits + std::string(static_cast<std::size_t>(n - k), '0') + ".0";
    } else if (0 < n && n <= 15) {
        out += digits.substr(0, static_cast<std::size_t>(n)) + "." + digits.substr(static_cast<std::size_t>(n));
    } else if (-4 < n && n <= 0) {
        out += "0." + std::string(static_cast<std::size_t>(-n), '0') + digits;
    } else {
        out += digits.substr(0, 1);
        if (k > 1)
            out += "." + digits.substr(1);
        const int x = n - 1;
        out += x < 0 ? "e-" : "e+";
        if (std::abs(x) < 10)
            out += '0';
        out += std::to_string(std::abs(x));
    }
}

void write_string(std::string &out, std::string_view s) {
    static const char hex[] = "0123456789abcdef";
    out += '"';
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20)
                out += "\\u00", out += hex[c >> 4], out += hex[c & 15];
            else
                out += c;
        }
    }
    out += '"';
}

void write(std::string &out, const Json &j, int indent, int level) {
    auto line = [&](int l) {
        if (indent >= 0)
            out += '\n', out.append(static_cast<std::size_t>(indent * l), ' ');
    };
    switch (j.type()) {
    case Json::value_t::null: out += "null"; break;
    case Json::value_t::boolean: out += j.get<bool>() ? "true" : "false"; break;
    case Json::value_t::number_integer: out += std::to_string(j.get<std::int64_t>()); break;
    case Json::value_t::number_unsigned: out += std::to_string(j.get<std::uint64_t>()); break;
    case Json::value_t::number_float: write_double(out, j.get<double>()); break;
    case Json::value_t::string: write_string(out, j.str()); break;
    case Json::value_t::array: {
        if (j.empty()) {
            out += "[]";
            break;
        }
        out += '[';
        bool first = true;
        for (const Json &e : j) {
            if (!first)
                out += ',';
            first = false;
            line(level + 1);
            write(out, e, indent, level + 1);
        }
        line(level);
        out += ']';
        break;
    }
    case Json::value_t::object: {
        if (j.empty()) {
            out += "{}";
            break;
        }
        out += '{';
        bool first = true;
        for (const auto &[k, v] : j.items()) {
            if (!first)
                out += ',';
            first = false;
            line(level + 1);
            write_string(out, k);
            out += indent >= 0 ? ": " : ":";
            write(out, v, indent, level + 1);
        }
        line(level);
        out += '}';
        break;
    }
    }
}

} // namespace

Json::Json(std::initializer_list<Json> list) {
    const bool pairs = std::all_of(list.begin(), list.end(),
                                   [](const Json &j) { return j.is_array() && j.size() == 2 && j[0].is_string(); });
    if (!pairs || list.size() == 0) {
        v_ = Array(list.begin(), list.end());
        return;
    }
    Object o;
    for (const Json &j : list)
        o[j[0].get<std::string>()] = j[1];
    v_ = std::move(o);
}

Json Json::object(std::initializer_list<Json> list) {
    if (list.size() == 0)
        return Object();
    Json j(list);
    if (!j.is_object())
        throw exception("an object is made of pairs of a key and a value");
    return j;
}

Json Json::parse(std::string_view text, bool comments) { return Reader(text, comments).all(); }

Json Json::parse(std::istream &in, bool comments) {
    const std::string text(std::istreambuf_iterator<char>(in), {});
    return parse(text, comments);
}

std::string Json::dump(int indent) const {
    std::string out;
    write(out, *this, indent, 0);
    return out;
}

const char *Json::type_name() const {
    switch (type()) {
    case value_t::null: return "null";
    case value_t::object: return "object";
    case value_t::array: return "array";
    case value_t::string: return "string";
    case value_t::boolean: return "boolean";
    default: return "number";
    }
}

void Json::wrong(const char *wanted) const {
    throw exception(std::string("expected a ") + wanted + ", not a " + type_name());
}

Json::Object &Json::object_() {
    if (is_null())
        v_ = Object();
    if (!is_object())
        wrong("object");
    return std::get<Object>(v_);
}

const Json::Object &Json::object_() const {
    if (!is_object())
        wrong("object");
    return std::get<Object>(v_);
}

Json::Array &Json::array_() {
    if (is_null())
        v_ = Array();
    if (!is_array())
        wrong("array");
    return std::get<Array>(v_);
}

const Json::Array &Json::array_() const {
    if (!is_array())
        wrong("array");
    return std::get<Array>(v_);
}

const std::string &Json::str() const {
    if (!is_string())
        wrong("string");
    return std::get<std::string>(v_);
}

double Json::number_() const {
    if (auto *d = std::get_if<double>(&v_))
        return *d;
    wrong("number");
}

std::size_t Json::size() const {
    if (is_null())
        return 0;
    if (is_object())
        return std::get<Object>(v_).size();
    if (is_array())
        return std::get<Array>(v_).size();
    return 1;
}

void Json::clear() {
    std::visit([](auto &x) { x = std::decay_t<decltype(x)>(); }, v_);
}

Json &Json::operator[](std::string_view key) {
    Object &o = object_();
    auto it = o.find(key);
    return it != o.end() ? it->second : o[std::string(key)];
}

Json &Json::operator[](std::size_t i) {
    Array &a = array_();
    if (i >= a.size())
        a.resize(i + 1);
    return a[i];
}

const Json &Json::at(std::string_view key) const {
    const Object &o = object_();
    auto it = o.find(key);
    if (it == o.end())
        throw exception("no key '" + std::string(key) + "'");
    return it->second;
}

Json &Json::at(std::string_view key) { return const_cast<Json &>(std::as_const(*this).at(key)); }

const Json &Json::at(std::size_t i) const {
    const Array &a = array_();
    if (i >= a.size())
        throw exception("no item " + std::to_string(i) + " in an array of " + std::to_string(a.size()));
    return a[i];
}

Json &Json::at(std::size_t i) { return const_cast<Json &>(std::as_const(*this).at(i)); }

std::size_t Json::erase(std::string_view key) {
    if (!is_object())
        wrong("object");
    auto &o = std::get<Object>(v_);
    auto it = o.find(key);
    if (it == o.end())
        return 0;
    o.erase(it);
    return 1;
}

void Json::erase(std::size_t i) {
    Array &a = array_();
    if (i >= a.size())
        throw exception("no item " + std::to_string(i) + " in an array of " + std::to_string(a.size()));
    a.erase(a.begin() + static_cast<std::ptrdiff_t>(i));
}

void Json::push_back(Json j) { array_().push_back(std::move(j)); }

void Json::update(const Json &other) {
    Object &o = object_();
    for (const auto &[k, v] : other.object_())
        o[k] = v;
}

Json::Object &Json::items() {
    static Object none; // stays empty: nothing can be put into it through a loop over its items
    if (is_null())
        return none;
    return object_();
}

const Json::Object &Json::items() const {
    static const Object none;
    return is_null() ? none : object_();
}

Json::iterator Json::begin() {
    if (auto *o = std::get_if<Object>(&v_))
        return {this, o->begin()};
    if (auto *a = std::get_if<Array>(&v_))
        return {this, a->begin()};
    return {this, is_null()};
}

Json::iterator Json::end() {
    if (auto *o = std::get_if<Object>(&v_))
        return {this, o->end()};
    if (auto *a = std::get_if<Array>(&v_))
        return {this, a->end()};
    return {this, true};
}

Json::const_iterator Json::begin() const { return const_cast<Json *>(this)->begin(); }
Json::const_iterator Json::end() const { return const_cast<Json *>(this)->end(); }

Json::iterator Json::find(std::string_view key) {
    if (auto *o = std::get_if<Object>(&v_))
        return {this, o->find(key)};
    return end();
}

Json::const_iterator Json::find(std::string_view key) const { return const_cast<Json *>(this)->find(key); }

Json::iterator Json::erase(const_iterator it) {
    if (auto *o = std::get_if<Object>(&v_))
        return {this, o->erase(std::get<1>(it.place_))};
    if (auto *a = std::get_if<Array>(&v_))
        return {this, a->erase(std::get<2>(it.place_))};
    wrong("array or object");
}

std::pair<Json::iterator, bool> Json::emplace(std::string key, Json j) {
    auto [it, made] = object_().emplace(std::move(key), std::move(j));
    return {{this, it}, made};
}

Json::iterator Json::insert(const_iterator at, const_iterator first, const_iterator last) {
    Array &a = array_();
    const auto where = std::get<2>(at.place_);
    if (first.of_ == this)
        throw exception("cannot insert an array into itself");
    std::vector<Json> more(first, last);
    return {this, a.insert(where, more.begin(), more.end())};
}

Json::iterator Json::insert(const_iterator at, Json j) {
    return {this, array_().insert(std::get<2>(at.place_), std::move(j))};
}

bool operator==(const Json &a, const Json &b) {
    if (a.is_number() && b.is_number()) {
        if (a.is_number_float() || b.is_number_float())
            return a.get<double>() == b.get<double>();
        if (a.is_number_unsigned() != b.is_number_unsigned()) {
            const Json &s = a.is_number_unsigned() ? b : a, &u = a.is_number_unsigned() ? a : b;
            const auto i = s.get<std::int64_t>();
            return i >= 0 && static_cast<std::uint64_t>(i) == u.get<std::uint64_t>();
        }
    }
    return a.v_ == b.v_;
}

bool operator<(const Json &a, const Json &b) {
    if (a.is_number() && b.is_number())
        return a.get<double>() < b.get<double>();
    if (a.v_.index() != b.v_.index())
        return a.v_.index() < b.v_.index();
    return std::visit(
        [&](const auto &x) {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, std::nullptr_t>)
                return false;
            else
                return x < std::get<X>(b.v_);
        },
        a.v_);
}

std::ostream &operator<<(std::ostream &os, const Json &j) { return os << j.dump(); }

} // namespace theseus
