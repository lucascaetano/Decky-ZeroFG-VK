# SPDX-License-Identifier: Apache-2.0
"""Per-game opt-in. Only the paired PC can pull the bounded performance queue."""

import ipaddress
import re
import secrets
import socket
import ssl
import struct
import threading
import time

from .metrics import MAX_SAMPLES, Window
from .transfer import (BATCH, LIMIT, PORT, display_code, encode, fingerprint, key_ok, lan,
                       legacy_report, persist, read, receive, report_ok, send)

MAX_REPORTS = 48
PAIR_SECONDS = 180


def _game(value):
    return type(value) is str and re.fullmatch("[1-9][0-9]{0,9}", value) is not None


def _link():
    """Bind just one physical SteamOS interface, never the wildcard or a VPN."""
    import fcntl

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        for _, name in sorted(socket.if_nameindex(), key=lambda item: item[1]):
            if not name.startswith(("wl", "en", "eth")):
                continue
            try:
                def query(request):
                    buf = struct.pack("256s", name.encode()[:15])
                    return socket.inet_ntoa(fcntl.ioctl(probe.fileno(), request, buf)[20:24])
                addr, mask = query(0x8915), query(0x891b)  # SIOCGIFADDR, SIOCGIFNETMASK
                network = ipaddress.IPv4Network((addr, mask), strict=False)
                if lan(addr) and network.prefixlen >= 8:
                    return addr, network
            except (ValueError, OSError):
                continue
    raise OSError("no LAN address")


class Monitor:
    def __init__(self, directory, version):
        self.path = directory / "local-reports.json"
        self.version = version
        self.lock = threading.RLock()
        self.stop = threading.Event()
        self.wake = threading.Event()
        self.worker = None
        self.deadline = 0
        self.address = self.candidate = self.problem = ""
        self.sent = self.dropped = 0
        self.window = Window()
        self.game = self.stamp = None
        self.pin = self.proof = ""
        self.allowed = set()
        self.queue = []
        state = read(self.path, (MAX_REPORTS + 1) * LIMIT)
        if (isinstance(state, dict) and key_ok(state.get("pin")) and key_ok(state.get("proof"))
                and isinstance(state.get("allowed"), list) and isinstance(state.get("queue"), list)):
            self.pin, self.proof = state["pin"], state["proof"]
            self.allowed = {x for x in state["allowed"] if _game(x)}
            self.queue = [row for row in state["queue"][-MAX_REPORTS:]
                          if type(row) is list and len(row) == 2 and _game(row[0])
                          and row[0] in self.allowed and report_ok(row[1])]
            if self.queue:
                self._start()

    def _save(self):
        persist(self.path, {"pin": self.pin, "proof": self.proof, "allowed": sorted(self.allowed),
                            "queue": self.queue})

    def _start(self):
        if not self.worker or not self.worker.is_alive():
            self.worker = threading.Thread(target=self._serve, daemon=True, name="ZeroFG-LAN")
            self.worker.start()
        self.wake.set()

    def _pairing(self):
        return not self.pin and self.deadline > time.monotonic()

    def info(self, appid):
        with self.lock:
            pairing = self._pairing()
            return {"paired": bool(self.pin), "pairing": pairing,
                    "code": display_code(self.candidate) if pairing and self.candidate else "",
                    "ip": self.address if pairing or self.queue else "",
                    "enabled": appid in self.allowed, "queued": len(self.queue), "sent": self.sent,
                    "dropped": self.dropped, "problem": self.problem,
                    "samples": self.window.count if appid and appid == self.game else 0}

    def change(self, action, appid=None, code=""):
        with self.lock:
            if self.stop.is_set():
                raise ValueError("closed")
            if action == "pair" and not self.pin:
                self.candidate = self.problem = ""
                self.deadline = time.monotonic() + PAIR_SECONDS
                self._start()
            elif action == "cancel" and not self.pin:
                self.candidate = self.problem = ""
                self.deadline = 0
            elif action == "confirm" and self._pairing() and self.candidate and code == display_code(self.candidate):
                self.pin, self.proof = self.candidate, secrets.token_hex(32)
                try:
                    self._save()
                except OSError:
                    self.pin = self.proof = ""
                    raise
                # Give the PC a short opportunity to finish the same pairing.
                self.deadline = time.monotonic() + 40
            elif action == "forget":
                self.path.unlink(missing_ok=True)
                self.queue.clear()
                self.allowed.clear()
                self.pin = self.proof = self.candidate = self.problem = ""
                self.deadline = self.sent = self.dropped = 0
                self._reset()
            elif action in ("enable", "disable") and self.pin and _game(appid):
                previous = self.allowed.copy(), self.queue
                if action == "enable":
                    self.allowed.add(appid)
                else:
                    self.allowed.discard(appid)
                    self.queue = [row for row in self.queue if row[0] != appid]
                try:
                    self._save()
                except OSError:
                    self.allowed, self.queue = previous
                    raise
                if action == "disable" and self.game == appid:
                    self._reset()
            else:
                raise ValueError("invalid report action")
            self.wake.set()

    def _reset(self):
        self.window = Window()
        self.stamp = self.game = None

    def _finish(self):
        if not self.window.count or self.game not in self.allowed:
            self._reset()
            return
        data = self.window.summary()
        schema = next((i for i, key in ((5, "pacing"), (4, "cadence"), (3, "sequence"), (2, "diagnostics"))
                       if key in data), 1)
        item = {"schema": schema, "id": secrets.token_hex(12), "version": self.version, "data": data}
        if not report_ok(item):
            self._reset()
            self.problem = "storage"
            return
        old = self.queue
        self.queue = (old + [[self.game, item]])[-MAX_REPORTS:]
        try:
            self._save()
        except OSError:
            self.queue = old
            self.problem = "storage"
            raise
        self.dropped += int(len(old) == MAX_REPORTS)
        self._reset()
        self._start()

    def sample(self, playing, prefs, upscale, hz, watts, cache):
        with self.lock:
            if self.stop.is_set() or not self.allowed:
                return
            game, status = playing or (None, None)
            if game != self.game or self.window.count >= MAX_SAMPLES:
                self._finish()
            if game not in self.allowed:
                return
            stamp = (cache / ("status-" + game + ".json")).stat().st_mtime_ns
            if self.game == game and self.stamp == stamp:
                return
            if self.window.boundary(status, prefs):
                self._finish()
            self.game, self.stamp = game, stamp
            if self.window.add(status, prefs, upscale, hz, watts) and self.window.count == MAX_SAMPLES:
                self._finish()
                self.game, self.stamp = game, stamp

    def _wanted(self):
        return bool(self.queue) or time.monotonic() < self.deadline

    def _serve(self):
        # The PC initiates TCP and presents its TLS certificate. SteamOS never
        # has to generate keys or run OpenSSL as a subprocess.
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE  # full certificate pin checked before any response
        while not self.stop.is_set():
            self.wake.clear()
            with self.lock:
                wanted = self._wanted()
                self.address = ""
            if not wanted:
                self.wake.wait()
                continue
            try:
                addr, network = _link()
                with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
                    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    listener.bind((addr, PORT))
                    listener.listen(2)
                    listener.settimeout(1)
                    with self.lock:
                        self.address = addr
                        if self.problem == "lan":
                            self.problem = ""
                    check = time.monotonic() + 15
                    while not self.stop.is_set() and self._wanted():
                        if time.monotonic() >= check:
                            if _link() != (addr, network):
                                break
                            check = time.monotonic() + 15
                        try:
                            conn, (remote, _) = listener.accept()
                        except socket.timeout:
                            continue
                        with conn:
                            if not lan(remote) or ipaddress.IPv4Address(remote) not in network:
                                continue
                            try:
                                conn.settimeout(4)
                                with ctx.wrap_socket(conn) as stream:
                                    self._talk(stream)
                            except (OSError, EOFError, ValueError, RecursionError):
                                pass
                        self.stop.wait(0.25)
            except (OSError, ImportError):
                with self.lock:
                    self.problem = "lan"
                self.wake.wait(10)

    def _talk(self, stream):
        pin = fingerprint(stream.getpeercert(binary_form=True))
        with self.lock:
            if self.stop.is_set() or (pin != self.pin and not self._pairing()):
                return
        request = receive(stream, 128)
        with self.lock:
            if self.stop.is_set():
                return
            if request == {"op": "pair"} and self._pairing():
                if not self.candidate:
                    self.candidate = pin
                send(stream, {"status": "pending" if self.candidate == pin else "busy"})
                return
            if pin != self.pin:
                return
            if request == {"op": "pair"} and time.monotonic() < self.deadline:
                send(stream, {"proof": self.proof})
                return
            if request not in ({"op": "pull"}, {"op": "pull2"}, {"op": "pull3"}, {"op": "pull4"}, {"op": "pull5"}):
                return
            batch = [report for game, report in self.queue[:BATCH] if game in self.allowed and report_ok(report)]
            if request["op"] != "pull5":
                schema = {"pull": 1, "pull2": 2, "pull3": 3, "pull4": 4}[request["op"]]
                batch = [legacy_report(item, schema) for item in batch]
            # Preserve the original wire limit even for six populated FPS bands.
            while len(batch) > 1 and len(encode({"proof": self.proof, "items": batch})) > LIMIT:
                batch.pop()
            # All fields are bounded. Never forward the local envelope or a raw status.
            stream.settimeout(1)
            send(stream, {"proof": self.proof, "items": batch})
        ack = receive(stream, 512)
        ids = [item["id"] for item in batch]
        if not ids or ack != {"saved": ids}:
            return
        with self.lock:
            if pin == self.pin and not self.stop.is_set():
                old = self.queue
                self.queue = [row for row in old if row[1]["id"] not in ids]
                try:
                    self._save()
                except OSError:
                    self.queue = old
                    self.problem = "storage"
                    raise
                self.sent += len(old) - len(self.queue)

    def close(self, forget=False):
        with self.lock:
            try:
                if forget:
                    self.path.unlink(missing_ok=True)
                    self.allowed.clear()
                    self.queue.clear()
                    self._reset()
                    self.pin = self.proof = ""
                elif not self.stop.is_set():
                    self._finish()
            finally:
                self.stop.set()
                self.wake.set()
        if self.worker:
            self.worker.join(timeout=2)
