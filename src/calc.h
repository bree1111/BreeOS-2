#pragma once
#include <math.h>
#include <ctype.h>
#include <stdlib.h>

// + - * x / % ^ and brackets. Returns false on a syntax error or a non-finite result.
namespace calc {
struct Parser {
    const char* p;
    bool ok = true;
    void space() { while (*p == ' ') p++; }
    bool eat(char c) { space(); if (*p != c) return false; p++; return true; }
    double sum() {
        double v = product();
        for (;;) {
            if (eat('+')) v += product();
            else if (eat('-')) v -= product();
            else return v;
        }
    }
    double product() {
        double v = unary();
        for (;;) {
            if (eat('*') || eat('x')) v *= unary();
            else if (eat('/')) v /= unary();
            else if (eat('%')) v = fmod(v, unary());
            else return v;
        }
    }
    double unary() {                     // -2^2 = -4
        if (eat('-')) return -unary();
        if (eat('+')) return unary();
        double v = atom();
        if (eat('^')) v = pow(v, unary());
        return v;
    }
    double atom() {
        if (eat('(')) { double v = sum(); if (!eat(')')) ok = false; return v; }
        space();
        const char* s = p;
        while (isdigit((unsigned char)*p) || *p == '.') p++;
        char* end = nullptr;
        double v = strtod(s, &end);
        if (s == p || end != p) ok = false;
        return v;
    }
};
inline bool eval(const char* expr, double& out) {
    Parser q{expr};
    out = q.sum();
    q.space();
    return q.ok && !*q.p && isfinite(out);
}
}
