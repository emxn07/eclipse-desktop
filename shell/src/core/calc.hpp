#pragma once
#include <optional>
#include <string>

// Arithmetic for the launcher: + - * / % ^, brackets, and sqrt, sin, cos, tan, asin, acos,
// atan, ln, log (base 10), exp, abs, round, floor, ceil, with pi and e. "x" and "×" multiply,
// "÷" divides, "," or "." is the decimal point, and "2(3)" means 2*(3).
namespace calc {

// The value, if `text` is a sum that works out; nullopt for anything else (a word, "5",
// a division by zero). Only something with an operator or a function counts as a sum, so
// typing a number alone doesn't turn into a calculation.
std::optional<double> evaluate(const std::string& text);

// As short as it can be without losing anything: 0.1 + 0.2 shows as 0.3
std::string format(double v);

} // namespace calc
