extern int use(int);
int spill(int a, int b, int c, int d) {
  int e = a * b, f = b * c, g = c * d, h = d * a, i = a + c, j = b + d;
  int k = use(e);
  k += use(f + k);
  return k + e + f + g + h + i + j;
}
