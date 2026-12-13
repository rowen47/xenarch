"""Pinned QEMU Linux-user reference over a private Unix-domain GDB socket."""

from contextlib import chdir, contextmanager
import hashlib
import re
import socket
import struct
import subprocess
import tempfile
import time

REFERENCE_SHA256 = "47b25c13fbfa35feae27b2b24fa19500511d05ae5ce05fcba6a67c0242da48b1"
REFERENCE_VERSION = "8.2.2 (Debian 1:8.2.2+ds-0ubuntu1.20)"
CPU = "rv64,c=false"
AARCH64_SHA256 = "ea6fe6e5b3acfa6569d90f45cf790520dafdedb02e70fcd273aec6b4cdce04c0"
AARCH64_CPU = "cortex-a57"


class ConnectionClosed(RuntimeError):
    pass


def exception_dump(stderr):
    match = re.search(rb"qemu: unhandled CPU exception (\d+) - aborting", stderr)
    pc = re.search(rb"^ pc +([0-9a-f]{16})$", stderr, re.M)
    registers = re.findall(rb"\bx(\d+)/\w+ +([0-9a-f]{16})", stderr)
    if not match or not pc or [int(index) for index, _ in registers] != list(range(32)):
        return None, None
    stop = {"kind": "exception", "code": int(match[1])}
    state = {"pc": int(pc[1], 16), "registers": [int(value, 16) for _, value in registers]}
    return stop, state


class Rsp:
    def __init__(self, connection):
        self.connection = connection
        self.stream = connection.makefile("rb")

    def read(self, size):
        data = self.stream.read(size)
        if len(data) != size:
            raise ConnectionClosed("QEMU GDB connection closed")
        return data

    def packet(self, command):
        payload = command.encode("ascii")
        self.connection.sendall(b"$" + payload + b"#" + f"{sum(payload) & 255:02x}".encode())
        if self.read(2) != b"+$":
            raise RuntimeError(f"unexpected QEMU GDB acknowledgement for {command}")
        response = bytearray()
        while (byte := self.read(1)) != b"#":
            response.extend(byte)
            if len(response) > 8192:
                raise RuntimeError("oversized QEMU GDB response")
        if (sum(response) & 255) != int(self.read(2), 16):
            raise RuntimeError("corrupt QEMU GDB response")
        self.connection.sendall(b"+")
        return response.decode("ascii")

    def state(self, address, size, aarch64=False):
        raw = bytes.fromhex(self.packet("g"))
        # QEMU reports x0..x31 followed by PC before extension registers.
        registers_and_pc = struct.unpack_from("<33Q", raw)
        memory = self.packet(f"m{address:x},{size:x}")
        if len(bytes.fromhex(memory)) != size:
            raise RuntimeError("unexpected QEMU memory snapshot length")
        state = {"pc": registers_and_pc[-1], "registers": list(registers_and_pc[:-1]), "memory": memory}
        if aarch64:
            state["nzcv"] = struct.unpack_from("<I", raw, 33 * 8)[0] >> 28
        return state

    def resume(self, command):
        response = self.packet(command)
        if response[0] not in "STWX":
            raise RuntimeError(f"unrecognized QEMU stop reply: {response}")
        return {"kind": response[0], "code": int(response[1:3], 16)}

    def step(self):
        return self.resume("s")

    def continue_to(self, address):
        location = f"0,{address:x},4"
        if self.packet(f"Z{location}") != "OK":
            raise RuntimeError("QEMU refused the temporary syscall-return breakpoint")
        result = self.resume("c")
        if self.packet(f"z{location}") != "OK":
            raise RuntimeError("QEMU could not remove the syscall-return breakpoint")
        return result



def verify_reference(path, expected=REFERENCE_SHA256):
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != expected:
        raise RuntimeError(f"QEMU digest {digest} does not match the pinned {REFERENCE_VERSION} binary")


@contextmanager
def reference(qemu, fixture, directory, cpu=CPU):
    # Relative bind/connect paths keep this working in long checkout paths.
    with tempfile.TemporaryDirectory(dir=directory, prefix=".qemu-") as work, subprocess.Popen(
        [qemu, "-cpu", cpu, "-g", "gdb.sock", fixture], cwd=work,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={"LC_ALL": "C"},
    ) as process:
        try:
            with socket.socket(socket.AF_UNIX) as client:
                client.settimeout(3)
                end = time.monotonic() + 3
                with chdir(work):
                    while True:
                        try:
                            client.connect("gdb.sock")
                            break
                        except (FileNotFoundError, ConnectionRefusedError):
                            if process.poll() is not None:
                                raise RuntimeError(f"QEMU startup failed: {process.communicate()}")
                            if time.monotonic() >= end:
                                raise TimeoutError("QEMU did not open its Unix GDB socket")
                            time.sleep(0.01)
                rsp = Rsp(client)
                with rsp.stream:
                    initial = rsp.packet("?")
                    if not initial.startswith(("S05", "T05")):
                        raise RuntimeError(f"unexpected initial QEMU stop: {initial}")
                    yield rsp, process
        finally:
            if process.poll() is None:
                process.kill()
            process.communicate(timeout=3)
