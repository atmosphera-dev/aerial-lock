#!/usr/bin/env python3
"""Bounded loopback TLS stress for the production HttpOperation.

Run only in the assigned VM with TMPDIR on its disk-backed workspace.
The probe rewrites DNS/TCP routing, not hostname or chain verification.
"""
import argparse
import contextlib
import http.server
import json
import os
from pathlib import Path
import ssl
import subprocess
import tempfile
import threading
import unittest


def response_for(path, authorization):
    if path == "/redirect":
        return 302, {"Location": "/clip"}, b""
    if path == "/auth" and not authorization:
        return 401, {"WWW-Authenticate": 'Digest realm="fixture", nonce="fixture", qop="auth", algorithm=MD5'}, b""
    return 200, {}, b"v" * 4096


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        status, headers, body = response_for(self.path, self.headers.get("Authorization"))
        self.send_response(status)
        for key, value in headers.items():
            self.send_header(key, value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *unused):
        pass


def certificate(root, name, issuer=None):
    key, csr, cert = (root / (name + suffix) for suffix in (".key", ".csr", ".pem"))
    subprocess.run(["openssl", "req", "-new", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=" + name,
                    "-keyout", str(key), "-out", str(csr)], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    args = ["openssl", "x509", "-req", "-in", str(csr), "-days", "2", "-out", str(cert),
            "-extfile", str(root / ("root.ext" if issuer is None else "leaf.ext"))]
    args += (["-signkey", str(key)] if issuer is None else
             ["-CA", str(root / (issuer + ".pem")), "-CAkey", str(root / (issuer + ".key")), "-set_serial", "7"])
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return cert, key


@contextlib.contextmanager
def fixture(root):
    (root / "root.ext").write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n")
    (root / "leaf.ext").write_text("basicConstraints=critical,CA:FALSE\nsubjectAltName=DNS:sylvan.apple.com,DNS:custom.test\nextendedKeyUsage=serverAuth\n")
    servers, threads = [], []
    config = {}
    try:
        for lane in ("normal", "fallback"):
            ca, _ = certificate(root, lane + "-root")
            pair = certificate(root, lane, lane + "-root")
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(*map(str, pair))
            server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            server.socket = context.wrap_socket(server.socket, server_side=True)
            thread = threading.Thread(target=server.serve_forever)
            servers.append(server)
            threads.append(thread)
            thread.start()
            config[lane + "Root"], config[lane + "Port"] = str(ca), server.server_port
        path = root / "fixture.json"
        path.write_text(json.dumps(config))
        yield path
    finally:
        for server in servers:
            server.shutdown()
            server.server_close()
        for thread in threads:
            thread.join()


def probe_command(binary, config, rounds, concurrency, seconds):
    return [str(binary), "--stress", str(config), str(rounds), str(concurrency), str(seconds)]


def run_probe(binary, config, rounds, concurrency, seconds, log):
    with log.open("w") as output:
        try:
            result = subprocess.run(probe_command(binary, config, rounds, concurrency, seconds),
                                    stdout=output, stderr=subprocess.STDOUT,
                                    timeout=seconds + 60 if seconds else 60, check=False)
            return result.returncode
        except subprocess.TimeoutExpired:
            output.write("\nTLS_WATCHDOG incomplete sample\n")
            return 124


def run(args):
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="december-tls-", dir=os.environ["TMPDIR"]) as directory:
        with fixture(Path(directory)) as config:
            for repeat in range(args.repeats):
                # Each process alternates serial and concurrent batches and
                # retires all operations/transports after every batch.
                log = args.output / f"sample-{repeat:03d}.log"
                rc = run_probe(args.binary, config, args.rounds, args.concurrency, args.seconds, log)
                print(f"TLS_SAMPLE repeat={repeat} rc={rc} log={log.name}", flush=True)
                if rc:
                    return rc
    return 0


class DriverTest(unittest.TestCase):
    def test_probe_command(self):
        self.assertEqual(probe_command(Path("probe with spaces"), Path("fixture"), 10, 8, 1800),
                         ["probe with spaces", "--stress", "fixture", "10", "8", "1800"])

    def test_responses(self):
        self.assertEqual(response_for("/redirect", None), (302, {"Location": "/clip"}, b""))
        status, headers, body = response_for("/auth", None)
        self.assertEqual((status, body), (401, b""))
        self.assertIn("algorithm=MD5", headers["WWW-Authenticate"])
        self.assertEqual(response_for("/auth", "Digest fixture"), (200, {}, b"v" * 4096))
        self.assertEqual(response_for("/clip", None), (200, {}, b"v" * 4096))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--binary", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--rounds", type=int, default=1000)
    parser.add_argument("--concurrency", type=int, default=8)
    parser.add_argument("--repeats", type=int, default=1)
    parser.add_argument("--seconds", type=int, default=0,
                        help="per-process investigation duration; 0 uses rounds, never a speed assertion")
    args = parser.parse_args()
    if args.self_test:
        return not unittest.TextTestRunner().run(unittest.defaultTestLoader.loadTestsFromTestCase(DriverTest)).wasSuccessful()
    if not args.binary or not args.output or min(args.rounds, args.concurrency, args.repeats) <= 0 or args.seconds < 0:
        parser.error("binary, output and positive run bounds required")
    return run(args)


if __name__ == "__main__":
    raise SystemExit(main())
