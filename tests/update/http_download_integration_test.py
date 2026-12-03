# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

import hashlib
import json
import os
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

FIXTURE = sys.argv[1]
OPENSSL = sys.argv[2]
HOST = "download.test"
DATA = bytes((i * 31 + 7) % 251 for i in range(300 * 1024))
DIGEST = hashlib.sha256(DATA).hexdigest()
LOG = []
STATE = {}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *args):
        pass

    def send_full(self, etag='"v1"', cut=None):
        body = DATA if cut is None else DATA[:cut]
        self.send_response(200)
        self.send_header("Content-Length", str(len(DATA)))
        if etag:
            self.send_header("ETag", etag)
        self.end_headers()
        try:
            self.wfile.write(body)
            self.wfile.flush()
        except OSError:
            pass

    def send_range(self, etag='"v1"', content_range=None):
        spec = self.headers.get("Range", "")
        start = int(spec.split("=")[1].split("-")[0])
        body = DATA[start:]
        self.send_response(206)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Content-Range", content_range or "bytes %d-%d/%d" % (start, len(DATA) - 1, len(DATA)))
        if etag:
            self.send_header("ETag", etag)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path
        LOG.append((path, self.headers.get("Range"), self.headers.get("If-Range")))
        ranged = self.headers.get("Range") is not None
        if path == "/plain":
            self.send_full()
        elif path in ("/resume", "/redirect-target"):
            self.send_range() if ranged else self.send_full()
        elif path == "/ignore-range":
            self.send_full()
        elif path == "/etag-change":
            self.send_range(etag='"v2"') if ranged else self.send_full(etag='"v2"')
        elif path == "/bad-range":
            if ranged:
                self.send_range(content_range="bytes 0-%d/%d" % (len(DATA) - 1, len(DATA)))
            else:
                self.send_full()
        elif path == "/range-416":
            if ranged:
                self.send_response(416)
                self.send_header("Content-Length", "0")
                self.end_headers()
            else:
                self.send_full()
        elif path == "/flaky":
            if STATE.get("flaky") is None:
                STATE["flaky"] = True
                self.send_full(cut=100 * 1024)
            else:
                self.send_range() if ranged else self.send_full()
        elif path == "/flaky-weak":
            if STATE.get("weak") is None:
                STATE["weak"] = True
                self.send_full(etag='W/"w"', cut=100 * 1024)
            else:
                self.send_full(etag='W/"w"')
        elif path == "/unavailable":
            if STATE.get("503") is None:
                STATE["503"] = True
                self.send_response(503)
                self.send_header("Retry-After", "0")
                self.send_header("Content-Length", "0")
                self.end_headers()
            else:
                self.send_full()
        elif path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "https://%s/redirect-target" % HOST)
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif path == "/redirect-evil":
            self.send_response(302)
            self.send_header("Location", "https://evil.test/x")
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif path == "/stall":
            self.send_response(200)
            self.send_header("Content-Length", str(1024 * 1024))
            self.send_header("ETag", '"v1"')
            self.end_headers()
            self.wfile.write(b"x" * 10)
            self.wfile.flush()
            time.sleep(30)
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()


def serve(directory):
    cert = os.path.join(directory, "cert.pem")
    key = os.path.join(directory, "key.pem")
    subprocess.run(
        [OPENSSL, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", cert, "-days", "2",
         "-subj", "/CN=" + HOST, "-addext", "subjectAltName=DNS:" + HOST],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    server.socket = context.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return cert, server.server_address[1]


def pipe(source, target):
    try:
        while True:
            chunk = source.recv(65536)
            if not chunk:
                break
            target.sendall(chunk)
    except OSError:
        pass
    for sock in (source, target):
        try:
            sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def proxy(upstream_port):
    listener = socket.socket()
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(32)

    def accept():
        while True:
            client, _ = listener.accept()
            threading.Thread(target=handle, args=(client,), daemon=True).start()

    def handle(client):
        data = b""
        while b"\r\n\r\n" not in data:
            chunk = client.recv(4096)
            if not chunk:
                client.close()
                return
            data += chunk
        if not data.startswith(b"CONNECT "):
            client.close()
            return
        upstream = socket.create_connection(("127.0.0.1", upstream_port))
        client.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
        threading.Thread(target=pipe, args=(client, upstream), daemon=True).start()
        threading.Thread(target=pipe, args=(upstream, client), daemon=True).start()

    threading.Thread(target=accept, daemon=True).start()
    return listener.getsockname()[1]


def run(directory, cert, proxy_port, path, attempts=3, part=None, sidecar=None, env=None, url=None):
    dest = os.path.join(directory, "file.bin")
    for name in os.listdir(directory):
        if name.startswith("file.bin"):
            os.unlink(os.path.join(directory, name))
    full_url = url or "https://%s%s" % (HOST, path)
    if part is not None:
        with open(dest + ".part", "wb") as handle:
            handle.write(part)
    if sidecar is not None:
        with open(dest + ".part.json", "w") as handle:
            json.dump(sidecar, handle)
    LOG.clear()
    STATE.clear()
    child_env = dict(os.environ)
    for name in ("http_proxy", "HTTP_PROXY", "all_proxy", "ALL_PROXY", "no_proxy", "NO_PROXY"):
        child_env.pop(name, None)
    child_env["https_proxy"] = "http://127.0.0.1:%d" % proxy_port
    child_env["NIGHTCAP_TEST_BACKOFF_MS"] = "20"
    child_env.update(env or {})
    started = time.time()
    result = subprocess.run([FIXTURE, full_url, dest, cert, str(attempts)], env=child_env, capture_output=True,
                            text=True, timeout=120)
    return result, dest, time.time() - started


def expect(condition, message):
    if not condition:
        print("FAIL:", message)
        sys.exit(1)


def expect_success(result, message):
    expect(result.returncode == 0 and result.stdout.strip() == DIGEST,
           "%s: code=%d out=%r err=%r" % (message, result.returncode, result.stdout, result.stderr))


def main():
    with tempfile.TemporaryDirectory() as directory:
        cert, upstream = serve(directory)
        port = proxy(upstream)
        url = lambda path: "https://%s%s" % (HOST, path)

        result, dest, _ = run(directory, cert, port, "/plain")
        expect_success(result, "plain download")
        expect(not os.path.exists(dest + ".part") and not os.path.exists(dest + ".part.json"), "plain leaves no part")
        expect(LOG == [("/plain", None, None)], "plain request shape %r" % LOG)

        half = DATA[:102400]
        result, dest, _ = run(directory, cert, port, "/resume", part=half, sidecar={"url": url("/resume"), "etag": '"v1"'})
        expect_success(result, "resume")
        expect(LOG[0] == ("/resume", "bytes=102400-", '"v1"'), "resume headers %r" % LOG)

        result, _, _ = run(directory, cert, port, "/ignore-range", part=half,
                           sidecar={"url": url("/ignore-range"), "etag": '"v1"'})
        expect_success(result, "restart after a 200 to a resume")

        result, _, _ = run(directory, cert, port, "/etag-change", part=half,
                           sidecar={"url": url("/etag-change"), "etag": '"v1"'})
        expect_success(result, "changed ETag on a 206 restarts")
        expect(LOG[0][1] == "bytes=102400-" and LOG[-1][1] is None, "etag change restart %r" % LOG)

        result, _, _ = run(directory, cert, port, "/bad-range", part=half,
                           sidecar={"url": url("/bad-range"), "etag": '"v1"'})
        expect_success(result, "wrong Content-Range restarts")

        result, _, _ = run(directory, cert, port, "/range-416", part=half,
                           sidecar={"url": url("/range-416"), "etag": '"v1"'})
        expect_success(result, "416 restarts")

        result, _, _ = run(directory, cert, port, "/flaky")
        expect_success(result, "partial transfer then resume")
        expect(len(LOG) == 2 and LOG[1][1] is not None and LOG[1][2] == '"v1"', "partial then resume %r" % LOG)

        result, _, _ = run(directory, cert, port, "/unavailable")
        expect_success(result, "503 then success")
        expect(len(LOG) == 2, "503 retried once %r" % LOG)

        result, _, _ = run(directory, cert, port, "/redirect", part=half,
                           sidecar={"url": url("/redirect"), "etag": '"v1"'})
        expect_success(result, "redirect while resuming")
        expect(LOG[0][1] == "bytes=102400-" and LOG[1][1] == "bytes=102400-", "redirect keeps Range %r" % LOG)

        result, _, _ = run(directory, cert, port, "/plain", part=half,
                           sidecar={"url": url("/somewhere-else"), "etag": '"v1"'})
        expect_success(result, "new URL ignores an old part")
        expect(LOG == [("/plain", None, None)], "new URL starts at zero %r" % LOG)

        result, _, _ = run(directory, cert, port, "/flaky-weak")
        expect_success(result, "weak ETag download")
        expect(len(LOG) == 2 and LOG[1][1] is None, "weak ETag never resumes %r" % LOG)

        result, dest, elapsed = run(directory, cert, port, "/stall", attempts=1, env={"NIGHTCAP_TEST_STALL_SECONDS": "2"})
        expect(result.returncode == 1 and elapsed < 25, "stalled server abandoned in %.1fs: %r" % (elapsed, result))

        result, dest, _ = run(directory, cert, port, "/plain", env={"NIGHTCAP_TEST_EXPECTED_SHA256": "0" * 64})
        expect(result.returncode == 1 and "does not match its published SHA-256" in result.stderr,
               "sha mismatch message %r" % result.stderr)
        expect(not os.path.exists(dest), "mismatching file is deleted")

        result, dest, _ = run(directory, cert, port, "/plain", env={"NIGHTCAP_TEST_EXPECTED_SHA256": DIGEST})
        expect_success(result, "matching expected SHA-256")

        result, _, _ = run(directory, cert, port, "/redirect-evil", attempts=2)
        expect(result.returncode == 1 and "host is not allowed" in result.stderr, "redirect to another host %r" % result.stderr)
        expect(len(LOG) == 1, "disallowed redirect is not followed %r" % LOG)

        result, _, _ = run(directory, cert, port, "/missing", attempts=3)
        expect(result.returncode == 1 and "returned status 404" in result.stderr, "404 message %r" % result.stderr)
        expect(len(LOG) == 1, "404 is not retried %r" % LOG)

        result, _, _ = run(directory, cert, port, "/plain", url="http://%s/plain" % HOST)
        expect(result.returncode == 1 and "only https" in result.stderr, "http URL refused %r" % result.stderr)

        sizing = {"NIGHTCAP_TEST_SIZE_ONLY": "1"}
        result, dest, _ = run(directory, cert, port, "/resume", env=sizing)
        expect(result.returncode == 0 and result.stdout.strip() == str(len(DATA)),
               "size from Content-Range %r %r" % (result.stdout, result.stderr))
        expect(LOG == [("/resume", "bytes=0-0", None)], "size asks for one byte %r" % LOG)
        expect(not os.path.exists(dest) and not os.path.exists(dest + ".part"), "sizing writes nothing")
        result, _, _ = run(directory, cert, port, "/plain", env=sizing)
        expect(result.returncode == 0 and result.stdout.strip() == str(len(DATA)),
               "size from Content-Length when the range is ignored %r %r" % (result.stdout, result.stderr))
        result, _, _ = run(directory, cert, port, "/missing", env=sizing)
        expect(result.returncode == 1 and len(LOG) == 1, "no size from a 404 %r" % result.stderr)
        result, _, _ = run(directory, cert, port, "/redirect-evil", env=sizing)
        expect(result.returncode == 1 and len(LOG) == 1, "no size through a redirect %r" % LOG)
    print("OK")


main()
