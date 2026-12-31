# SPDX-License-Identifier: Apache-2.0
"""Small fixed-format messages shared by the Deck and its local receiver."""

import hashlib
import ipaddress
import json
import os
import re
import tempfile
import time

from .metrics import valid_summary

PORT = 39761
LIMIT = 32768
BATCH = 4
_NETWORKS = tuple(map(ipaddress.ip_network, ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")))


def lan(address):
    try:
        ip = ipaddress.IPv4Address(address)
        return str(ip) == address and any(ip in network for network in _NETWORKS)
    except (TypeError, ValueError):
        return False


def fingerprint(der):
    return hashlib.sha256(der).hexdigest()


def display_code(pin):
    return "-".join(pin[i:i + 4].upper() for i in range(0, 16, 4))


def key_ok(value):
    return type(value) is str and re.fullmatch("[0-9a-f]{64}", value) is not None


def report_ok(r):
    return (type(r) is dict and r.keys() == {"schema", "id", "version", "data"}
            and type(r["schema"]) is int and r["schema"] in (1, 2, 3, 4, 5)
            and type(r["id"]) is str and re.fullmatch("[a-f0-9]{24}", r["id"]) is not None
            and type(r["version"]) is str and re.fullmatch(r"[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}-deck\.[0-9]{1,5}", r["version"]) is not None
            and valid_summary(r["data"]) and (r["schema"] >= 2) == ("diagnostics" in r["data"])
            and (r["schema"] >= 3) == ("sequence" in r["data"])
            and (r["schema"] >= 4) == ("cadence" in r["data"])
            and (r["schema"] == 5) == ("pacing" in r["data"]))


def legacy_report(report, schema=1):
    """Project a validated report onto the original, strictly checked schema."""
    if report["schema"] <= schema:
        return report
    base = dict(report["data"])
    base.pop("pacing", None)
    if schema == 4:
        return {**report, "schema": 4, "data": base}
    base.pop("cadence", None)
    base.pop("menu_ms", None)
    if schema == 3:
        return {**report, "schema": 3, "data": base}
    base.pop("sequence", None)
    if schema == 2:
        return {**report, "schema": 2, "data": base}
    base.pop("diagnostics", None)
    return {**report, "schema": 1, "data": base}


def encode(value):
    return json.dumps(value, allow_nan=False, separators=(",", ":")).encode("ascii")


def persist(path, value):
    path.parent.mkdir(mode=0o700, exist_ok=True, parents=True)
    fd, temp = tempfile.mkstemp(dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as out:
            out.write(encode(value))
        os.replace(temp, path)
    finally:
        if os.path.exists(temp):
            os.unlink(temp)


def read(path, limit=LIMIT):
    try:
        if path.is_symlink() or not path.is_file():
            return None
        with path.open("rb") as source:
            blob = source.read(limit + 1)
        return json.loads(blob) if len(blob) <= limit else None
    except (OSError, ValueError, RecursionError):
        return None


def send(stream, obj):
    blob = encode(obj)
    if len(blob) > LIMIT:
        raise ValueError("too large")
    stream.sendall(len(blob).to_bytes(4, "big") + blob)


def receive(stream, limit=LIMIT):
    end = time.monotonic() + 4

    def take(size):
        buf = bytearray()
        while len(buf) < size:
            left = end - time.monotonic()
            if left <= 0:
                raise TimeoutError
            stream.settimeout(left)
            chunk = stream.recv(size - len(buf))
            if not chunk:
                raise EOFError
            buf.extend(chunk)
        return buf

    length = int.from_bytes(take(4), "big")
    if not 0 < length <= limit:
        raise ValueError("invalid size")
    value = json.loads(take(length))
    if type(value) is not dict:
        raise ValueError("invalid message")
    return value
