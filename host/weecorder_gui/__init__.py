"""Weecorder lab GUI: backpack control over BLE, offload and quality checks
over the dock's USB, firmware flashing over the dock's slot-1 J-Link.

    python -m weecorder_gui          (from the host/ directory)

Everything the GUI does is a thin layer over the command-line tools next to
it (weecorder_ble.py, weecorder_offload.py, weecorder_parse.py,
weecorder_check.py, weecorder_sync.py); the tools remain usable on their own.
"""
