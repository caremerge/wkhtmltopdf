#!/usr/bin/env python3
"""Checks which requests receive headers set with --custom-header.

Build first (qmake && make), then run:

    python3 tests/test_custom_header_propagation.py
"""

import os
import subprocess
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
HEADER_NAME = "X-Test-Header"
HEADER_VALUE = "test-header-value"

GIF = bytes.fromhex(
    "47494638396101000100800000ffffff00000021f90401000000002c"
    "00000000010001000002024401003b"
)


class RecordingHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split("?", 1)[0]
        self.server.requests.append((path, self.headers.get(HEADER_NAME)))
        if path.endswith(".html"):
            body, content_type = self.server.page, "text/html; charset=utf-8"
        elif path.endswith(".css"):
            body, content_type = b"body{background:#fff}", "text/css"
        else:
            body, content_type = GIF, "image/gif"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, fmt, *args):
        pass


def start_server():
    server = ThreadingHTTPServer(("127.0.0.1", 0), RecordingHandler)
    server.requests = []
    server.page = b""
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


class CustomHeaderPropagationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.binaries = {}
        for name, suffix in (("wkhtmltopdf", ".pdf"), ("wkhtmltoimage", ".png")):
            path = os.path.join(ROOT, "bin", name)
            if not os.access(path, os.X_OK):
                raise AssertionError("%s not built" % path)
            cls.binaries[name] = (path, suffix)
        cls.site = start_server()
        cls.assets = start_server()
        assets_url = "http://127.0.0.1:%d" % cls.assets.server_address[1]
        cls.site.page = (
            '<!DOCTYPE html><html><head><link rel="stylesheet" href="%s/style.css">'
            '</head><body><img src="%s/image.gif"></body></html>' % (assets_url, assets_url)
        ).encode("utf-8")

    @classmethod
    def tearDownClass(cls):
        for server in (cls.site, cls.assets):
            server.shutdown()
            server.server_close()

    def convert(self, binary, switches):
        path, suffix = self.binaries[binary]
        self.site.requests = []
        self.assets.requests = []
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
        env["LD_LIBRARY_PATH"] = os.pathsep.join(
            p for p in (os.path.join(ROOT, "bin"), env.get("LD_LIBRARY_PATH")) if p
        )
        page_url = "http://127.0.0.1:%d/page.html" % self.site.server_address[1]
        with tempfile.TemporaryDirectory() as tmp:
            proc = subprocess.run(
                [path, "--custom-header", HEADER_NAME, HEADER_VALUE] + switches
                + ["--javascript-delay", "0", page_url, os.path.join(tmp, "out" + suffix)],
                env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60,
            )
        self.assertEqual(proc.returncode, 0, proc.stderr.decode("utf-8", "replace"))
        self.assertEqual(self.site.requests, [("/page.html", HEADER_VALUE)])
        self.assertEqual(sorted(p for p, _ in self.assets.requests), ["/image.gif", "/style.css"])
        return [value for _, value in self.assets.requests]

    def assertPropagation(self, switches, propagated):
        expected = [HEADER_VALUE if propagated else None] * 2
        for binary in self.binaries:
            with self.subTest(binary=binary, switches=switches):
                self.assertEqual(self.convert(binary, switches), expected)

    def test_not_propagated_by_default(self):
        self.assertPropagation([], propagated=False)

    def test_propagated_when_enabled(self):
        self.assertPropagation(["--custom-header-propagation"], propagated=True)

    def test_not_propagated_when_disabled(self):
        self.assertPropagation(["--no-custom-header-propagation"], propagated=False)

    def test_last_switch_wins(self):
        self.assertPropagation(
            ["--custom-header-propagation", "--no-custom-header-propagation"], propagated=False)
        self.assertPropagation(
            ["--no-custom-header-propagation", "--custom-header-propagation"], propagated=True)


if __name__ == "__main__":
    unittest.main()
