#!/usr/bin/env bash
# Loads the QSPI update slots and the update metadata through the J-Link, and
# shows both. From the repo root:
#
#   tools/debug/slots.sh load A|B [image]   # a signed image into a slot;
#                                           # build/app/kepler_demo_app_signed.bin
#                                           # by default
#   tools/debug/slots.sh meta --good A --pending B --trial none
#                                           # write the metadata: all three
#                                           # fields, each A, B or none
#   tools/debug/slots.sh meta --clear       # write all three as none
#   tools/debug/slots.sh show               # the board state: what runs,
#                                           # each image, the metadata
#   tools/debug/slots.sh show --verify      # also check each image's
#                                           # signature against keys/*.pub
#
# Each command resets the board and lets it run afterwards, so boot stage 2
# acts on what was written. meta writes copy 1 and erases copy 2; see
# tools/boot/meta.py. show reads the image headers and signatures in
# internal flash and the slots, but checks the signatures only with
# --verify. The addresses come from mk/layout.mk.
#
# See tools/debug/README.md.
set -uo pipefail

QSPI=0x90000000
layout() {
  awk -v name="$1" '$1 == name && $2 == ":=" { print $3 }' mk/layout.mk
}
slot_a=$(layout QSPI_SLOT_A)
slot_b=$(layout QSPI_SLOT_B)
slot_size=$(layout QSPI_SLOT_SIZE)
meta_1=$(layout QSPI_META_1)
meta_2=$(layout QSPI_META_2)
[[ -n $slot_a && -n $slot_b && -n $slot_size && -n $meta_1 && -n $meta_2 ]] ||
  { echo "QSPI addresses not found in mk/layout.mk: run from the repo root" >&2
    exit 1; }

hex() { printf '0x%08X' $((QSPI + $1)); }

mkdir -p build/slots
script=build/slots/slots.jlink

# Runs the J-Link commands on stdin, between connecting and letting the
# board run; prints the J-Link output only if it fails. All of a command's
# reads go in one call: J-Link Commander lets the core run when it
# disconnects, so a second call would find boot stage 2 moved on.
jlink() {
  { printf 'ExitOnError 1\ndevice STM32F746NG\nsi SWD\nspeed 4000\nconnect\nr\n'
    cat
    printf 'r\ng\nexit\n'; } > "$script"
  local out
  out=$(JLinkExe -CommandFile "$script" 2>&1) ||
    { echo "$out"; echo "J-Link failed: see above" >&2; exit 1; }
}

# The header comment, from line 2 to the first line that isn't a comment
usage() {
  awk 'NR > 1 && !/^#/ { exit } NR > 1 { sub(/^# ?/, ""); print }' "$0" >&2
  exit 2
}

case ${1:-} in
  load)
    case ${2:-} in
      A | a) offset=$slot_a ;;
      B | b) offset=$slot_b ;;
      *) usage ;;
    esac
    image=${3:-build/app/kepler_demo_app_signed.bin}
    [[ -f $image ]] || { echo "$image missing: run make first" >&2; exit 1; }
    (( $(stat -c %s "$image") <= slot_size )) ||
      { echo "$image is bigger than a slot" >&2; exit 1; }
    jlink <<EOF
loadbin $image $(hex "$offset")
verifybin $image $(hex "$offset")
EOF
    echo "Loaded $image into slot ${2^^} at $(hex "$offset")"
    ;;
  meta)
    shift
    python3 tools/boot/meta.py write "$@" build/slots/meta.bin || exit 1
    jlink <<EOF
loadbin build/slots/meta.bin $(hex "$meta_1")
verifybin build/slots/meta.bin $(hex "$meta_1")
EOF
    echo "Loaded at $(hex "$meta_1"), copy 2 at $(hex "$meta_2") erased"
    ;;
  show)
    # After a reset the QSPI peripheral is off, and the J-Link reads the
    # 0x90000000 window as zeros. So run to boot stage 2's boot_meta_load(),
    # where qspi_init() has run and nothing is written yet, and put the
    # peripheral in memory-mapped mode as qspi_memory_mapped() does:
    # QUADSPI_CCR at 0xA0001014, quad output read (0x6B) with 8 dummy
    # cycles. boot stage 2's indirect reads work from either mode afterwards.
    elf=build/stage2/kepler_demo_stage2.elf
    [[ -f $elf ]] || { echo "$elf missing: run make first" >&2; exit 1; }
    load=$(arm-none-eabi-nm "$elf" |
           awk '$3 == "boot_meta_load" { print $1 }')
    [[ -n $load ]] || { echo "boot_meta_load not found in $elf" >&2; exit 1; }
    verify=0
    case ${2:-} in
      "") ;;
      --verify) verify=1 ;;
      *) usage ;;
    esac
    parts=build/slots/parts
    rm -rf "$parts" && mkdir -p "$parts"
    # A first pass, read-only and without a reset: internal flash can be
    # read while the application runs. The internal image's header says
    # where its signature starts, which the main pass needs. The version
    # counter's sector is read here too.
    app_image=$(layout APP_IMAGE)
    counter_start=$(layout COUNTER_START)
    counter_size=$(layout COUNTER_SIZE)
    printf 'ExitOnError 1\ndevice STM32F746NG\nsi SWD\nspeed 4000\nconnect\nsavebin %s 0x%08X 2C\nsavebin %s 0x%08X %X\nexit\n' \
      "$parts/internal_head.bin" "$app_image" \
      "$parts/counter.bin" "$counter_start" "$counter_size" \
      > build/slots/head.jlink
    out=$(JLinkExe -CommandFile build/slots/head.jlink 2>&1) ||
      { echo "$out"; echo "J-Link failed: see above" >&2; exit 1; }
    sig=$(python3 tools/boot/meta.py sig-offset "$parts/internal_head.bin")

    # The main pass. savebin takes the byte count in hex: 0x14 is one
    # metadata record, 0x2C an image header's fields up to the end of the
    # build ID, and 0x40 a signature. The slots' signatures are read where the
    # internal image's is: a slot holding the same image has it there.
    # --verify reads the internal image and both whole slots too, about 13
    # seconds; meta.py trims each slot to the size its header gives.
    whole=$(printf '%X' "$slot_size")
    jlink <<EOF
SetBP $load
g
WaitHalt 10000
ClrBP 1
w4 A0001014 0F20256B
savebin $parts/copy1.bin $(hex "$meta_1") 14
savebin $parts/copy2.bin $(hex "$meta_2") 14
savebin $parts/slot_a_head.bin $(hex "$slot_a") 2C
savebin $parts/slot_b_head.bin $(hex "$slot_b") 2C
$( [[ -n $sig ]] &&
   printf 'savebin %s 0x%08X 40\n' "$parts/internal_sig.bin" $((app_image + 16#$sig)) &&
   printf 'savebin %s %s 40\n' "$parts/slot_a_sig.bin" "$(hex $((slot_a + 16#$sig)))" &&
   printf 'savebin %s %s 40\n' "$parts/slot_b_sig.bin" "$(hex $((slot_b + 16#$sig)))")
$( (( verify )) && [[ -n $sig ]] &&
   printf 'savebin %s 0x%08X %X\n' "$parts/image_internal.bin" "$app_image" $((16#$sig + 0x40)))
$( (( verify )) &&
   printf 'savebin %s %s %s\n' "$parts/image_a.bin" "$(hex "$slot_a")" "$whole" &&
   printf 'savebin %s %s %s\n' "$parts/image_b.bin" "$(hex "$slot_b")" "$whole")
EOF
    state=(tools/boot/meta.py state
           --meta "$parts/copy1.bin" "$parts/copy2.bin"
           --meta-at "$(hex "$meta_1")" "$(hex "$meta_2")"
           --slot-at "$(hex "$slot_a")" "$(hex "$slot_b")"
           --internal-at "$app_image" --counter "$parts/counter.bin"
           --internal "$parts/internal_head.bin" "$parts/internal_sig.bin"
           --slot-a "$parts/slot_a_head.bin" "$parts/slot_a_sig.bin"
           --slot-b "$parts/slot_b_head.bin" "$parts/slot_b_sig.bin")
    if (( verify )); then
      uv run --quiet --project ground_station python "${state[@]}" \
        --images "$parts/image_internal.bin" "$parts/image_a.bin" \
        "$parts/image_b.bin"
    else
      python3 "${state[@]}"
    fi
    ;;
  *) usage ;;
esac
