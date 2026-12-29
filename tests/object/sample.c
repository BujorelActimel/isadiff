// Code with a literal pool (Arm), a jump table, a call (relocation) and data.
extern int g(int);
int table[4] = {1, 2, 3, 4};
const char *names[] = {"a", "b"};
int big(int x) { return x * 0x12345678 + (int)0x9abcdef0; }
int sw(int x, int y) {
  switch (x) {
  case 0: return y + 11;
  case 1: return y * 22;
  case 2: return y - 33;
  case 3: return y ^ 44;
  case 4: return y | 55;
  case 5: return y & 66;
  case 6: return g(y);
  }
  return 0;
}
int call(int x) { return g(x) + table[x & 3] + names[x & 1][0]; }
int g(int x) { return x * 3; }
void _start(void) { call(1); }
