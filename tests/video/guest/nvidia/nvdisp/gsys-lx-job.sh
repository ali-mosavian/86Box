# Job body of the nvdisp Linux run (NVIDIA 71.86 on Debian 5 or 6): job.sh sources the harness's lib.sh ($J is the
# job CD, $R the results), then this. It loads the NVIDIA module, builds gsys-xv in the guest and starts X with
# gsys-xorg.conf and the client gsys-lx-x.sh, which makes the mode sets, DPMS, Xv and standby requests. Log
# verbosity 6 makes the X driver print the EDID it read, in hex (71.86 prints it from level 5, the hex from 6).
sysinfo
modprobe nvidia > $R/modprobe-nvidia.txt 2>&1
echo "rc=$?" >> $R/modprobe-nvidia.txt
[ -e /dev/nvidiactl ] || mknod -m 666 /dev/nvidiactl c 195 255
[ -e /dev/nvidia0 ] || mknod -m 666 /dev/nvidia0 c 195 0
cat /proc/driver/nvidia/version /proc/driver/nvidia/cards/* > $R/proc-nvidia.txt 2>&1
# Load addresses: a guest that hangs after standby is profiled by the host, and its PCs are matched against these.
cat /proc/modules > $R/modules.txt 2>&1
cat /sys/power/state > $R/power-state.txt 2>&1
say "sleep states: $(cat /sys/power/state 2>&1); $(dmesg | grep -m1 'ACPI: (supports')"
gcc -O -Wall -o /tmp/gsys-xv $J/gsys-xv.c /usr/lib/libXv.so.1 /usr/lib/libX11.so.6 > $R/gsys-xv-build.txt 2>&1
say "gsys-xv build rc=$?"
say "PHASE x"
rm -f /tmp/.X0-lock /tmp/.X11-unix/X0
xinit /bin/sh $J/gsys-lx-x.sh -- $XSERVER :0 vt7 -nolisten tcp -config $J/gsys-xorg.conf -logfile $R/Xorg-gsys.log \
    -logverbose 6 > $R/xinit.txt 2>&1
say "X ended rc=$?"
finish
power_off
