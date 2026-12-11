#!/usr/bin/env python3
"""Receive and print IDS motion packets (MotionPacketV1 "IDSM", see docs/MOTION.md).

Usage: python3 tools/motion_monitor.py [--port 4123] [--count N] [--every 10]
A reference decoder for whoever integrates the Nigerian Army's chosen motion platform, and a way
to check the feed before a platform is connected. Lines that are not IDSM packets (the "text"
output format) are printed as they arrive.
"""
import argparse, math, socket, struct

FMT = "<4sII f 6f 6f 3f 3f 3f f f f f"
SIZE = struct.calcsize(FMT)   # 116
DOFS = ["surge", "sway", "heave", "roll", "pitch", "yaw"]
STATUS = ["paused", "estop", "finished", "input_fault", "fading", "closing"]

def decode(b):
    v = struct.unpack(FMT, b[:SIZE])
    return {"magic": v[0], "sequence": v[1], "status": v[2], "time": v[3],
            "pose": v[4:10], "normalized": v[10:16], "specific_force": v[16:19],
            "angular_velocity": v[19:22], "attitude": v[22:25], "speed": v[25],
            "rpm": v[26], "gear": int(v[27]), "gain": v[28]}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=4123)
    ap.add_argument("--count", type=int, default=0)
    ap.add_argument("--every", type=int, default=10, help="print every Nth packet")
    a = ap.parse_args()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("0.0.0.0", a.port))
    s.settimeout(2.0)
    n = 0
    print(f"listening on udp/{a.port} (IDSM packet size {SIZE} bytes)")
    while a.count == 0 or n < a.count:
        try:
            b, _ = s.recvfrom(2048)
        except socket.timeout:
            print("no packets for 2 s: a platform must wash out to neutral on signal loss")
            continue
        n += 1
        if len(b) != SIZE or b[:4] != b"IDSM":
            print(b.decode(errors="replace").rstrip())
            continue
        p = decode(b)
        if n % a.every:
            continue
        flags = ",".join(f for i, f in enumerate(STATUS) if p["status"] >> i & 1) or "-"
        pose = " ".join(f"{d}={p['pose'][i]:+.3f}m" if i < 3 else f"{d}={math.degrees(p['pose'][i]):+.2f}deg" for i, d in enumerate(DOFS))
        print(f"#{p['sequence']:6d} t={p['time']:7.2f} gain={p['gain']:.2f} [{flags}] {pose} speed={p['speed'] * 3.6:5.1f}km/h")

if __name__ == "__main__":
    main()
