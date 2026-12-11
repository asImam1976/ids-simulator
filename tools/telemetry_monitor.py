#!/usr/bin/env python3
"""Receive and print IDS telemetry packets (TelemetryPacketV1, see docs/INTERFACES.md).

Usage: python3 tools/telemetry_monitor.py [--port 9200] [--count N]
Motion-platform and dashboard integrators can use this as a reference decoder.
"""
import argparse, socket, struct

FMT = "<4sII f 3f 3f 3f 3f 3f f f i 4f f 4f 4f 4f f"
NAMES = ["magic", "sequence", "status", "time", "pos", "vel", "ypr", "accel", "angvel", "speed", "rpm",
         "gear", "inputs", "ffb", "slip_ratio", "slip_angle", "susp", "score"]
SIZE = struct.calcsize(FMT)

def decode(b):
    v = struct.unpack(FMT, b[:SIZE])
    i = 0; out = {}
    def take(n):
        nonlocal i
        r = v[i:i + n]; i += n
        return r if n > 1 else r[0]
    out["magic"] = take(1); out["sequence"] = take(1); out["status"] = take(1); out["time"] = take(1)
    out["pos"] = take(3); out["vel"] = take(3); out["ypr"] = take(3); out["accel"] = take(3); out["angvel"] = take(3)
    out["speed"] = take(1); out["rpm"] = take(1); out["gear"] = take(1); out["inputs"] = take(4); out["ffb"] = take(1)
    out["slip_ratio"] = take(4); out["slip_angle"] = take(4); out["susp"] = take(4); out["score"] = take(1)
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=9200)
    ap.add_argument("--count", type=int, default=0)
    a = ap.parse_args()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("0.0.0.0", a.port))
    s.settimeout(2.0)
    n = 0
    print(f"listening on udp/{a.port} (packet size {SIZE} bytes)")
    while a.count == 0 or n < a.count:
        try:
            b, _ = s.recvfrom(2048)
        except socket.timeout:
            print("SIGNAL LOSS: no telemetry for 2 s - motion systems must wash out to neutral"); continue
        if len(b) < SIZE or b[:4] != b"IDS1": continue
        p = decode(b); n += 1
        flags = [f for bit, f in ((1, "PAUSED"), (2, "ESTOP"), (4, "FINISHED"), (8, "INPUT-FAULT")) if p["status"] & bit]
        print(f"#{p['sequence']:6d} t={p['time']:7.2f}s v={p['speed']*3.6:5.1f}km/h rpm={p['rpm']:5.0f} gear={p['gear']:2d} "
              f"ax={p['accel'][0]:+5.2f} ay={p['accel'][1]:+5.2f} az={p['accel'][2]:+5.2f} score={p['score']:.0f} {' '.join(flags)}")

if __name__ == "__main__":
    main()
