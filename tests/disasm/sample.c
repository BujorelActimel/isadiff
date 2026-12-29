// A mix of instruction kinds: loads/stores, multiply/divide, compares,
// calls, bit manipulation, floating point, 64-bit arithmetic.
extern void sink(int);
int arr[16];
unsigned rot(unsigned x, int n) { return (x << n) | (x >> (32 - n)); }
int muldiv(int a, int b) { return a * b + a / b + (unsigned)a % (unsigned)b; }
long long wide(long long a, long long b) { return a * b + (a >> 7); }
float fp(float a, float b) { return a * b + 1.5f; }
int loop(int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    s += arr[i & 15] * i;
    arr[(i + 1) & 15] = s;
  }
  sink(s);
  return s;
}
int clz(unsigned x) { return __builtin_clz(x) + __builtin_popcount(x); }
