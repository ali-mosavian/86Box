# X client of the nvdisp Linux jobs (gsys-lx-job.sh, gsys-lx-nv.sh). Each phase starts with "PHASE name" on port
# E9, which also lands in the emulator's console between the NV4_TRACE lines, and ends with a SHOT the host saves
# (lxrun's protocol).
#   mode     xrandr size changes and a VT switch (a shot of the text console, then X again): mode sets, where the
#            TNT's and TNT2's resource manager waits for the pixel PLL's lock bit (680514h bit 31, _nv007465rm) when
#            the post divider gets smaller (gap V5)
#   dpms     xset dpms force off, standby, suspend: CR1A bits 7:6; the screen must go black (gap V3)
#   inter    the interlaced 1200x900 mode of gsys-xorg.conf, if the driver kept it (gap V3: CR39)
#   edid     the EDID the driver read over DDC (CR3F/CR3E), from the X log: the server's own hex block (xf86PrintEDID,
#            a tab before each 16 bytes: nv, and 71.86 too) and 71.86's EDID section (its hex at log level 6)
#   gamma    a grey root before and under xgamma -gamma 0.5 (out = in^2): the driver loads the palette as a ramp
#   xv       gsys-xv at 2x, from source line 1, at 1.5x and 1:1 (gap V4: filters, OFFSET bit 5), then at 2x with
#            XV_ITURBT_709=1 where the port has it (the GeForce's PVIDEO FORMAT bit 24, the BT.709 matrix) and as
#            YV12 (whether the driver hands PVIDEO a planar buffer, FORMAT bit 0)
#   standby  echo standby > /sys/power/state; the host wakes the machine (SLEEP on E9 tells it to watch); then a
#            mode set and an Xv picture show whether the chip came back (gap F2)
n=gsys
R=/root/results/$n
mkdir -p $R
J=$(dirname $0)
export DISPLAY=:0 HOME=/root
e9() { /usr/local/bin/e9 "$@"; }
# A shot waits for the screen to show what was drawn (gsys-xv settle: X's drawing done, then whole frames).
shot() { _s=$(/tmp/gsys-xv settle 2>&1) || e9 "$1: $_s"; e9 "SHOT $1"; sleep 2; }
waitfor() { _wt=$1; shift; _wi=0; until "$@" > /dev/null 2>&1; do sleep 1; _wi=$((_wi + 1)); [ $_wi -ge $_wt ] && return 1; done; return 0; }
now() { xrandr -q 2>/dev/null | grep '\*' | tr -s ' ' | head -1; }
mode() {
    e9 "PHASE mode $1"
    xrandr -s $1 > $R/xrandr-$2.txt 2>&1
    e9 "mode $1 rc=$? now $(now)"
    shot mode-$2-$1
}
xv() {
    tag=$1
    shift
    /tmp/gsys-xv Overlay "$@" > $R/xv-$tag.txt 2>&1 &
    p=$!
    if waitfor 60 grep -q ready $R/xv-$tag.txt; then
        e9 "xv $tag: $(grep -v '^ready' $R/xv-$tag.txt | tr '\n' ' ')"
        shot xv-$tag
    else
        e9 "xv $tag failed: $(tail -1 $R/xv-$tag.txt)"
    fi
    kill $p
    wait $p 2>/dev/null
}

e9 "X $n up"
touch $R/up
xsetroot -solid '#204060'
xrandr -q > $R/xrandr.txt 2>&1
xvinfo > $R/xvinfo.txt 2>&1
e9 "xrandr: $(now); sizes $(grep -c '^ *[0-9]' $R/xrandr.txt); xv $(grep Adaptor $R/xvinfo.txt | tr -s ' ' | tr '\n' ';')"
shot start

mode 640x480 a
mode 1024x768 b
mode 800x600 c
mode 1024x768 d
e9 "PHASE vt"
chvt 1
waitfor 30 sh -c '[ "$(fgconsole)" = 1 ]'
shot vt-text
chvt 7
waitfor 30 sh -c '[ "$(fgconsole)" = 7 ]'
e9 "vt back: $(fgconsole)"
shot vt-back

e9 "PHASE dpms"
xset +dpms
for level in off standby suspend; do
    xset dpms force $level
    xset q > $R/xset-$level.txt 2>&1
    e9 "dpms $level: $(grep 'Monitor is' $R/xset-$level.txt | tr -s ' ')"
    shot dpms-$level
    xset dpms force on
    waitfor 30 sh -c "xset q | grep -q 'Monitor is On'"
    e9 "dpms on: $(xset q | grep 'Monitor is' | tr -s ' ')"
    shot dpms-on-$level
done

e9 "PHASE inter"
if grep -q '1200 x 900\|1200x900' $R/xrandr.txt; then
    mode 1200x900 i
    mode 1024x768 j
else
    e9 "no 1200x900 (interlaced) size: $(grep -i -A2 'interlace\|1200x900' $R/../Xorg-gsys.log 2>/dev/null | tr '\n' ';')"
fi

e9 "PHASE edid"
tab=$(printf '\t')
{ grep -i 'connected display\|monitor name\|manufacturer\|edid freq' $R/../Xorg-gsys.log
    grep "EDID (in hex):\$\|): $tab[0-9a-f]\{32\}\$" $R/../Xorg-gsys.log
    sed -n '/EDID Information for/,/End of EDID Information/p' $R/../Xorg-gsys.log; } > $R/edid.txt 2>&1
while read -r line; do e9 "x log: $line"; done < $R/edid.txt

e9 "PHASE gamma"
xsetroot -solid '#808080'
shot gamma-off
xgamma -gamma 0.5 > $R/xgamma.txt 2>&1
e9 "xgamma 0.5 rc=$? $(tr '\n' ' ' < $R/xgamma.txt)"
shot gamma-on
xgamma -gamma 1.0 > /dev/null 2>&1
xsetroot -solid '#204060'

e9 "PHASE xv"
xv 2x 0 96 256 192
xv line1 1 95 256 190
xv 1.5x 0 96 192 144
xv 1x 0 96 128 96
xv 709 0 96 256 192 XV_ITURBT_709=1
xv yv12 0 96 256 192 YV12

e9 "PHASE standby"
# The results so far (with the X log) go to the results disk first: a machine that does not come back loses nothing.
( . $J/lib.sh; finish )
if grep -qw standby /sys/power/state; then
    shot before-standby
    e9 "SLEEP standby"
    echo standby > /sys/power/state 2> $R/standby-err.txt
    rc=$?
    e9 "WOKE rc=$rc $(cat $R/standby-err.txt)"
    dmesg | tail -60 > $R/dmesg-standby.txt
    shot after-standby
    mode 800x600 e
    xv post 0 96 256 192
else
    e9 "no standby in /sys/power/state: $(cat /sys/power/state)"
fi
e9 "PHASE end"
touch $R/done
