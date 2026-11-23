# Marks the J-Link EDU "Terms of use" as acknowledged for today.
#
# The J-Link EDU shows a terms dialog once per day. Unattended tools that use
# the J-Link DLL (nrfutil device program/erase/reset/recover, RTT logging
# started from a script) cannot click it: nrfutil's worker opens the dialog
# through JLinkGUIServer.exe, the window stays behind everything else, and
# the worker gives up after about a minute with "Timed out waiting for
# response from worker". On 2026-11-19 that left backpack A002 half-erased
# until someone could click (firmware/README.md, "Two traps").
#
# The dialog's "Do not show this message again today" box stores today's
# date as a DWORD 0xYYYYMMDD (hex-packed year, month, day) in the registry;
# on J-Link V9.82 that is under HKCU\Software\SEGGER\J-Link\DontShowAgain
# (older versions used the J-Link key itself). This script writes today's
# value for both the EDU and the EDU Mini, which is what ticking the box
# does. Scheduled at logon and at 00:01 daily by the task
# "JLink EDU terms accept" (see firmware/README.md for the one-line
# registration). Same idea as github.com/lucoot/jlinkEDUagree, with the
# V9 registry path and a locale-independent date.
#
# Scope: this only pre-ticks SEGGER's own daily reminder. It does not change
# what the EDU probe is licensed for (non-commercial, educational use).

$key = 'HKCU:\Software\SEGGER\J-Link\DontShowAgain'
$d = Get-Date
$value = ($d.Year -shl 16) -bor ($d.Month -shl 8) -bor $d.Day

if (-not (Test-Path $key)) {
    New-Item -Path $key -Force | Out-Null
}
foreach ($name in 'LicenseEDU_DontShowAgainToday', 'LicenseEDUMini_DontShowAgainToday') {
    Set-ItemProperty -Path $key -Name $name -Value $value -Type DWord
}
"J-Link EDU terms marked accepted for {0} (0x{1:X8})" -f $d.ToString('yyyy-MM-dd'), $value
