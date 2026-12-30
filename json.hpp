#pragma once

#include <windows.h>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace pulse::json {

inline std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    std::wstring result(s.size(), L'\0');
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                result.data(), static_cast<int>(result.size()));
    result.resize(n);
    return result;
}

inline std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    std::string result(s.size() * 3, '\0');
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                result.data(), static_cast<int>(result.size()), nullptr, nullptr);
    result.resize(n);
    return result;
}

// A non-owning cursor into one bounded UTF-8 line. Skip unrelated strings
// and arrays in place. Nested fields and escaped conversation text cannot
// masquerade as properties of the response record being examined.
class Node {
    using Bytes = std::string_view;
    Bytes s;

    static void trim(Bytes& b) {
        while (!b.empty() && static_cast<unsigned char>(b.front()) <= ' ') b.remove_prefix(1);
    }
    static bool take(Bytes& b, char c) {
        trim(b);
        if (b.empty() || b.front() != c) return false;
        b.remove_prefix(1);
        return true;
    }
    static bool quoted(Bytes& b, Bytes& text) {
        if (!take(b, '"')) return false;
        // Skip long tool schemas with a bounded character search. A quote
        // closes a string only after an even number of backslashes.
        for (size_t i = b.find('"'); i != Bytes::npos; i = b.find('"', i + 1)) {
            auto start = i;
            while (start && b[start - 1] == '\\') --start;
            if ((i - start) & 1) continue;
            text = b.substr(0, i);
            b.remove_prefix(i + 1);
            return true;
        }
        return false;
    }
    static bool skip(Bytes& b) {
        int depth = 0;
        trim(b);
        if (b.empty()) return false;
        do {
            if (b.empty()) return false;
            switch (b.front()) {
            case '"': {
                Bytes ignored;
                if (!quoted(b, ignored)) return false;
                break;
            }
            case '{': case '[':
                b.remove_prefix(1);
                ++depth;
                break;
            case '}': case ']':
                if (!depth) return false;
                b.remove_prefix(1);
                --depth;
                break;
            default:
                if (depth) b.remove_prefix(1);
                else {
                    const auto end = b.find_first_of(",}]");
                    if (end == Bytes::npos) return false;
                    b.remove_prefix(end);
                }
            }
        } while (depth);
        return true;
    }

public:
    Node() = default;
    explicit Node(Bytes bytes) : s(bytes) { trim(s); }
    bool object() const { return !s.empty() && s.front() == '{'; }
    bool isFalse() const {
        return s.substr(0,5) == "false" &&
               (s.size() == 5 || Bytes(",}] \t\r\n").find(s[5]) != Bytes::npos);
    }
    Node operator[](Bytes key) const {
        auto b = s;
        if (!take(b, '{')) return {};
        do {
            Bytes name;
            if (!quoted(b, name) || !take(b, ':')) return {};
            if (name == key) return Node(b);
            if (!skip(b)) return {};
        } while (take(b, ','));
        return {};
    }
    // Only for known metadata keys that may straddle an elided large
    // session header or image. Never use this to extract routing evidence.
    Node findLiteral(Bytes literal) const {
        auto pos = s.find(literal);
        if (pos == Bytes::npos) return {};
        auto tail = s.substr(pos + literal.size());
        return take(tail, ':') ? Node(tail) : Node{};
    }
    Bytes raw() const {
        Bytes b = s, text;
        return quoted(b, text) ? text : Bytes{};
    }
    std::wstring str() const {
        auto b = raw();
        if (b.find('\\') == Bytes::npos) return wide(b);
        std::wstring result;
        while (!b.empty()) {
            size_t next = b.find('\\');
            result += wide(b.substr(0, next));
            if (next == Bytes::npos) break;
            b.remove_prefix(next + 1);
            if (b.empty()) return {};
            char e = b.front();
            b.remove_prefix(1);
            switch (e) {
            case '\\': case '/': case '"': result += static_cast<wchar_t>(e); break;
            case 'n': result += L'\n'; break;
            case 'r': result += L'\r'; break;
            case 't': result += L'\t'; break;
            case 'b': result += L'\b'; break;
            case 'f': result += L'\f'; break;
            case 'u': {
                if (b.size() < 4) return {};
                unsigned u = 0;
                auto v = std::from_chars(b.data(), b.data() + 4, u, 16);
                if (v.ec != std::errc{} || v.ptr != b.data() + 4) return {};
                result += static_cast<wchar_t>(u);
                b.remove_prefix(4);
                break;
            }
            default: return {};
            }
        }
        return result;
    }
    template<class T> bool number(T& value) const {
        auto b = !s.empty() && s.front() == '"' ? raw() : s;
        if (b.empty()) return false;
        T n{};
        auto r = std::from_chars(b.data(), b.data() + b.size(), n);
        if (r.ec != std::errc{} || !std::isfinite(static_cast<double>(n))) return false;
        if (r.ptr != b.data() + b.size() &&
            Bytes(",}] \t\r\n").find(*r.ptr) == Bytes::npos) return false;
        value = n;
        return true;
    }
    int64_t integer() const {
        int64_t n = 0;
        number(n);
        return n;
    }
};

} // namespace pulse::json
