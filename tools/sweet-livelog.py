#!/usr/bin/env python3
"""Windows/Linux host side of the phone's live kernel log over USB (CDC-NCM, 0172).

    python tools/sweet-livelog.py [LOGFILE]

The phone (kernel sweetusb=2) is 192.168.7.2 and streams its console as UDP
to 192.168.7.1:5140. On Windows the inbox UsbNcm driver makes an adapter
with MAC 02-00-5E-77-EE-01; give it the address once (elevated PowerShell):
    New-NetIPAddress -InterfaceAlias "<adapter>" -IPAddress 192.168.7.1 -PrefixLength 24
"""
import socket, sys

out = open(sys.argv[1], 'ab') if len(sys.argv) > 1 else None
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('192.168.7.1', 5140))
print('listening on 192.168.7.1:5140 (Ctrl+C to stop)', file=sys.stderr)
try:
    while True:
        d = s.recv(4096)
        sys.stdout.write(d.decode('utf-8', 'replace'))
        sys.stdout.flush()
        if out:
            out.write(d); out.flush()
except KeyboardInterrupt:
    pass
