#!/usr/bin/env python3
"""A server-loop exception must be contained and reported, not terminate the process."""
import os
import pathlib
import socket
import subprocess
import sys
import tempfile
import time


def run(binary):
    channel, child = socket.socketpair()
    with tempfile.TemporaryDirectory(prefix="ludashi-server-thread-") as directory:
        logpath = pathlib.Path(directory) / "server.log"
        with logpath.open("w+") as log:
            env = dict(os.environ, LUDASHI_HOST_THROW_SERVER_LOOP="1")
            process = subprocess.Popen([binary, str(child.fileno())],
                pass_fds=[child.fileno()], stdout=subprocess.PIPE, stderr=log,
                text=True, env=env)
            child.close()
            try:
                assert process.stdout.readline().strip() == "ready"
                deadline = time.monotonic() + 3
                marker = "DisplayRuntime server worker stopped: Simulated DisplayRuntime server-loop failure"
                while marker not in logpath.read_text() and time.monotonic() < deadline:
                    assert process.poll() is None, logpath.read_text()
                    time.sleep(.005)
                output = logpath.read_text()
                assert marker in output, output
                assert process.poll() is None, "server worker exception terminated the process"
                print("PASS: server-loop exception was recorded; host process remained alive")
            finally:
                process.terminate()
                try:
                    process.wait(10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                    raise
                channel.close()
                log.seek(0)
                output = log.read()
                assert process.returncode == 0, output
                assert "ERROR: AddressSanitizer" not in output, output
                assert "runtime error:" not in output, output


if __name__ == "__main__":
    run(sys.argv[1])
