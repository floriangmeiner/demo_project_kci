#!/usr/bin/env bash
# Measures how long the bootloader stages take, on the board, with the
# J-Link: from reset until boot stage 2 jumps to the application.
#
#   tools/debug/boot_time.sh        # from the repo root, after make flash-boot
#                                   # and make flash
#
# Resets the board, zeroes the DWT cycle counter, sets a breakpoint on
# boot stage 2's call to boot_jump(), runs, and reads the counter and
# stage2_report when it stops. The stages run at 16 MHz, so 16 cycles are
# 1 µs. The board then runs on into the application.
#
# See tools/debug/README.md.
set -uo pipefail

ELF=build/stage2/kepler_demo_stage2.elf
[[ -f $ELF ]] || { echo "$ELF missing: run make first" >&2; exit 1; }

symbol() {
  arm-none-eabi-nm "$ELF" | awk -v name="$1" '$3 == name { print $1 }'
}
jump=$(symbol boot_jump)
report=$(symbol stage2_report)
[[ -n $jump && -n $report ]] ||
  { echo "boot_jump or stage2_report not found in $ELF" >&2; exit 1; }

script=build/boot_time.jlink
# DEMCR's TRCENA turns the DWT on, so the counter can be written.
# stage2_report is { result, version, check_cycles }.
cat > "$script" <<EOF
ExitOnError 1
device STM32F746NG
si SWD
speed 4000
connect
r
w4 E000EDFC 01000000
w4 E0001004 0
SetBP $jump
g
WaitHalt 30000
mem32 E0001004 1
mem32 $report 3
ClrBP 1
g
exit
EOF

out=$(JLinkExe -CommandFile "$script" 2>&1)
status=$?

# The lines look like "E0001004 = 05FECBFE" and
# "2000001C = 00000000 00000001 04C81A79"
total=$(awk '$1 == "E0001004" && $2 == "=" { print $3 }' <<<"$out")
check=$(awk -v a="${report^^}" '$1 == a && $2 == "=" { print $5 }' <<<"$out")

if [[ $status -ne 0 || -z $total || -z $check ]]; then
  echo "$out"
  echo "No cycle count read: did boot stage 2 reach boot_jump? See above." >&2
  exit 1
fi

ms() { awk -v c=$((16#$1)) 'BEGIN { printf "%11d cycles %8.1f ms", c, c / 16000 }'; }
echo "At 16 MHz:"
echo "  reset to boot stage 2's check: $(ms "$(printf '%X' $((16#$total - 16#$check)))")"
echo "  boot stage 2 checking the app: $(ms "$check")"
echo "  reset to boot stage 2's jump:  $(ms "$total")"
