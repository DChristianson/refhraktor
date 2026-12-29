#!/bin/sh
# Play the ROM in Stella through scripted scenarios: each must keep a 262
# line frame (a jammed 6507 or a lost frame shows up as another count), and
# leaves a snapshot to look at in OUTDIR (default build/a26_elf_poc/stella).
#
#   test/scenarios.sh [ROM] [OUTDIR]     (make stella, from src/a26_elf_poc)
#
# A red top band in a snapshot, with a number in place of the score, is a
# schedule failure: the number is the screen line (see fail() in main.c).
cd "$(dirname "$0")/.." || exit 1
ROM=${1:-../../build/a26_elf_poc/refhraktor_poc.bin}
OUT=${2:-../../build/a26_elf_poc/stella}
mkdir -p "$OUT"
RUN=test/stella_run.sh
bad=0
run() {
  CMDS="$2" $RUN "$ROM" "$OUT" "$1"
  [ "$(cat "$OUT/$1.lines")" = "262" ] || bad=$((bad + 1))
}
run idle        'frame 60\n'
run bottom_fire 'frame 30\njoy0fire 0\nframe 16\n'
run top_fire    'frame 30\njoy1right 0\nframe 30\njoy1right 1\njoy1fire 0\nframe 16\n'
run both_fire   'frame 30\njoy1left 0\njoy0right 0\nframe 40\njoy1left 1\njoy0right 1\njoy1fire 0\njoy0fire 0\nframe 60\n'
run bottom_far  'frame 30\njoy0right 0\nframe 50\njoy0right 1\njoy0fire 0\nframe 25\n'
run mix         'frame 30\njoy0left 0\njoy1right 0\nframe 50\njoy0left 1\njoy1right 1\njoy1fire 0\nframe 30\njoy1fire 1\njoy0fire 0\nframe 30\n'
if [ $bad -ne 0 ]; then echo "$bad scenario(s) lost the 262 line frame"; exit 1; fi
echo "all scenarios: 262 lines (snapshots in $OUT)"
