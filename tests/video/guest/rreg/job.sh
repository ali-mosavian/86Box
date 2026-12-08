# rreg's guest job: the body of a job CD for the ATI Linux images (mkjob.sh puts lib.sh's say, snap, finish and
# power_off above it). The first boot blacklists radeon and radeonfb, so no driver binds the board, and reboots; the
# job runs again from the start and, on the second boot, runs rreg on the board as the video BIOS POSTed it. The log,
# and BMPs of failed image checks, go to the results disk under OUT.
if ! grep -q 'blacklist radeon' /etc/modprobe.d/rreg.conf 2>/dev/null; then
    say "rreg: blacklisting radeon and radeonfb, rebooting"
    printf 'blacklist radeon\nblacklist radeonfb\n' > /etc/modprobe.d/rreg.conf
    update-initramfs -u > $R/update-initramfs.txt 2>&1
    sync
    reboot
    while :; do sleep 60; done
fi
uname -a > $R/uname.txt
lspci -vvnn > $R/lspci.txt 2>&1
lsmod > $R/lsmod.txt 2>&1
lsmod | grep -q '^radeon' && say "rreg: radeon is loaded, results are void"
dev=
for d in /sys/bus/pci/devices/*; do
    [ "$(cat $d/vendor)" = 0x1002 ] || continue
    case $(cat $d/class) in 0x03*) dev=$d ;; esac
done
cp $J/rreg /tmp/rreg && chmod 755 /tmp/rreg
mkdir -p $R/OUT
say "rreg board $dev ${RREG_ONLY:+only $RREG_ONLY}"
/tmp/rreg $dev -fw /lib/firmware/radeon/R100_cp.bin -o $R/OUT/rreg.log -dump $R/OUT ${RREG_ONLY:+-only $RREG_ONLY} \
    > $R/rreg-stdout.txt 2>&1
say "rreg end rc=$?"
finish
power_off
