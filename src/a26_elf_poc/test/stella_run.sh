#!/bin/sh
# Run a ROM in Stella's debugger with scripted commands; save a snapshot and
# the frame's scanline count.
#
#   CMDS='frame 60\n' test/stella_run.sh ROM OUTDIR NAME
#
# CMDS: debugger commands, one a line (printf escapes). Joystick pins are
# active low: "joy0fire 0" presses the left fire button, "joy0fire 1"
# releases it (joy0* is the left joystick, joy1* the right).
#
# Writes OUTDIR/NAME.png (the snapshot) and OUTDIR/NAME.lines (scanlines
# in the last frame: 262 for a good NTSC frame).
#
# Stella runs a debugger script from ~/.config/stella/autoexec.script; this
# writes that file for the run and removes it afterwards. Don't run two of
# these at once.
ROM=${1:?rom}; OUT=${2:?outdir}; NAME=${3:?name}
AUTOEXEC="$HOME/.config/stella/autoexec.script"
TMP="${OUT:?}/.tmp_${NAME:?}"
mkdir -p "$TMP"
# after the commands: _scanEnd into spare RIOT RAM ($f8/$f9), dumped to a
# file (debugger output can't be saved from a script), then a snapshot
printf "${CMDS}ram \$f8 <_scanEnd\nram \$f9 >_scanEnd\ndump \$f8 \$f9 1\nsavesnap\n" > "$AUTOEXEC"
stella -debug -userdir "$TMP" -snapsavedir "$TMP" "$ROM" >/dev/null 2>&1 &
PID=$!
i=0
while [ $i -lt 60 ]; do
  ls "$TMP"/*_dbg_*.png >/dev/null 2>&1 && break
  sleep 0.5; i=$((i + 1))
done
sleep 0.7
kill $PID 2>/dev/null
rm -f "$AUTOEXEC"
mv "$TMP"/*_dbg_*.png "$OUT/$NAME.png" 2>/dev/null
# the dump reads "f8: lo hi"
LINES=$(sed -E 's/^f8: ([0-9a-fA-F]+) ([0-9a-fA-F]+).*/\2 \1/' "$TMP"/*.dump 2>/dev/null |
        { read hi lo; [ -n "$hi" ] && echo $((0x$hi * 256 + 0x$lo)); })
echo "$LINES" > "$OUT/$NAME.lines"
rm -f "$TMP"/*.dump
rmdir "$TMP" 2>/dev/null
echo "$NAME: ${LINES:-no result} lines"
