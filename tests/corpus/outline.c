// The same long sequence in three functions: at -Oz the machine outliner
// moves it into OUTLINED_FUNCTION_* and calls it (RISC-V: auipc t0 + jalr t0).
extern volatile int sink[8];
void outline_a(int x) {
  sink[0] = x * 3; sink[1] = x * 5; sink[2] = x * 7; sink[3] = x * 9;
  sink[4] = x * 11; sink[5] = x * 13; sink[6] = 1;
}
void outline_b(int x) {
  sink[0] = x * 3; sink[1] = x * 5; sink[2] = x * 7; sink[3] = x * 9;
  sink[4] = x * 11; sink[5] = x * 13; sink[6] = 2;
}
void outline_c(int x) {
  sink[0] = x * 3; sink[1] = x * 5; sink[2] = x * 7; sink[3] = x * 9;
  sink[4] = x * 11; sink[5] = x * 13; sink[6] = 3;
}
