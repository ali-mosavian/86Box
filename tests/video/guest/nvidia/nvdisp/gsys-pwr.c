/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-pwr: standby and resume (gap F2). XP 29.57's resource
 *          manager (mcPowerEnterL1/L2/L3, from NVSetPowerState for
 *          VideoPowerStandBy, Suspend and Off) ends with PCI power state
 *          D3 written through BAR0's mirror of configuration space (1864h
 *          |= 3), and mcPowerResume works through BAR0 until it clears
 *          those bits last. The program logs the system's sleep states,
 *          then asks for standby: SetSuspendState(FALSE, TRUE, FALSE)
 *          from powrprof.dll (SE_SHUTDOWN_NAME enabled first on NT), else
 *          SetSystemPowerState(TRUE, TRUE). The host wakes the machine
 *          once it sleeps; the call then returns and the program shows
 *          the next step, unless the resume hung. XP shows its Welcome
 *          screen over the program after a resume while the global power
 *          policy asks for a password (EnablePasswordLogon), so the
 *          program clears that flag first (powrprof.dll
 *          ReadGlobalPwrPolicy / WriteGlobalPwrPolicy). XP with the
 *          Welcome screen on still shows it after a resume, so there the
 *          "back from standby" log line is the evidence.
 *
 *          Steps (marker program 4):
 *            1  GSYS_SLEEP: before standby; F9 asks for it
 *            2  GSYS_SHOT: back from standby
 *            7  GSYS_SHOT: the system refused standby (the log says how)
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gsys.h"
#include <powrprof.h>

const char gsys_name[]  = "gsys-pwr";
const int  gsys_program = 4;

static void
privilege(void)
{
    BOOL(WINAPI * open)
    (HANDLE, DWORD, PHANDLE) = (BOOL(WINAPI *)(HANDLE, DWORD, PHANDLE)) gsys_proc("advapi32.dll", "OpenProcessToken");
    BOOL(WINAPI * lookup)
    (LPCSTR, LPCSTR, PLUID) = (BOOL(WINAPI *)(LPCSTR, LPCSTR, PLUID)) gsys_proc("advapi32.dll", "LookupPrivilegeValueA");
    BOOL(WINAPI * adjust)
    (HANDLE, BOOL, PTOKEN_PRIVILEGES, DWORD, PTOKEN_PRIVILEGES, PDWORD) = (BOOL(WINAPI *)(HANDLE, BOOL, PTOKEN_PRIVILEGES, DWORD, PTOKEN_PRIVILEGES, PDWORD))
        gsys_proc("advapi32.dll", "AdjustTokenPrivileges");
    HANDLE           token;
    TOKEN_PRIVILEGES tp;
    if (!open || !lookup || !adjust || !open(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        gsys_log("no process token (Windows 9x)");
        return;
    }
    tp.PrivilegeCount           = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    lookup(NULL, "SeShutdownPrivilege", &tp.Privileges[0].Luid);
    gsys_log("SeShutdownPrivilege: %d (error %lu)", adjust(token, FALSE, &tp, 0, NULL, NULL), GetLastError());
    CloseHandle(token);
}

static void
no_password_on_resume(void)
{
    BOOLEAN(WINAPI * get)
    (PGLOBAL_POWER_POLICY) = (BOOLEAN(WINAPI *)(PGLOBAL_POWER_POLICY)) gsys_proc("powrprof.dll", "ReadGlobalPwrPolicy");
    BOOLEAN(WINAPI * set)
    (PGLOBAL_POWER_POLICY) = (BOOLEAN(WINAPI *)(PGLOBAL_POWER_POLICY)) gsys_proc("powrprof.dll", "WriteGlobalPwrPolicy");
    GLOBAL_POWER_POLICY policy;
    if (!get || !set || !get(&policy)) {
        gsys_log("global power policy: none");
        return;
    }
    gsys_log("global power flags %08lx", policy.user.GlobalFlags);
    if (policy.user.GlobalFlags & EnablePasswordLogon) {
        policy.user.GlobalFlags &= ~EnablePasswordLogon;
        gsys_log("password on resume off: %d (error %lu)", set(&policy), GetLastError());
    }
}

static void
log_capabilities(void)
{
    BOOLEAN(WINAPI * caps)
    (PSYSTEM_POWER_CAPABILITIES) = (BOOLEAN(WINAPI *)(PSYSTEM_POWER_CAPABILITIES)) gsys_proc("powrprof.dll", "GetPwrCapabilities");
    SYSTEM_POWER_CAPABILITIES c;
    SYSTEM_POWER_STATUS       s;
    if (caps && caps(&c))
        gsys_log("sleep states: S1 %d S2 %d S3 %d S4 %d S5 %d, hibernation file %d, APM %d, video dim %d",
                 c.SystemS1, c.SystemS2, c.SystemS3, c.SystemS4, c.SystemS5, c.HiberFilePresent, c.ApmPresent,
                 c.VideoDimPresent);
    else
        gsys_log("GetPwrCapabilities: none");
    if (GetSystemPowerStatus(&s))
        gsys_log("AC line %d, battery flag %d", s.ACLineStatus, s.BatteryFlag);
}

int
gsys_main(int argc, char **argv)
{
    BOOLEAN(WINAPI * suspend)
    (BOOLEAN, BOOLEAN, BOOLEAN) = (BOOLEAN(WINAPI *)(BOOLEAN, BOOLEAN, BOOLEAN)) gsys_proc("powrprof.dll", "SetSuspendState");
    BOOL(WINAPI * system_state)
    (BOOL, BOOL) = (BOOL(WINAPI *)(BOOL, BOOL)) gsys_proc("kernel32.dll", "SetSystemPowerState");
    DWORD start;
    BOOL  ok = FALSE;
    (void) argc;
    (void) argv;
    ShowCursor(FALSE);
    SetCursorPos(gsys_w - 1, gsys_h - 1);
    log_capabilities();
    privilege();
    no_password_on_resume();
    gsys_set_background(gsys_colour(GSYS_CYAN));
    gsys_step(1, GSYS_SLEEP, "standby on F9");
    start = GetTickCount();
    if (suspend) {
        ok = suspend(FALSE, TRUE, FALSE);
        gsys_log("SetSuspendState(standby): %d (error %lu) after %lu ms", ok, GetLastError(), GetTickCount() - start);
    }
    if (!ok && system_state) {
        start = GetTickCount();
        ok    = system_state(TRUE, TRUE);
        gsys_log("SetSystemPowerState(suspend): %d (error %lu) after %lu ms", ok, GetLastError(),
                 GetTickCount() - start);
    }
    gsys_set_background(gsys_colour(ok ? GSYS_GREEN : GSYS_RED));
    gsys_step(ok ? 2 : 7, GSYS_SHOT, ok ? "back from standby" : "standby refused");
    ShowCursor(TRUE);
    return ok ? 0 : 1;
}
