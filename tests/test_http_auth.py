#!/usr/bin/env python3
"""HTTP authentication credentials (--username/--password) are only sent to
the host of the page being converted.

Build first (qmake && make), then from the repository root:

    python3 -m unittest discover tests
"""

import base64
import os
import subprocess
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

BIN = Path(__file__).resolve().parents[1] / "bin"
CONVERTERS = ("wkhtmltopdf", "wkhtmltoimage")

USERNAME = "test-user"
PASSWORD = "test-password"

PAGE_HOST = "127.0.0.1"
OTHER_HOST = "127.0.0.2"


def has_credentials(headers):
    scheme, _, token = headers.get("Authorization", "").partition(" ")
    if scheme.lower() != "basic":
        return False
    try:
        return base64.b64decode(token).decode("utf-8") == "%s:%s" % (USERNAME, PASSWORD)
    except ValueError:
        return False


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    requests = []
    pages = {}
    other_url = ""

    def log_message(self, fmt, *args):
        pass

    def do_GET(self):
        host = self.server.server_address[0]
        path = self.path.split("?", 1)[0]
        type(self).requests.append((host, path, has_credentials(self.headers)))

        if host == OTHER_HOST or (path == "/protected" and not has_credentials(self.headers)):
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="test"')
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "%s/redirected" % self.other_url)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        body = self.pages.get(path, "<html><body>ok</body></html>").encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class HttpAuthTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.servers = []
        for host in (PAGE_HOST, OTHER_HOST):
            server = ThreadingHTTPServer((host, 0), Handler)
            threading.Thread(target=server.serve_forever, daemon=True).start()
            cls.servers.append(server)
        page = "http://%s:%d" % cls.servers[0].server_address
        other = "http://%s:%d" % cls.servers[1].server_address
        cls.page = page
        Handler.other_url = other
        Handler.pages = {
            "/image": '<img src="%s/image.png">' % other,
            "/redirected-image": '<img src="%s/redirect">' % page,
            "/retries": (
                '<img src="%(other)s/a.png" onerror="'
                "var b=new Image();b.onerror=function(){"
                "var c=new Image();c.onload=c.onerror=function(){window.status='done';};"
                "c.src='%(page)s/protected';};"
                "b.src='%(other)s/b.png';\">" % {"other": other, "page": page}
            ),
        }
        cls.tmp = tempfile.TemporaryDirectory()

    @classmethod
    def tearDownClass(cls):
        for server in cls.servers:
            server.shutdown()
            server.server_close()
        cls.tmp.cleanup()

    def convert(self, tool, path, *args):
        binary = BIN / tool
        self.assertTrue(binary.is_file(), "%s is not built, run qmake && make first" % binary)
        Handler.requests = []
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
        env["LD_LIBRARY_PATH"] = os.pathsep.join(filter(None, [str(BIN), env.get("LD_LIBRARY_PATH")]))
        output = Path(self.tmp.name) / ("out.pdf" if tool == "wkhtmltopdf" else "out.png")
        subprocess.run(
            [str(binary), "--username", USERNAME, "--password", PASSWORD,
             "--load-error-handling", "ignore", "--load-media-error-handling", "ignore",
             *args, self.page + path, str(output)],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60, check=False,
        )
        return list(Handler.requests)

    def assertSentOnlyToPageHost(self, requests):
        other = [r for r in requests if r[0] == OTHER_HOST]
        self.assertTrue(other, "the other host was never requested")
        self.assertFalse([path for _, path, sent in other if sent])

    def test_page_host_receives_credentials(self):
        for tool in CONVERTERS:
            with self.subTest(tool=tool):
                requests = self.convert(tool, "/protected")
                self.assertTrue(any(sent for host, path, sent in requests
                                    if host == PAGE_HOST and path == "/protected"))

    def test_other_host_does_not_receive_credentials(self):
        for tool in CONVERTERS:
            with self.subTest(tool=tool):
                self.assertSentOnlyToPageHost(self.convert(tool, "/image", "--javascript-delay", "200"))

    def test_redirect_to_other_host_does_not_receive_credentials(self):
        for tool in CONVERTERS:
            with self.subTest(tool=tool):
                self.assertSentOnlyToPageHost(
                    self.convert(tool, "/redirected-image", "--javascript-delay", "200"))

    def test_other_host_does_not_use_up_login_attempts(self):
        for tool in CONVERTERS:
            with self.subTest(tool=tool):
                requests = self.convert(tool, "/retries", "--window-status", "done",
                                        "--javascript-delay", "100")
                self.assertSentOnlyToPageHost(requests)
                self.assertTrue(any(sent for host, path, sent in requests
                                    if host == PAGE_HOST and path == "/protected"))


if __name__ == "__main__":
    unittest.main()
