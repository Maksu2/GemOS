#!/usr/bin/env python3
"""Drive Terminal through QEMU and check actual GemFS files after shutdown."""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import os
import shlex
import shutil
import threading
import time

import smoke
from test_usb_files import options

BODY = bytes(range(256)) * 31 + b"GemOS HTTP smoke\n"


class Server(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/stall":
            self.server.stalled.set()
            self.server.closed.wait(20)
            return
        body = BODY if self.path == "/sample" else b"replacement"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body) + (1 if self.path == "/short" else 0)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


def require(condition, message):
    if not condition:
        raise smoke.SmokeError(message)
    print("PASS ", message, flush=True)


def scenario(args, root, qemu, name, network, port, server):
    # Keep the regular boot, PS/2, rendering and serial harness unchanged.
    wrapper = root / "qemu-network"
    wrapper.write_text("#!/bin/sh\nexec " + shlex.join([qemu, *network]) + ' "$@"\n')
    wrapper.chmod(0o700)
    os.environ["QEMU"] = str(wrapper)
    run = smoke.Smoke(options(str(root / name), args.image, 32))
    run.prepare_disks()
    run.start_qemu()

    def enter(command):
        since = len(run.log_text())
        run.type_text(command)
        run.monitor.cmd("sendkey ret")
        return since

    def wait(since, message, timeout=12):
        require(run.wait_for(lambda log: message in log[since:], timeout), message)

    def require_absent(path):
        result = smoke.mkgemfs("cat", run.disks["data"], path)
        require(result.returncode != 0, f"{path} was not created")

    try:
        require(run.boot() and run.desktop(), f"{name} reaches the desktop")
        run.open_hosted_app(*smoke.APPS[0][:3])
        url = f"http://10.0.2.2:{port}"
        if name == "online":
            wait(enter(f"net get {url}/sample"), "[NET] download saved", 20)
            wait(enter(f"net get {url}/another"), "Output file already exists", 20)
            wait(enter(f"net get {url}/short /Home/short.bin"),
                 "Unsupported or incomplete HTTP response", 20)
            before = time.monotonic()
            since = enter(f"net get {url}/stall /Home/timeout.bin")
            require(server.stalled.wait(10), "HTTP server received the stalled request")
            run.open_about()
            wait(since, "HTTP download timed out", 12)
            require(time.monotonic() - before < 19, "HTTP timeout stayed bounded")
        else:
            before = time.monotonic()
            since = enter(f"net get {url}/sample")
            expected = ("No supported network adapter" if name == "no-card"
                        else "No IPv4 address from DHCP")
            run.open_about()
            wait(since, expected)
            require(time.monotonic() - before < 14, f"{name} stayed bounded")
        run.scan_log()
        run.shutdown()
    finally:
        run.stop_qemu()
    if name == "online":
        data = smoke.mkgemfs("cat", run.disks["data"], "/Home/download.bin")
        require(data.returncode == 0 and data.stdout == BODY, "download matches the server byte for byte")
        require_absent("/Home/timeout.bin")
        require_absent("/Home/short.bin")
    else:
        require_absent("/Home/download.bin")
    require(run.check_gemfs("after the network test") and all(row[0] for row in run.results),
            f"{name} passed the shutdown and filesystem checks")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", default="build/gemos.img")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    root = Path(args.out).resolve()
    root.mkdir(parents=True, exist_ok=True)
    qemu = shutil.which(os.environ.get("QEMU", "qemu-system-i386"))
    if not qemu:
        raise smoke.SmokeError("QEMU not found")
    smoke.set_resolution(800, 600)
    with ThreadingHTTPServer(("127.0.0.1", 0), Server) as server:
        server.stalled = threading.Event()
        server.closed = threading.Event()
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        port = server.server_address[1]
        try:
            for name, flags in (
                ("online", ["-nic", "user,model=rtl8139"]),
                ("no-card", ["-nic", "none"]),
                ("no-dhcp", ["-netdev", "hubport,id=offline,hubid=0",
                             "-device", "rtl8139,netdev=offline"]),
            ):
                scenario(args, root, qemu, name, flags, port, server)
        finally:
            server.closed.set()
            server.shutdown()
    print("NETWORK: PASS")


if __name__ == "__main__":
    main()
