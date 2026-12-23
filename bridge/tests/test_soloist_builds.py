"""Installing and swapping builds of Soloist, with shell scripts in its place."""

import contextlib
import http.server
import io
import os
import shutil
import ssl
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import unittest.mock
from pathlib import Path

from sanja_bridge import soloist_builds

BRIDGE = Path(__file__).parents[1]
STARTS = "#!/bin/sh\necho Soloist {}\n"


class SoloistBuilds(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name)
        self.root = self.home / "soloist"

    def archive(self, script: str, name: str = "soloist", mode: int = 0o755) -> Path:
        path = self.home / f"archive-{len(list(self.home.iterdir()))}.tar.gz"
        with tarfile.open(path, "w:gz") as tar:
            entry = tarfile.TarInfo(name)
            entry.size = len(script)
            entry.mode = mode
            tar.addfile(entry, io.BytesIO(script.encode()))
        return path

    def install(self, archive: Path) -> subprocess.CompletedProcess:
        return subprocess.run(
            [sys.executable, "-m", "sanja_bridge.soloist_builds", "--root", self.root, "--archive", archive],
            cwd=BRIDGE, capture_output=True, text=True,
        )  # fmt: skip

    def running(self, link: str = "current") -> str:
        return subprocess.run([self.root / link / "soloist"], capture_output=True, text=True, check=True).stdout.strip()

    def assertRefused(self, result: subprocess.CompletedProcess):
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn("Traceback", result.stderr)
        self.assertTrue(result.stderr.strip())

    def test_installs_a_build(self):
        result = self.install(self.archive(STARTS.format("1")))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.running(), "Soloist 1")
        self.assertEqual((self.root / "current" / "VERSION").read_text(), "Soloist 1\n")

    def test_everybody_can_run_it_but_only_the_owner_can_change_it(self):
        self.install(self.archive(STARTS.format("1"), mode=0o4777))
        for path in (self.root / "current", self.root / "current" / "soloist"):
            self.assertEqual(path.stat().st_mode & 0o7777, 0o755)

    def test_new_build_replaces_the_old_one_which_stays_to_fall_back_to(self):
        for version in "123":
            self.assertEqual(self.install(self.archive(STARTS.format(version))).returncode, 0)
        self.assertEqual(self.running(), "Soloist 3")
        self.assertEqual(self.running("previous"), "Soloist 2")
        self.assertEqual(len(list((self.root / "builds").iterdir())), 2)

    def test_same_build_again_changes_nothing(self):
        self.install(self.archive(STARTS.format("1")))
        newest = self.archive(STARTS.format("2"))
        self.install(newest)
        self.assertEqual(self.install(newest).returncode, 0)
        self.assertEqual(self.running(), "Soloist 2")
        self.assertEqual(self.running("previous"), "Soloist 1")

    def test_same_build_again_repairs_a_damaged_one(self):
        archive = self.archive(STARTS.format("1"))
        self.install(archive)
        (self.root / "current" / "soloist").unlink()
        self.assertEqual(self.install(archive).returncode, 0)
        self.assertEqual(self.running(), "Soloist 1")

    def test_build_that_cannot_be_used_leaves_the_old_one_in_place(self):
        self.install(self.archive(STARTS.format("1")))
        damaged = self.home / "damaged.tar.gz"
        damaged.write_bytes(self.archive(STARTS.format("2")).read_bytes()[:60])
        cases = {
            "damaged": damaged,
            "does not start": self.archive("#!/bin/sh\nexit 1\n"),
            "not a program": self.archive("nonsense"),
            "without Soloist": self.archive(STARTS.format("2"), name="something"),
            "outside its directory": self.archive(STARTS.format("2"), name="../soloist"),
        }
        for case, archive in cases.items():
            with self.subTest(case):
                self.assertRefused(self.install(archive))
                self.assertEqual(self.running(), "Soloist 1")
                self.assertEqual(len(list((self.root / "builds").iterdir())), 1)

    def test_says_so_when_the_build_has_expired(self):
        result = self.install(self.archive("#!/bin/sh\nexit 10\n"))
        self.assertRefused(result)
        self.assertIn("expired", result.stderr)


@unittest.skipUnless(shutil.which("curl") and shutil.which("openssl"), "needs curl and openssl")
class Download(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name)
        certificate = self.home / "certificate.pem"
        subprocess.run(
            ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1", "-subj", "/CN=localhost",
             "-addext", "subjectAltName=DNS:localhost", "-keyout", certificate, "-out", self.home / "public.pem"],
            check=True, capture_output=True,
        )  # fmt: skip
        with open(certificate, "a") as file:
            file.write((self.home / "public.pem").read_text())
        self.plain = self.serve(None)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate)
        self.secure = self.serve(context)
        trusted = unittest.mock.patch.dict(os.environ, CURL_CA_BUNDLE=str(self.home / "public.pem"))
        trusted.start()
        self.addCleanup(trusted.stop)

    def serve(self, context: ssl.SSLContext | None) -> str:
        test = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                if self.path == "/to-http":
                    self.send_response(302)
                    self.send_header("Location", f"{test.plain}/build")
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                body = b"the build"
                self.send_response(200 if self.path == "/build" else 404)
                # Without it, the end of the connection would be the end of the body, and newer
                # versions of OpenSSL take that for a broken download: this server just hangs up.
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *_):
                pass

        server = http.server.ThreadingHTTPServer(("localhost", 0), Handler)
        if context:
            server.socket = context.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        return f"{'https' if context else 'http'}://localhost:{server.server_port}"

    def test_downloads_over_https(self):
        soloist_builds.download(f"{self.secure}/build", self.home / "build")
        self.assertEqual((self.home / "build").read_bytes(), b"the build")

    def test_nothing_else_is_accepted(self):
        for url in (f"{self.plain}/build", f"{self.secure}/to-http", f"{self.secure}/missing", "https://localhost:1/"):
            with self.subTest(url), self.assertRaises(soloist_builds.BuildError):
                soloist_builds.download(url, self.home / "build")

    def test_untrusted_server_is_refused(self):
        with contextlib.ExitStack() as stack:
            stack.enter_context(unittest.mock.patch.dict(os.environ))
            del os.environ["CURL_CA_BUNDLE"]
            stack.enter_context(self.assertRaises(soloist_builds.BuildError))
            soloist_builds.download(f"{self.secure}/build", self.home / "build")

    def test_official_address(self):
        self.assertEqual(
            soloist_builds.official_url("aarch64"),
            "https://soloist-builds.spotifycdn.com/soloist_release_arm64.tar.gz",
        )
        with self.assertRaises(soloist_builds.BuildError):
            soloist_builds.official_url("riscv64")
