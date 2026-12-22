"""Speaks the adb host protocol the way an app's adb client does, to check its bytes against a live daemon
without starting adb.exe: host:devices, then host:transport:<serial> +
shell:<command> on each device. Harmless by default (shell:echo).

    python tools/shutdown-crash/adb_socket_probe.py [command]
"""
import socket
import sys


def connect():
    s = socket.create_connection(("127.0.0.1", 5037), timeout=3)
    return s


def read_exact(s, n):
    data = b""
    while len(data) < n:
        chunk = s.recv(n - len(data))
        if not chunk:
            raise RuntimeError("closed early")
        data += chunk
    return data


def request(s, payload):
    body = payload.encode()
    s.sendall(b"%04x" % len(body) + body)
    status = read_exact(s, 4)
    if status == b"OKAY":
        return
    if status == b"FAIL":
        n = int(read_exact(s, 4), 16)
        raise RuntimeError("FAIL: " + read_exact(s, n).decode(errors="replace"))
    raise RuntimeError("unexpected %r" % status)


def devices():
    with connect() as s:
        request(s, "host:devices")
        n = int(read_exact(s, 4), 16)
        listing = read_exact(s, n).decode()
    rows = [l.split("\t") for l in listing.splitlines() if "\t" in l]
    return [serial for serial, state in rows if state == "device"], listing


def shell(serial, command):
    with connect() as s:
        request(s, "host:transport:" + serial)
        request(s, "shell:" + command)
        out = b""
        while True:
            chunk = s.recv(512)
            if not chunk:
                return out.decode(errors="replace")
            out += chunk


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 else "echo probe-ok"
    serials, listing = devices()
    print("host:devices ->", repr(listing))
    for serial in serials:
        print(serial, "shell:%s ->" % command, repr(shell(serial, command)))
