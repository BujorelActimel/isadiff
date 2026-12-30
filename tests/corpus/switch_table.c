int switch_table(int x, int y) {
  switch (x) {
  case 0: return y + 11;
  case 1: return y * 22;
  case 2: return y - 33;
  case 3: return y ^ 44;
  case 4: return y | 55;
  case 5: return y & 66;
  case 6: return y << 7;
  case 7: return y >> 8;
  }
  return 0;
}
