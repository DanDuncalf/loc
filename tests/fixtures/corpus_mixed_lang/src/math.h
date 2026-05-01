#ifndef MATH_H
#define MATH_H

// Math utilities for basic arithmetic and number theory.
// These declarations mirror the implementations in math.cpp.

int Add(int a, int b);
int Subtract(int a, int b);
int Multiply(int a, int b);
double Divide(double a, double b);
double Power(double base, double exp);
long long Factorial(int n);
bool IsPrime(int n);

class MathUtils {
public:
    static int Clamp(int v, int lo, int hi);
};

#endif // MATH_H
