#!/usr/bin/env python3
"""A Worker exception after GPU submit must stop/join retirement and drain before releasing frames."""
import os
import pathlib
import socket
import struct
import subprocess
import sys
import tempfile
import time
from test_wire import Client


def run(binary):
    channel, child = socket.socketpair()
    with tempfile.TemporaryDirectory(prefix="ludashi-worker-shutdown-") as directory:
        logpath = pathlib.Path(directory) / "server.log"
        with logpath.open("w+") as log:
            env = dict(os.environ, WINLATOR_X11="1",
                       LUDASHI_HOST_FENCE_DELAY_MS="600",
                       LUDASHI_HOST_TRACE_SCENE="1",
                       LUDASHI_HOST_TRACE_SHUTDOWN="1",
                       LUDASHI_HOST_THROW_READY_AFTER_SUBMIT="1",
                       LUDASHI_HOST_THROW_PREPARE_AFTER_SUBMIT="1")
            process = subprocess.Popen([binary, str(child.fileno())],
                pass_fds=[child.fileno()], stdout=subprocess.PIPE, stderr=log,
                text=True, env=env)
            child.close()
            client = None
            try:
                assert process.stdout.readline().strip() == "ready"
                client = Client(channel)
                win, pixmap = client.base | 1, client.base | 2
                client.send(1, payload=struct.pack("<IIhhHHHHII", win, client.root,
                    0, 0, 64, 64, 0, 1, 0, 0))
                client.send(8, payload=struct.pack("<I", win))
                client.send(53, 24, struct.pack("<IIHH", pixmap, win, 64, 64))
                present = client.extension("Present")
                client.send(present, 3, struct.pack("<III", client.base | 3, win, 6))
                client.barrier()

                def submit(serial):
                    client.send(present, 1, struct.pack("<IIIIIhhIIIIIQQQ", win,
                        pixmap, serial, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0))
                    for kind in (2, 1):
                        event = client.packet()
                        assert event[0] == 35, event.hex()
                        assert struct.unpack_from("<H", event, 8)[0] == kind, event.hex()
                        assert struct.unpack_from("<I", event, 20)[0] == serial, event.hex()

                def wait_for(marker, timeout=4):
                    deadline = time.monotonic() + timeout
                    while marker not in logpath.read_text() and time.monotonic() < deadline:
                        assert process.poll() is None, logpath.read_text()
                        time.sleep(.005)
                    output = logpath.read_text()
                    assert marker in output, output
                    return output

                submit(1)
                wait_for("HostScene serial=1 ")
                failure_time = time.monotonic()
                # A second scene wakes the Worker. ReadyToDraw observes the
                # first still-pending GPU frame and injects a one-shot exception.
                submit(2)
                output = wait_for("HostRenderer destroyed drained=1 pending=0")
                elapsed = time.monotonic() - failure_time
                assert elapsed >= .35, f"shutdown did not wait for the 600 ms GPU fence: {elapsed:.3f}s"
                assert "Simulated ReadyToDraw failure after GPU submission" in output, output
                assert "Native GPU shutdown surface preparation failed: Simulated surface preparation failure with GPU frame pending" in output, output
                assert process.poll() is None, "Worker exception terminated the host server"
                # The protocol server is independent of the compositor Worker.
                client.barrier()
                assert process.poll() is None, "server stopped responding after Worker shutdown"
                client.close()
                client = None
                print(f"PASS: Worker exception contained; retirement joined; pending GPU frame drained before renderer destruction ({elapsed:.3f}s); X11 server remained responsive")
            finally:
                if client:
                    client.close()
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
