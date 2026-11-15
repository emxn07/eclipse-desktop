// The launcher's calculator: what must work out, and what must not count as a sum.
#include <cstdio>
#include "calc.hpp"
int main() {
    const char* yes[] = {"12*7+3", "2^10", "(1+2)*3", "sqrt(2)", "sqrt 16", "10/4", "0.1+0.2", "3x4", "2(3+4)", "2pi", "sin(pi/2)", "17 % 5", "1,5*2", "-3+5", "1e3/8", "log(1000)", "ln(e)", "3 × 4", "8 ÷ 2", "2^-1"};
    const char* no[]  = {"firefox", "5", "12", "1/0", "x", "exp", "sqrt", "2+", "max", "code", "3 apples", "e", "pi", "(", "1.2.3+1"};
    int bad = 0;
    for (auto* s : yes) { auto v = calc::evaluate(s); printf("%-12s = %s\n", s, v ? calc::format(*v).c_str() : "NOT A SUM"); bad += !v; }
    for (auto* s : no) { auto v = calc::evaluate(s); if (v) { printf("WRONG: %s -> %s\n", s, calc::format(*v).c_str()); bad++; } }
    printf("%s\n", bad ? "FAILURES" : "all as expected");
    return bad;
}
