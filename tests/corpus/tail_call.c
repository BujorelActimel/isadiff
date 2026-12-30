extern int callee(int);
int tail_call(int x) {
  return callee(x + 1);
}
