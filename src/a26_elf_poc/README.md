# Refhraktor ELF proof of concept

The B' kernel as an ELF cartridge, without bus stuffing: a playable versus
screen. It is the proof of concept and the basis for the new game, which is
being planned again from scratch. Notes on the kernel itself are at the top
of [main.c](main.c).

From this directory (or `make`, `make fuzz`, `make stella` at the repo root):

```
make            the ROM: build/a26_elf_poc/refhraktor_poc.bin (Arm GNU toolchain)
make fuzz       host harness: every line's schedule over random play
make stella     scripted play in Stella 7+: 262 line frames, snapshots in
                build/a26_elf_poc/stella
```

Tools are found through the repo's [tools.mk](../../tools.mk).

Controls: the left joystick drives the bottom pod, the right joystick the top
pod (in Stella: arrows + space, and Y/G/H/J + F).

## Rules for the frame code

**Do all positions, score digits and other calculation during overblank, in
`update()`.** While the picture is drawn the ARM may run only a few 6507
cycles ahead of the 6507 (in Stella, 6). If it spends longer than that
working something out between two writes, the 6507 fetches an instruction
that isn't there yet and jams: the frame is lost and the screen freezes.
This happened with a 44-step loop working out the bottom pod's position on
a line with no WSYNC before it. The emitter in `frame()` and the line
functions should only look up values that `update()` has already worked out.
Long work done once (`build()`) goes before the first write to the 6507.

**Every write lands on a known cycle.** `sta_at(reg, cycle)` pads to the
cycle with NOPs and a JMP. Stores take 3 cycles and loads 2, so a gap of
exactly 1 cycle can't be padded, and two stores can't end 4 cycles apart. A
schedule that can't be met calls `fail()`: the top band turns red and shows
the screen line in place of the score. `make fuzz` reports the source line.

**Arena lines are exactly 76 cycles, back to back, with no WSYNC.** COLUBK
turns grey at cycle 29 and black at cycle 60, both exact. The 28 cycles
between them must be filled exactly, so each line picks its writes: ENAM0 and
HMM0 only when they change, and GRP0/GRP1 from X on the shadow's clean-up
lines.

**X is 0 for the whole frame.** Stores from X are the free zeros (black,
playfield off, strobes).

## Testing

- `test/harness.c` compiles `main.c` on the host (`-DHOST`, vcsLib stubbed) and
  runs 200,000 frames of random play, moving the ball and pods to random
  places every few frames. It reports schedule failures and the spare cycles
  on arena lines. It can't see real-time ARM timing; Stella can.
- `test/scenarios.sh` plays the ROM in Stella through scripted joystick
  sequences (`test/stella_run.sh` runs one). Each must report 262 lines.
  Debugger joystick pins are active low: `joy0fire 0` presses fire. The
  scripts write `~/.config/stella/autoexec.script` for each run and remove it
  afterwards, so don't run two at once.
