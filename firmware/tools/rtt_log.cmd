@echo off
rem Stream the firmware log (SEGGER RTT channel 0) from an nRF52840 through any J-Link.
rem Usage: rtt_log.cmd [logfile]   (Ctrl+C to stop; the log is also written to the file)
set LOG=%1
if "%LOG%"=="" set LOG=rtt_log.txt
"C:\Program Files\SEGGER\JLink_V982\JLinkRTTLogger.exe" -Device NRF52840_XXAA -If SWD -Speed 4000 -RTTChannel 0 "%LOG%"
