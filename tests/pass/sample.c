static inline int sq(int x) { return x * x; }
int add(int a, int b) { return a + b; }
int k(int a, int b) { return (a ^ (b >> 3)) + 0x12345678; }
int f(int *p, int n) { int s = 0; for (int i = 0; i < n; i++) s += sq(p[i]); return s; }
