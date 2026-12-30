// One template, instantiated for two types: two functions with mangled names.
template <typename T> __attribute__((noinline)) T scale(T x, T k) {
  return x * k + (x >> 2);
}

int scale_int(int x) { return scale<int>(x, 3); }
long long scale_wide(long long x) { return scale<long long>(x, 5); }
