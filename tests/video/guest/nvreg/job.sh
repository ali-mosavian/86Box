# nvreg's guest job: the body of a job CD for the compat library's Linux images (its lib.sh gives say, shot,
# waitfor, snap, sysinfo, console_text, finish and power_off; cell.sh sets GREG_DRIVER above this body). It runs the
# register cases with no driver bound to the board, then one driver phase:
#   nvidiafb V2: nvidiafb (NVIDIA's nv_hw.c) sets a mode and, with hwcur=1, its hardware cursor; screenshots of its
#            own text cursor and of nvreg's 32x32 red cursor image at (64,64), shown and hidden (Debian's lenny and
#            squeeze kernels have no rivafb)
#   nouveau  F11: which VBIOS source nouveau takes (it tries PRAMIN first), from its kernel log
#   none     the register cases only
sysinfo
dev=
for d in /sys/bus/pci/devices/*; do
    # the Riva 128 (NV3) carries the NVIDIA/SGS-Thomson joint vendor ID 12d2, every later chip 10de
    case $(cat $d/vendor) in 0x10de|0x12d2) ;; *) continue ;; esac
    case $(cat $d/class) in 0x03*) dev=$d ;; esac
done
cp $J/greg /tmp/greg && chmod 755 /tmp/greg
mkdir -p $R/OUT
say "greg board $dev driver $GREG_DRIVER"
/tmp/greg $dev/resource0 $dev/resource1 -o $R/OUT/greg-registers.log > $R/greg-registers-stdout.txt 2>&1
say "greg registers end rc=$?"
snap registers

case "$GREG_DRIVER" in
nvidiafb)
    say "PHASE nvidiafb"
    modprobe fbcon > $R/modprobe-fbcon.txt 2>&1
    # hwcur=1: the console cursor in the hardware cursor (off by default); no acceleration, only the cursor is
    # under test
    modprobe nvidiafb hwcur=1 noaccel=1 > $R/modprobe-nvidiafb.txt 2>&1
    echo "rc=$?" >> $R/modprobe-nvidiafb.txt
    if waitfor 30 grep -q . /proc/fb; then
        echo 0 > /sys/class/graphics/fbcon/cursor_blink 2> /dev/null
        fbset -i > $R/fbset-nvidiafb.txt 2>&1
        snap nvidiafb
        console_text "nvidiafb: its own hardware cursor follows the last line"
        shot greg-nvidiafb
        printf '\033[?25l' > /dev/tty1  # the text cursor off, so the console leaves the cursor alone
        /tmp/greg $dev/resource0 $dev/resource1 -cursor on -o $R/OUT/greg-cursor-on.log > $R/greg-cursor-on-stdout.txt 2>&1
        shot greg-cursor-on
        /tmp/greg $dev/resource0 $dev/resource1 -cursor off -o $R/OUT/greg-cursor-off.log > $R/greg-cursor-off-stdout.txt 2>&1
        shot greg-cursor-off
    else
        say "nvidiafb: no framebuffer after 30 s"
        snap nvidiafb
    fi
    ;;
nouveau)
    say "PHASE nouveau"
    modprobe nouveau > $R/modprobe-nouveau.txt 2>&1 &
    # nouveau_bios.c NVShadowVBIOS: PRAMIN, then PROM, PCIROM and ACPI, until an image "appears to be valid"
    waitfor 120 sh -c 'dmesg | grep -q "appears to be valid\|No valid BIOS"' || say "nouveau: no VBIOS verdict after 120 s"
    dmesg | grep "BIOS image\|BIOS signature\|BIOS checksum\|appears to be valid\|No valid BIOS" |
        while IFS= read -r l; do say "kmsg $l"; done
    snap nouveau
    ;;
esac
finish
power_off
