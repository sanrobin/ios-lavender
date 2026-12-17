#!/usr/bin/env python3
"""Send a command to the phone over USB networking (kernel 0174, sweetusb=2).

    python tools/sweet-cmd.py recovery     # reboot into recovery
    python tools/sweet-cmd.py bootloader   # reboot into fastboot
    python tools/sweet-cmd.py panic        # kernel panic (tests the watchdog)

The phone is 192.168.7.2, commands go to UDP port 5141. The reboot itself is
done by the loader's Silver 0 watchdog (shim/silver_helper.c), which also
reboots into recovery by itself when the kernel stops (silverwdt=, 30 s).
"""
import socket, sys

cmds = {'recovery': 'SWEET reboot recovery', 'bootloader': 'SWEET reboot bootloader',
        'fastboot': 'SWEET reboot bootloader', 'panic': 'SWEET panic'}
if len(sys.argv) != 2 or sys.argv[1] not in cmds:
    sys.exit(__doc__)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
for _ in range(3):
    s.sendto(cmds[sys.argv[1]].encode(), ('192.168.7.2', 5141))
print('sent:', cmds[sys.argv[1]])
