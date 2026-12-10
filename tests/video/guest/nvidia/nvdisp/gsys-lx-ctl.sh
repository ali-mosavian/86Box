# Control job of the nvdisp Linux run (gap F2): standby and resume at the text console with NVIDIA's module not
# loaded, so the display chip is left alone. If this machine wakes ("WOKE" on port E9) and the full job
# (gsys-lx-job.sh) does not, the hang after resume is the display driver's, not the board's sleep state.
sysinfo
say "sleep states: $(cat /sys/power/state 2>&1); $(dmesg | grep -m1 'ACPI: (supports')"
say "PHASE control"
say "SLEEP standby"
echo standby > /sys/power/state 2> $R/standby-err.txt
say "WOKE rc=$? $(cat $R/standby-err.txt)"
dmesg | tail -60 > $R/dmesg-standby.txt
say "dmesg: $(grep -i -m3 'resum\|wake\|ACPI: Waking\|Back to C' $R/dmesg-standby.txt | tr '\n' ';')"
finish
power_off
