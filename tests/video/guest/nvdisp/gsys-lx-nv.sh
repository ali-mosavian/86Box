# Job body of the nvdisp Linux run on the RIVA 128 (Debian 5): no NVIDIA Linux driver lists the RIVA 128, so X runs
# X.Org's nv driver (NVIDIA's open driver, 2.1.10 in lenny) with gsys-xorg.conf's layout and the client
# gsys-lx-x.sh, as gsys-lx-job.sh does with NVIDIA's own module. job.sh sources the harness's lib.sh ($J is the job
# CD, $R the results), then this. Once X has exited, a shot of the text console shows what the driver gave back.
sysinfo
sed -e 's/Driver "nvidia"/Driver "nv"/' -e '/NoLogo/d' $J/gsys-xorg.conf > /tmp/gsys-xorg-nv.conf
gcc -O -Wall -o /tmp/gsys-xv $J/gsys-xv.c /usr/lib/libXv.so.1 /usr/lib/libX11.so.6 > $R/gsys-xv-build.txt 2>&1
say "gsys-xv build rc=$?"
say "PHASE x"
rm -f /tmp/.X0-lock /tmp/.X11-unix/X0
xinit /bin/sh $J/gsys-lx-x.sh -- $XSERVER :0 vt7 -nolisten tcp -config /tmp/gsys-xorg-nv.conf \
    -logfile $R/Xorg-gsys.log -logverbose 6 > $R/xinit.txt 2>&1
say "X ended rc=$?"
say "PHASE text"
console_text "after X: the text console"
/tmp/gsys-xv settle
shot x-exit
finish
power_off
