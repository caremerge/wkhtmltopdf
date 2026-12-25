#!/usr/bin/env python3
"""Checks that pages are only fetched from HTTPS servers with a valid certificate.

Requires wkhtmltopdf and wkhtmltoimage to be built into bin/ (or pointed to by
the WKHTMLTOPDF / WKHTMLTOIMAGE environment variables) and the openssl CLI.
Run with: python3 -m unittest discover -s tests -v
"""

import http.server
import os
import shutil
import ssl
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
COOKIE = ("session", "placeholder-cookie")
HEADER = ("X-Request-Token", "placeholder-token")
HTTP_AUTH = ("placeholder-user", "placeholder-password")
KEY_PASSWORD = "placeholder-key-password"


def binary(name):
    path = os.environ.get(name.upper()) or str(REPO_ROOT / "bin" / name)
    if not os.path.isfile(path):
        raise unittest.SkipTest("%s has not been built" % path)
    return path


def openssl(directory, *args):
    subprocess.run(["openssl", *args], cwd=directory, check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def create_certificates(directory):
    """A private CA, server certificates signed by it for 127.0.0.1 and for
    another host, a self-signed server certificate, and a client certificate
    bundled with the CA for --ssl-crt-path."""
    openssl(directory, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
            "-subj", "/CN=Test CA", "-keyout", "ca.key", "-out", "ca.crt")
    openssl(directory, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
            "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
            "-keyout", "self.key", "-out", "self.crt")
    for name, subject, extensions in (
            ("local", "/CN=127.0.0.1", ["-addext", "subjectAltName=IP:127.0.0.1"]),
            ("other", "/CN=other.example", []),
            ("client", "/CN=client", [])):
        openssl(directory, "req", "-newkey", "rsa:2048", "-nodes", "-subj", subject,
                *extensions, "-keyout", name + ".key", "-out", name + ".csr")
        openssl(directory, "x509", "-req", "-in", name + ".csr", "-CA", "ca.crt",
                "-CAkey", "ca.key", "-CAcreateserial", "-days", "1",
                "-copy_extensions", "copy", "-out", name + ".crt")
    openssl(directory, "rsa", "-in", "client.key", "-aes128",
            "-passout", "pass:" + KEY_PASSWORD, "-out", "client.enc.key")
    Path(directory, "client-bundle.pem").write_bytes(
        Path(directory, "client.crt").read_bytes() + Path(directory, "ca.crt").read_bytes())


class RecordingHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.requests.append({k.lower(): v for k, v in self.headers.items()})
        if self.server.require_auth and "authorization" not in self.server.requests[-1]:
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="test"')
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        body = b"<html><body>page</body></html>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class HttpsServer(http.server.ThreadingHTTPServer):
    def __init__(self, certfile, keyfile, require_auth=False):
        super().__init__(("127.0.0.1", 0), RecordingHandler)
        self.requests = []
        self.require_auth = require_auth
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certfile, keyfile)
        self.socket = context.wrap_socket(self.socket, server_side=True,
                                          do_handshake_on_connect=False)

    def handle_error(self, request, client_address):
        pass

    @property
    def url(self):
        return "https://127.0.0.1:%d/page" % self.server_address[1]

    def __enter__(self):
        threading.Thread(target=self.serve_forever, daemon=True).start()
        return self

    def __exit__(self, *exc):
        self.shutdown()
        self.server_close()


class SslCertificateTest(unittest.TestCase):
    PROGRAMS = ("wkhtmltopdf", "wkhtmltoimage")

    @classmethod
    def setUpClass(cls):
        if shutil.which("openssl") is None:
            raise unittest.SkipTest("openssl is required")
        cls.tmp = tempfile.TemporaryDirectory()
        create_certificates(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def path(self, name):
        return os.path.join(self.tmp.name, name)

    def client_ca_args(self):
        return ["--ssl-crt-path", self.path("client-bundle.pem"),
                "--ssl-key-path", self.path("client.enc.key"),
                "--ssl-key-password", KEY_PASSWORD]

    def convert(self, program, url, *args):
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
        env["LD_LIBRARY_PATH"] = os.pathsep.join(
            filter(None, [str(REPO_ROOT / "bin"), env.get("LD_LIBRARY_PATH")]))
        output = self.path(program + (".pdf" if program == "wkhtmltopdf" else ".png"))
        command = [binary(program), "--log-level", "warn", "--load-error-handling", "abort",
                   "--cookie", *COOKIE, "--custom-header", *HEADER, *args, url, output]
        return subprocess.run(command, env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, timeout=60)

    def assert_not_fetched(self, certificate, *args, require_auth=False, page=None):
        for program in self.PROGRAMS:
            with self.subTest(program=program):
                with HttpsServer(self.path(certificate + ".crt"), self.path(certificate + ".key"),
                                 require_auth) as server:
                    url = server.url
                    if page is not None:
                        url = self.path("page.html")
                        Path(url).write_text(page % server.url)
                    result = self.convert(program, url, *args)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(server.requests, [])

    def test_self_signed_certificate_is_rejected(self):
        self.assert_not_fetched("self")

    def test_self_signed_certificate_is_rejected_with_client_ca_installed(self):
        self.assert_not_fetched("self", *self.client_ca_args())

    def test_hostname_mismatch_is_rejected_for_trusted_ca(self):
        self.assert_not_fetched("other", *self.client_ca_args())

    def test_http_credentials_not_sent_to_untrusted_server(self):
        self.assert_not_fetched("self", "--username", HTTP_AUTH[0],
                                "--password", HTTP_AUTH[1], require_auth=True)

    def test_untrusted_iframe_is_not_fetched(self):
        self.assert_not_fetched("self", "--enable-local-file-access",
                                page='<iframe src="%s"></iframe>')

    def test_certificate_from_trusted_ca_is_fetched(self):
        for program in self.PROGRAMS:
            with self.subTest(program=program):
                with HttpsServer(self.path("local.crt"), self.path("local.key")) as server:
                    result = self.convert(program, server.url, *self.client_ca_args())
                self.assertEqual(result.returncode, 0, result.stderr.decode())
                self.assertEqual(len(server.requests), 1)
                self.assertIn("%s=%s" % COOKIE, server.requests[0].get("cookie", ""))
                self.assertEqual(server.requests[0].get(HEADER[0].lower()), HEADER[1])


if __name__ == "__main__":
    unittest.main()
