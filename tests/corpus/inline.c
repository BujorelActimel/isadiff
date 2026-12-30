static inline int square(int x) {
  return x * x;
}
int inline_call(int a, int b) {
  return square(a) + square(b);
}
