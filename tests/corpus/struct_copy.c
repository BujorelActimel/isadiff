struct big { int v[12]; };
void struct_copy(struct big *dst, const struct big *src) {
  *dst = *src;
}
