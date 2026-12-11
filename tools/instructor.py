#!/usr/bin/env python3
"""IDS instructor console: send commands to a driver station over UDP and print replies.

Usage:
  python3 tools/instructor.py [--host 127.0.0.1] [--port 9100] [command ...]
With no command, starts an interactive prompt. Commands (see docs/INTERFACES.md):
  status | pause | resume | estop | reset | report
  fault brake_fade 0.4 | fault engine_stall | fault puncture 0 | fault assist_loss | fault abs_failure
  fault oil_warning | fault overheat | clear_faults | wet on|off | payload 2000
  penalty 5 missed mirror check | critical mounted kerb | note free text
Instructor-station commands (no effect on the simulation):
  info | lessons | load <lesson id> | trainee <service no> [name] | trainee -
  log <from index> | fetch_recording <offset> | subscribe <udp port> | unsubscribe <udp port>
For the graphical instructor station use ids_instructor (docs/INSTRUCTOR.md).
"""
import argparse, json, socket, sys

def send(sock, addr, cmd):
    sock.sendto(cmd.encode(), addr)
    try:
        data, _ = sock.recvfrom(65535)
        try:
            print(json.dumps(json.loads(data), indent=2))
        except ValueError:
            print(data.decode(errors="replace"))
    except socket.timeout:
        print("(no reply - is the station running with --instructor-port?)")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=9100)
    ap.add_argument("command", nargs="*")
    a = ap.parse_args()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.0)
    addr = (a.host, a.port)
    if a.command:
        send(s, addr, " ".join(a.command)); return
    print("IDS instructor console - type 'help' or a command, Ctrl+D to quit")
    for line in sys.stdin:
        line = line.strip()
        if not line: continue
        if line == "help": print(__doc__); continue
        send(s, addr, line)

if __name__ == "__main__":
    main()
