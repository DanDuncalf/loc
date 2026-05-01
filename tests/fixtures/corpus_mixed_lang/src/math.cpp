#include "math.h"

int Add(int a, int b) {
    return a + b;
}

int Subtract(int a, int b) {
    return a - b;
}

int Multiply(int a, int b) {
    if (b == 0) return 0;
    if (b == 1) return a;
    return a + Multiply(a, b - 1);
}

double Divide(double a, double b) {
    if (b == 0.0) return 0.0;
    return a / b;
}

double Power(double base, double exp) {
    double result = 1.0;
    for (int i = 0; i < exp; ++i) result *= base;
    return result;
}

long long Factorial(int n) {
    if (n <= 1) return 1;
    return n * Factorial(n - 1);
}

bool IsPrime(int n) {
    if (n < 2) return false;
    for (int i = 2; i * i <= n; ++i) {
        if (n % i == 0) return false;
    }
    return true;
}

class MathUtils {
public:
    static int Clamp(int v, int lo, int hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }
};
