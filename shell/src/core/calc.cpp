#include "calc.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace calc {

namespace {

struct Parser {
    std::string s;
    size_t      i      = 0;
    bool        is_sum = false; // saw an operator or a function

    void   skip() { while (i < s.size() && s[i] == ' ') i++; }
    bool   eat(char c) {
        skip();
        if (i < s.size() && s[i] == c) { i++; return true; }
        return false;
    }
    [[noreturn]] void fail() { throw std::runtime_error("not a sum"); }

    double expr() { // + -
        double v = term();
        for (;;) {
            if (eat('+')) v += term(), is_sum = true;
            else if (eat('-')) v -= term(), is_sum = true;
            else return v;
        }
    }
    double term() { // * / %, and implicit: 2(3), 2pi
        double v = power();
        for (;;) {
            skip();
            if (eat('*')) v *= power(), is_sum = true;
            else if (eat('/')) {
                double d = power();
                if (d == 0) fail();
                v /= d, is_sum = true;
            } else if (eat('%')) {
                double d = power();
                if (d == 0) fail();
                v = std::fmod(v, d), is_sum = true;
            } else if (i < s.size() && (s[i] == '(' || std::isalpha((unsigned char)s[i]))) v *= power(), is_sum = true;
            else return v;
        }
    }
    double power() { // ^, right to left
        double b = unary();
        if (eat('^')) {
            is_sum = true;
            return std::pow(b, power());
        }
        return b;
    }
    double unary() {
        if (eat('-')) return -unary();
        if (eat('+')) return unary();
        return primary();
    }
    double primary() {
        skip();
        if (eat('(')) {
            double v = expr();
            if (!eat(')')) fail();
            return v;
        }
        if (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) {
            size_t start = i;
            while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
            if (i < s.size() && (s[i] == 'e' || s[i] == 'E') && i + 1 < s.size() && (std::isdigit((unsigned char)s[i + 1]) || s[i + 1] == '-')) {
                i += 2; // 1e-3
                while (i < s.size() && std::isdigit((unsigned char)s[i])) i++;
            }
            char* end = nullptr;
            const std::string num = s.substr(start, i - start);
            double v = strtod(num.c_str(), &end);
            if (*end) fail();
            return v;
        }
        if (i < s.size() && std::isalpha((unsigned char)s[i])) {
            size_t start = i;
            while (i < s.size() && std::isalpha((unsigned char)s[i])) i++;
            const std::string name = s.substr(start, i - start);
            if (name == "pi") return M_PI;
            if (name == "e") return M_E;
            struct F { const char* n; double (*f)(double); };
            static const F fns[] = {{"sqrt", [](double x) { return std::sqrt(x); }}, {"sin", [](double x) { return std::sin(x); }},
                                    {"cos", [](double x) { return std::cos(x); }},   {"tan", [](double x) { return std::tan(x); }},
                                    {"asin", [](double x) { return std::asin(x); }}, {"acos", [](double x) { return std::acos(x); }},
                                    {"atan", [](double x) { return std::atan(x); }}, {"ln", [](double x) { return std::log(x); }},
                                    {"log", [](double x) { return std::log10(x); }}, {"exp", [](double x) { return std::exp(x); }},
                                    {"abs", [](double x) { return std::fabs(x); }},  {"round", [](double x) { return std::round(x); }},
                                    {"floor", [](double x) { return std::floor(x); }}, {"ceil", [](double x) { return std::ceil(x); }}};
            for (auto& f : fns)
                if (name == f.n) {
                    is_sum = true;
                    return f.f(unary()); // sqrt(2), sqrt 2, sqrt2
                }
        }
        fail();
    }
};

// The words people write, as the symbols the parser knows
std::string normalise(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = in[i];
        if (!strncmp(in.c_str() + i, "\xc3\x97", 2)) { out += '*'; i += 1; continue; }        // ×
        if (!strncmp(in.c_str() + i, "\xc3\xb7", 2)) { out += '/'; i += 1; continue; }        // ÷
        if (!strncmp(in.c_str() + i, "\xe2\x88\x92", 3)) { out += '-'; i += 2; continue; }    // −
        if (!strncmp(in.c_str() + i, "\xcf\x80", 2)) { out += "pi"; i += 1; continue; }       // π
        if (c == ',') { out += '.'; continue; }
        if (c == 'x' || c == 'X') { // "3x4" multiplies; "exp" and "max" keep their x
            bool after_num = !out.empty() && (std::isdigit((unsigned char)out.back()) || out.back() == ')' || out.back() == ' ');
            if (after_num) { out += '*'; continue; }
        }
        out += (char)std::tolower(c);
    }
    return out;
}

} // namespace

std::optional<double> evaluate(const std::string& text) {
    Parser p;
    p.s = normalise(text);
    try {
        double v = p.expr();
        p.skip();
        if (p.i != p.s.size() || !p.is_sum || !std::isfinite(v)) return std::nullopt;
        return v;
    } catch (...) {
        return std::nullopt;
    }
}

std::string format(double v) {
    if (v == 0) return "0";
    char buf[64];
    for (int digits = 1; digits <= 15; digits++) { // the fewest digits that read back as the same value
        snprintf(buf, sizeof buf, "%.*g", digits, v);
        if (std::fabs(strtod(buf, nullptr) - v) <= std::fabs(v) * 1e-12) break;
    }
    return buf;
}

} // namespace calc
