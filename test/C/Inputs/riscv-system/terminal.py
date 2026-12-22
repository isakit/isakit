# Runs a program that does not end on a pseudoterminal, and checks that each way
# to end the simulator restores the mode of the terminal, and that a run in the
# background leaves the terminal alone.
#
# Usage: terminal.py SIMULATOR PROGRAM

import fcntl
import os
import pty
import signal
import subprocess
import sys
import termios
import time


def start(command, terminal):
    def control():
        os.setsid()
        fcntl.ioctl(0, termios.TIOCSCTTY, 0)

    return subprocess.Popen(
        command, stdin=terminal, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, preexec_fn=control)


def is_raw(terminal):
    return not termios.tcgetattr(terminal)[3] & termios.ICANON


def run(name, end):
    controller, terminal = pty.openpty()
    before = termios.tcgetattr(terminal)
    process = start(sys.argv[1:], terminal)
    limit = time.monotonic() + 20
    while not is_raw(terminal) and time.monotonic() < limit:
        time.sleep(0.01)
    raw = is_raw(terminal)
    end(process, controller)
    status = process.wait(timeout=20)
    print(name, "raw", raw, "status", status, "restored",
          termios.tcgetattr(terminal) == before)


run("escape", lambda process, controller: os.write(controller, b"ab\x01x"))
for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
    run(number.name, lambda process, controller: process.send_signal(number))

controller, terminal = pty.openpty()
process = start(
    ["sh", "-c", 'set -m; "$0" -n 1000 "$1" & wait $!; echo status $?',
     *sys.argv[1:]], terminal)
print("background", process.communicate(timeout=20)[0].decode().split("\n")[-2])
