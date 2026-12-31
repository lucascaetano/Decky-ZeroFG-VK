# SPDX-License-Identifier: Apache-2.0
"""Windows local collector. Connects out to one approved LAN address. No cloud."""

import argparse
import os
from pathlib import Path
import re
import secrets
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent
if __package__:
    from .analysis import analyze
else:
    sys.path.insert(0, str(ROOT))
    if (ROOT.parent / "py_modules").is_dir():
        sys.path.append(str(ROOT.parent / "py_modules"))
    from analysis import analyze
from zerofg_vk.transfer import (BATCH, PORT, display_code, fingerprint, key_ok, lan,
                                legacy_report, persist, read, receive, report_ok, send)

INTERVAL = 45
MAX_FILES = 1000
DAYS = 30


def identity(home):
    cert, key = home / "pc.pem", home / "pc.key"
    if not cert.exists() and not key.exists():
        exe = shutil.which("openssl")
        if os.name == "nt":
            git = Path(os.environ["ProgramFiles"]) / "Git" / "usr" / "bin" / "openssl.exe"
            if git.is_file():
                exe = str(git)
        if not exe:
            raise OSError("Instale o OpenSSL ou o Git para Windows.")
        with tempfile.TemporaryDirectory(dir=home) as folder:
            pem, private = Path(folder) / cert.name, Path(folder) / key.name
            subprocess.run([exe, "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                            "-nodes", "-days", "3650", "-subj", "/CN=ZeroFG Local", "-keyout", str(private),
                            "-out", str(pem)], check=True, stdin=subprocess.DEVNULL, timeout=20,
                           capture_output=True, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            private.chmod(0o600)
            os.replace(private, key)
            os.replace(pem, cert)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(cert, key)
    return ctx, display_code(fingerprint(ssl.PEM_cert_to_DER_cert(cert.read_text(encoding="ascii"))))


def exchange(context, address, op, save=None):
    if not lan(address):
        raise ValueError("IP fora da rede local")
    # The TCP connection is outbound. Present the PC's certificate even though
    # the Deck accepted TCP. Only the PC holding this private key can receive data.
    with socket.create_connection((address, PORT), timeout=4) as raw:
        with context.wrap_socket(raw, server_side=True) as stream:
            send(stream, {"op": op})
            response = receive(stream)
            if save is not None:
                ids = save(response)
                send(stream, {"saved": ids})
                return len(ids)
            return response


def accept(home, proof, message):
    if (type(message) is not dict or message.keys() != {"proof", "items"} or not key_ok(proof)
            or not key_ok(message["proof"]) or not secrets.compare_digest(proof, message["proof"])):
        raise ValueError("Vínculo incorreto")
    items = message["items"]
    if type(items) is not list or len(items) > BATCH or not all(report_ok(item) for item in items):
        raise ValueError("Formato inválido")
    ids = []
    for item in items:
        dest = home / "relatorios" / (item["id"] + ".json")
        if dest.exists():
            saved = read(dest)
            # Lost acknowledgement during the receiver upgrade. Only enrich
            # an existing older projection when every shared field agrees.
            if (report_ok(saved) and saved["schema"] < item["schema"]
                    and saved == legacy_report(item, saved["schema"])):
                persist(dest, item)
            elif saved != item:
                raise ValueError("Relatório em conflito")
        else:
            persist(dest, item)
        ids.append(item["id"])
    return ids


def summarize(home):
    reports = []
    folder = home / "relatorios"
    cutoff = time.time() - DAYS * 86400
    files = [p for p in folder.glob("*.json") if re.fullmatch("[a-f0-9]{24}", p.stem)
             and p.is_file() and not p.is_symlink()]
    for path in sorted(files, key=lambda p: p.stat().st_mtime, reverse=True):
        data = read(path)
        if report_ok(data) and data["id"] == path.stem:
            if len(reports) >= MAX_FILES or path.stat().st_mtime < cutoff:
                path.unlink()
            else:
                reports.append(data)
    result = analyze(reports)
    persist(home / "resumo.json", result)
    return result


def pair(home):
    ctx, code = identity(home)
    print("No Deck, abra ZeroFG > Avançado > Parear PC.")
    print("Use apenas sua rede de confiança. O PC e o Deck devem estar na mesma rede.")
    address = input("IP exibido pelo Deck: ").strip()
    if not lan(address):
        raise ValueError("Informe o endereço IPv4 local do Deck.")
    print("\nConfirme no Deck somente se o código for igual a", code)
    print("Aguardando a confirmação por até 3 minutos. Ctrl+C para cancelar.")
    until = time.monotonic() + 180
    while time.monotonic() < until:
        try:
            reply = exchange(ctx, address, "pair")
            if reply.get("status") == "busy":
                raise RuntimeError("Outro PC pediu acesso. Cancele no Deck e tente novamente.")
            if key_ok(reply.get("proof")):
                persist(home / "deck.json", {"ip": address, "proof": reply["proof"]})
                print("\nPareado. No Deck, abra o jogo e ative 'Relatórios deste jogo'.")
                print("Resultados em", home / "resumo.json")
                return
        except (OSError, EOFError, ValueError, RecursionError):
            pass
        time.sleep(2)
    raise TimeoutError("Verifique o IP e se sua rede permite a comunicação entre os aparelhos.")


def pull(home, context, config):
    proof = config.get("proof")
    if not key_ok(proof) or not lan(config.get("ip")):
        raise ValueError("Pareamento ausente")
    def save(msg):
        return accept(home, proof, msg)

    for operation in ("pull5", "pull4", "pull3", "pull2", "pull"):
        try:
            return exchange(context, config["ip"], operation, save)
        except EOFError:
            # Older servers close on an unknown operation. Never downgrade
            # authentication or retry on a validation failure.
            if operation == "pull":
                raise


def watch(home):
    # A second launch must not poll the same Deck or process the same files twice.
    with (home / "receptor.lock").open("a+b") as lock:
        if os.name == "nt":
            import msvcrt
            lock.seek(0)
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError:
                return
        context = None
        revision = None
        cleanup = 0
        while not (home / "parar").exists():
            delay = INTERVAL
            try:
                if time.monotonic() >= cleanup:
                    if (home / "relatorios").exists():
                        summarize(home)
                    cleanup = time.monotonic() + 86400
                config = read(home / "deck.json")
                if isinstance(config, dict):
                    if config != revision:
                        context, _ = identity(home)
                        revision = config
                    n = pull(home, context, config)
                    if n:
                        summarize(home)
                        # A size-limited batch may contain fewer than BATCH reports.
                        delay = 3
            except (OSError, ValueError, RecursionError, EOFError, subprocess.SubprocessError):
                # A sleeping or disconnected Deck is normal. Keep no log of device activity.
                pass
            time.sleep(delay)


def main():
    args = argparse.ArgumentParser()
    args.add_argument("action", choices=["pair", "watch", "summary"])
    args.add_argument("--home", type=Path, default=ROOT / "dados")
    opt = args.parse_args()
    home = opt.home.resolve()
    home.mkdir(mode=0o700, parents=True, exist_ok=True)
    if opt.action == "pair":
        pair(home)
    elif opt.action == "watch":
        watch(home)
    else:
        data = summarize(home)
        print(data["reports"], "relatórios,", data["samples"], "amostras.")
        print(home / "resumo.json")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, EOFError, subprocess.SubprocessError) as error:
        print("ZeroFG:", error, file=sys.stderr)
        sys.exit(1)
    finally:
        if os.name == "nt" and "pair" in sys.argv and sys.stdin and sys.stdin.isatty():
            try:
                input("Enter para fechar.")
            except (EOFError, KeyboardInterrupt):
                pass
