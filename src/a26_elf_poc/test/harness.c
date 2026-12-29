// Host harness for the ELF kernel: compiles ../main.c with vcsLib stubbed and
// runs the frame generator for many frames of random play, teleporting the
// ball and pods every few frames so every placement is covered. Every
// schedule check in main.c (fail()) runs on every line; the first failure
// of each frame is reported with the check's source line.
//
//   make fuzz            (from src/a26_elf_poc, or the repo root)
//   ../../build/a26_elf_poc/harness [frames]
//
// It also reports the spare cycles on arena lines: the padding (NOP/JMP)
// each line's schedule needed, in total and the largest single gap (an
// audio write, lda #/sta, needs 5 in a row).
//
// What it can't see: whether the ARM keeps up with the 6507 in real time.
// That is what the Stella runs (test/scenarios.sh) are for.

#include <stdio.h>
#include <stdlib.h>
#include "../main.c"

// ---- vcsLib stubs
static uint8_t sw = 0xff, f0 = 0x80, f1 = 0x80;
void vcsJmp3(void) {}
void vcsNop2n(uint16_t n) {}
void vcsLda2(uint8_t v) {}
void vcsLdx2(uint8_t v) {}
void vcsLdy2(uint8_t v) {}
void vcsSta3(uint8_t a) {}
void vcsStx3(uint8_t a) {}
void vcsSty3(uint8_t a) {}
void vcsWrite5(uint8_t a, uint8_t v) {}
void vcsCopyOverblankToRiotRam(void) {}
void vcsStartOverblank(void) {}
void vcsEndOverblank(void) {}
uint8_t vcsRead4(uint16_t a) { return a == SWCHA ? sw : a == INPT4 ? f0 : f1; }

// ---- spare cycle counts
static int pad_total, pad_max;
static long lines, hist_total[80], hist_max[80];
void host_pad(int d) { pad_total += d; if (d > pad_max) pad_max = d; }
void host_line_begin(void) { pad_total = pad_max = 0; }
void host_arena_end(int i) { lines++; hist_total[pad_total]++; hist_max[pad_max]++; }

static void histogram(const char *what, long *h)
{
  printf("%s:", what);
  for (int k = 0; k < 80; k++) if (h[k]) printf(" %d:%.2f%%", k, 100.0 * h[k] / lines);
  printf("\n");
}

int main(int argc, char **argv)
{
  int frames_n = argc > 1 ? atoi(argv[1]) : 200000, fails = 0;
  build();
  pod[0] = pod[1] = (POD_MIN + POD_MAX) / 2;
  reserve[0] = reserve[1] = RES_MAX;
  serve();
  srand(1);
  for (int n = 0; n < frames_n; n++) {
    sw = (uint8_t)(rand() & 0xff) | 0x33;          // left/right bits only
    f0 = rand() & 1 ? 0 : 0x80;
    f1 = rand() & 1 ? 0 : 0x80;
    if (n % 3 == 0) {
      bx = (POD_MIN + rand() % (POD_MAX - POD_MIN + 1)) << 8;
      by = (rand() % 160 - 12) << 8;               // partly through either gate too
      pod[0] = POD_MIN + rand() % (POD_MAX - POD_MIN + 1);
      pod[1] = POD_MIN + rand() % (POD_MAX - POD_MIN + 1);
      reserve[0] = reserve[1] = RES_MAX;
    }
    err = 0;
    frame();
    if (err && fails++ < 12)
      printf("frame %d: line %d (main.c:%d)  ball %d,%d  pods %d,%d  beam %d\n",
             n, err - 1, err_src, ball_x, ball_y, pod[0], pod[1], owner);
  }
  printf("schedule failures: %d / %d frames\n", fails, frames_n);
  printf("arena lines: %ld\n", lines);
  histogram("spare cycles a line", hist_total);
  histogram("largest single gap", hist_max);
  return fails != 0;
}
