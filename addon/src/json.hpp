// CineBridge Add-on – minimale JSON-Bibliothek (UTF-8), nur was das Protokoll braucht.
// Objekte behalten die Einfügereihenfolge. Plattformunabhängig (wird auch unter Linux getestet).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cinebridge::json {

class Value;
using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>;

class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Value {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::Bool), int_(b ? 1 : 0) {}
    Value(int v) : type_(Type::Int), int_(v) {}
    Value(unsigned v) : type_(Type::Int), int_(v) {}
    Value(long long v) : type_(Type::Int), int_(v) {}
    Value(unsigned long long v) : type_(Type::Int), int_(static_cast<int64_t>(v)) {}
    Value(long v) : type_(Type::Int), int_(v) {}
    Value(unsigned long v) : type_(Type::Int), int_(static_cast<int64_t>(v)) {}
    Value(double d) : type_(Type::Double), dbl_(d) {}
    Value(float d) : type_(Type::Double), dbl_(d) {}
    Value(const char* s) : type_(Type::String), str_(s ? s : "") {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}
    Value(Array a) : type_(Type::Array), arr_(std::make_shared<Array>(std::move(a))) {}
    Value(Object o) : type_(Type::Object), obj_(std::make_shared<Object>(std::move(o))) {}

    static Value array() { return Value(Array{}); }
    static Value object() { return Value(Object{}); }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Int || type_ == Type::Double; }
    bool is_int() const { return type_ == Type::Int; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool def = false) const {
        if (type_ == Type::Bool) return int_ != 0;
        if (type_ == Type::Int) return int_ != 0;
        return def;
    }
    int64_t as_int(int64_t def = 0) const {
        if (type_ == Type::Int || type_ == Type::Bool) return int_;
        if (type_ == Type::Double) return static_cast<int64_t>(std::llround(dbl_));
        return def;
    }
    double as_double(double def = 0.0) const {
        if (type_ == Type::Double) return dbl_;
        if (type_ == Type::Int || type_ == Type::Bool) return static_cast<double>(int_);
        return def;
    }
    const std::string& as_string() const {
        static const std::string empty;
        return type_ == Type::String ? str_ : empty;
    }
    std::string string_or(const std::string& def) const { return type_ == Type::String ? str_ : def; }

    const Array& items() const {
        static const Array empty;
        return type_ == Type::Array && arr_ ? *arr_ : empty;
    }
    const Object& members() const {
        static const Object empty;
        return type_ == Type::Object && obj_ ? *obj_ : empty;
    }

    // Objekt: Zugriff/Anlage. Wandelt Null in ein Objekt um.
    Value& operator[](const std::string& key) {
        if (type_ == Type::Null) *this = object();
        if (type_ != Type::Object) throw std::logic_error("json: not an object");
        detach();
        for (auto& kv : *obj_)
            if (kv.first == key) return kv.second;
        obj_->emplace_back(key, Value());
        return obj_->back().second;
    }
    const Value* find(const std::string& key) const {
        if (type_ != Type::Object || !obj_) return nullptr;
        for (const auto& kv : *obj_)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    bool contains(const std::string& key) const { return find(key) != nullptr; }
    const Value& get(const std::string& key) const {
        static const Value null_value;
        const Value* v = find(key);
        return v ? *v : null_value;
    }

    // Array: anhängen.
    void push_back(Value v) {
        if (type_ == Type::Null) *this = array();
        if (type_ != Type::Array) throw std::logic_error("json: not an array");
        detach();
        arr_->push_back(std::move(v));
    }
    size_t size() const {
        if (type_ == Type::Array && arr_) return arr_->size();
        if (type_ == Type::Object && obj_) return obj_->size();
        return 0;
    }

    friend bool operator==(const Value& a, const Value& b) {
        if (a.is_number() && b.is_number()) {
            if (a.type_ == Type::Int && b.type_ == Type::Int) return a.int_ == b.int_;
            return a.as_double() == b.as_double();
        }
        if (a.type_ != b.type_) return false;
        switch (a.type_) {
            case Type::Null: return true;
            case Type::Bool: return a.int_ == b.int_;
            case Type::String: return a.str_ == b.str_;
            case Type::Array: return a.items() == b.items();
            case Type::Object: {
                const Object& x = a.members();
                const Object& y = b.members();
                if (x.size() != y.size()) return false;
                for (const auto& kv : x) {
                    const Value* o = b.find(kv.first);
                    if (!o || !(*o == kv.second)) return false;
                }
                return true;
            }
            default: return false;
        }
    }
    friend bool operator!=(const Value& a, const Value& b) { return !(a == b); }

    std::string dump() const {
        std::string out;
        write(out);
        return out;
    }

    static Value parse(const std::string& text);

private:
    // Copy-on-write: Kopien teilen Arrays/Objekte, bis eine Seite schreibt.
    void detach() {
        if (type_ == Type::Array && arr_ && arr_.use_count() > 1) arr_ = std::make_shared<Array>(*arr_);
        if (type_ == Type::Object && obj_ && obj_.use_count() > 1) obj_ = std::make_shared<Object>(*obj_);
    }

    static void write_string(std::string& out, const std::string& s) {
        out += '"';
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else {
                        out += static_cast<char>(c);
                    }
            }
        }
        out += '"';
    }

    void write(std::string& out) const {
        switch (type_) {
            case Type::Null: out += "null"; break;
            case Type::Bool: out += int_ ? "true" : "false"; break;
            case Type::Int: out += std::to_string(int_); break;
            case Type::Double: {
                if (!std::isfinite(dbl_)) { out += "null"; break; }
                char buf[40];
                std::snprintf(buf, sizeof(buf), "%.9g", dbl_);
                out += buf;
                break;
            }
            case Type::String: write_string(out, str_); break;
            case Type::Array: {
                out += '[';
                bool first = true;
                for (const auto& v : items()) {
                    if (!first) out += ',';
                    first = false;
                    v.write(out);
                }
                out += ']';
                break;
            }
            case Type::Object: {
                out += '{';
                bool first = true;
                for (const auto& kv : members()) {
                    if (!first) out += ',';
                    first = false;
                    write_string(out, kv.first);
                    out += ':';
                    kv.second.write(out);
                }
                out += '}';
                break;
            }
        }
    }

    Type type_ = Type::Null;
    int64_t int_ = 0;
    double dbl_ = 0.0;
    std::string str_;
    std::shared_ptr<Array> arr_;
    std::shared_ptr<Object> obj_;
};

namespace detail {

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    Value parse_document() {
        Value v = parse_value(0);
        skip_ws();
        if (pos_ != s_.size()) fail("unerwartete Zeichen nach dem Wert");
        return v;
    }

private:
    [[noreturn]] void fail(const char* msg) const {
        throw ParseError(std::string("json: ") + msg + " (Position " + std::to_string(pos_) + ")");
    }
    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) ++pos_;
    }
    bool consume(const char* lit) {
        size_t n = std::char_traits<char>::length(lit);
        if (s_.compare(pos_, n, lit) == 0) { pos_ += n; return true; }
        return false;
    }

    Value parse_value(int depth) {
        if (depth > 64) fail("zu tief verschachtelt");
        skip_ws();
        if (pos_ >= s_.size()) fail("unerwartetes Ende");
        char c = s_[pos_];
        if (c == '{') return parse_object(depth);
        if (c == '[') return parse_array(depth);
        if (c == '"') return Value(parse_string());
        if (consume("true")) return Value(true);
        if (consume("false")) return Value(false);
        if (consume("null")) return Value();
        return parse_number();
    }

    Value parse_object(int depth) {
        ++pos_;
        Object obj;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return Value(std::move(obj)); }
        for (;;) {
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != '"') fail("Schlüssel erwartet");
            std::string key = parse_string();
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') fail("':' erwartet");
            ++pos_;
            Value v = parse_value(depth + 1);
            bool replaced = false;
            for (auto& kv : obj)
                if (kv.first == key) { kv.second = std::move(v); replaced = true; break; }
            if (!replaced) obj.emplace_back(std::move(key), std::move(v));
            skip_ws();
            if (pos_ >= s_.size()) fail("unerwartetes Ende");
            if (s_[pos_] == ',') { ++pos_; continue; }
            if (s_[pos_] == '}') { ++pos_; break; }
            fail("',' oder '}' erwartet");
        }
        return Value(std::move(obj));
    }

    Value parse_array(int depth) {
        ++pos_;
        Array arr;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return Value(std::move(arr)); }
        for (;;) {
            arr.push_back(parse_value(depth + 1));
            skip_ws();
            if (pos_ >= s_.size()) fail("unerwartetes Ende");
            if (s_[pos_] == ',') { ++pos_; continue; }
            if (s_[pos_] == ']') { ++pos_; break; }
            fail("',' oder ']' erwartet");
        }
        return Value(std::move(arr));
    }

    unsigned parse_hex4() {
        if (pos_ + 4 > s_.size()) fail("\\u-Escape abgeschnitten");
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else fail("ungültiges \\u-Escape");
        }
        return v;
    }

    static void append_utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    }

    std::string parse_string() {
        ++pos_;  // öffnendes "
        std::string out;
        for (;;) {
            if (pos_ >= s_.size()) fail("String nicht beendet");
            char c = s_[pos_++];
            if (c == '"') break;
            if (c != '\\') { out += c; continue; }
            if (pos_ >= s_.size()) fail("String nicht beendet");
            char e = s_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned cp = parse_hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            unsigned lo = parse_hex4();
                            if (lo < 0xDC00 || lo > 0xDFFF) fail("ungültiges Surrogat");
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else {
                            fail("einzelnes Surrogat");
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: fail("ungültiges Escape");
            }
        }
        return out;
    }

    Value parse_number() {
        size_t start = pos_;
        bool is_float = false;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        size_t digits = 0;
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') { ++pos_; ++digits; }
        if (digits == 0) fail("Zahl erwartet");
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        std::string tok = s_.substr(start, pos_ - start);
        try {
            if (!is_float) return Value(static_cast<long long>(std::stoll(tok)));
            return Value(std::stod(tok));
        } catch (const std::exception&) {
            // Ganzzahl außerhalb von int64 → als Double
            try { return Value(std::stod(tok)); } catch (const std::exception&) { fail("ungültige Zahl"); }
        }
    }

    const std::string& s_;
    size_t pos_ = 0;
};

}  // namespace detail

inline Value Value::parse(const std::string& text) {
    detail::Parser p(text);
    return p.parse_document();
}

}  // namespace cinebridge::json
