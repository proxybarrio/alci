#!/usr/bin/env python3
# Test SNTP server for ktcp (task E7): answers on 127.0.0.1:123, which QEMU
# and 86Box user networking (slirp) show to the guest as 10.0.2.2:123, with
# the host time (stratum 2, origin timestamp echoed). While the file
# /tmp/ntp-silent exists it ignores requests. Run as root.
import socket, struct, time, os
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('127.0.0.1', 123))
while True:
    d, a = s.recvfrom(512)
    print('request from', a, len(d), flush=True)
    if len(d) < 48 or os.path.exists('/tmp/ntp-silent'):
        continue
    t = time.time() + 2208988800
    sec = int(t); frac = int((t - sec) * 2**32)
    orig = struct.unpack('!II', d[40:48])
    s.sendto(struct.pack('!BBbb11I', 0x24, 2, 0, -20, 0, 0, 0, sec, 0,
                         orig[0], orig[1], sec, frac, sec, frac), a)
