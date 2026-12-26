#!/usr/bin/env python3
"""The Android app's HTTP request (XgHttp.java, behind port/src/system/http.c), in this machine's JDK.

XgHttp uses Java's own classes alone, so it is compiled here with a small driver and asked for one thing after
another of a server of the test's own on a free port of 127.0.0.1: a GET, a POST, an error with a body, a redirect
refused and followed, an answer over its limit, a connection that breaks off half-way, a server that never answers
and a request given up, and plain http where it is not allowed. Android's HttpURLConnection is another
implementation of the same interface: what it does differently, only a device shows. Skipped without javac.

    python tools/test_android_http.py
"""

from __future__ import annotations

import shutil
import socket
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "port/android/app/src/main/java/io/github/etheraura/xgport/XgHttp.java"
AGENT = "a-test/1.0 (its own words)"
BODY = "name=a&value=1%202"
LONG = 5000

# One request a line: method, address, limit, redirects, local, patience ms (0: wait for end, -1: cancel
# before start, >0: cancel after ms and wait for the thread), and optional "detach" (return right after
# cancel, as http.c does: checks that daemon cancel threads never keep the JVM alive). Its answer, a line:
# the status, the ms it took, then "=" and the body or "!" and the reason.
DRIVER = """package io.github.etheraura.xgport;
public final class Driver {
    public static void main(String[] args) throws Exception {
        for (String line : args) {
            String[] a = line.split(" ");
            byte[] body = a[0].equals("POST") ? "%s".getBytes("UTF-8") : null;
            XgHttp h = new XgHttp(a[0], a[1], "%s", body != null ? "text/x-test" : null, body,
                Integer.parseInt(a[2]), a[3].equals("1"), a[4].equals("1"));
            int patience = Integer.parseInt(a[5]);
            boolean detach = a.length > 6 && a[6].equals("detach");
            long from = System.nanoTime();
            if (patience < 0) h.cancel();
            h.start();
            if (patience <= 0) {
                while (!h.ended(100)) { }
            } else if (!h.ended(patience)) {
                h.cancel();
                if (!detach) h.ended(20000);
            }
            long ms = (System.nanoTime() - from) / 1000000;
            String out = h.why != null ? "!" + h.why : h.answer != null ? "=" + new String(h.answer, "UTF-8") : "!detached";
            System.out.println(h.status + " " + ms + out);
        }
    }
}
""" % (BODY, AGENT)

CLOSE = "Connection: close\r\n\r\n"
ANSWERS = {
    "/file": f"HTTP/1.1 200 OK\r\nContent-Length: 5\r\n{CLOSE}hello",
    "/post": f"HTTP/1.1 201 Created\r\nContent-Length: 4\r\n{CLOSE}done",
    "/missing": f"HTTP/1.1 404 Not Found\r\nContent-Length: 13\r\n{CLOSE}no such thing",
    "/broken": f"HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n{CLOSE}",
    "/empty": f"HTTP/1.1 204 No Content\r\n{CLOSE}",
    "/moved": f"HTTP/1.1 302 Found\r\nLocation: /file\r\nContent-Length: 5\r\n{CLOSE}moved",
    "/moved307": f"HTTP/1.1 307 Temporary Redirect\r\nLocation: /file\r\nContent-Length: 8\r\n{CLOSE}moved307",
    "/moved-long": f"HTTP/1.1 302 Found\r\nLocation: /file\r\nContent-Length: {LONG}\r\n{CLOSE}" + "x" * LONG,
    "/longer": f"HTTP/1.1 200 OK\r\n{CLOSE}" + "x" * LONG,
    "/half": f"HTTP/1.1 200 OK\r\nContent-Length: {LONG}\r\n{CLOSE}" + "x" * (LONG // 2),
}


class Server:
    """Answers each connection's one request from ANSWERS, stalls on /stops, or never answers."""

    def __init__(self) -> None:
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.port = self.listener.getsockname()[1]
        self.requests: list[str] = []
        self.held: list[socket.socket] = []
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self) -> None:
        while True:
            try:
                s, _ = self.listener.accept()
            except OSError:
                return
            data = b""
            while b"\r\n\r\n" not in data or (data.startswith(b"POST") and not data.endswith(BODY.encode())):
                got = s.recv(4096)
                if not got:
                    break
                data += got
            self.requests.append(data.decode())
            path = data.decode().split(" ")[1]
            if path == "/stops":
                s.sendall((f"HTTP/1.1 200 OK\r\n{CLOSE}" + "x" * 100).encode())
                self.held.append(s)
                continue
            if path == "/stops-cl":
                s.sendall((f"HTTP/1.1 200 OK\r\nContent-Length: {LONG}\r\n\r\n" + "x" * 100).encode())
                self.held.append(s)
                continue
            text = ANSWERS.get(path)
            if text is None:
                self.held.append(s)
                continue
            with s:
                s.sendall(text.encode())
                s.shutdown(socket.SHUT_WR)
                while s.recv(4096):
                    pass

    def close(self) -> None:
        for s in (self.listener, *self.held):
            s.close()


@unittest.skipUnless(shutil.which("javac") and shutil.which("java"), "no JDK here")
class Requests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.classes = folder.name
        driver = Path(folder.name, "Driver.java")
        driver.write_text(DRIVER)
        subprocess.run(["javac", "-Xlint:-deprecation", "-d", folder.name, SOURCE, driver], check=True)

    def setUp(self) -> None:
        self.server = Server()
        self.addCleanup(self.server.close)

    def ask_url(self, method: str, url: str, limit: int = 1000, redirects: int = 0, local: int = 1,
                patience: int = 0, detach: bool = False, timeout: int = 120):
        """(status, ms, body or None, the reason or None)"""
        line = f"{method} {url} {limit} {redirects} {local} {patience}" + (" detach" if detach else "")
        out = subprocess.run(["java", "-cp", self.classes, "io.github.etheraura.xgport.Driver", line],
                             check=True, capture_output=True, text=True, timeout=timeout).stdout.rstrip("\n")
        at = min(i for i in (out.find("="), out.find("!")) if i >= 0)
        status, ms = (int(n) for n in out[:at].split(" "))
        return (status, ms, out[at + 1:], None) if out[at] == "=" else (status, ms, None, out[at + 1:])

    def ask(self, method: str, path: str, limit: int = 1000, redirects: int = 0, local: int = 1,
            patience: int = 0, detach: bool = False, timeout: int = 120):
        return self.ask_url(method, f"http://127.0.0.1:{self.server.port}{path}", limit=limit,
                            redirects=redirects, local=local, patience=patience, detach=detach, timeout=timeout)

    def test_answers(self) -> None:
        status, _, body, _ = self.ask("GET", "/file")
        self.assertEqual((status, body), (200, "hello"))
        head = self.server.requests[-1].split("\r\n")
        self.assertEqual(head[0], "GET /file HTTP/1.1")
        self.assertIn(f"User-Agent: {AGENT}", head)
        # Cache-Control and Pragma: a cache on the way is not to answer (setUseCaches).
        self.assertLessEqual({line.split(":")[0] for line in head[1:-2]},
                             {"User-Agent", "Host", "Accept", "Connection", "Cache-Control", "Pragma"})
        status, _, body, _ = self.ask("POST", "/post")
        self.assertEqual((status, body), (201, "done"))
        head, sent = self.server.requests[-1].split("\r\n\r\n")
        self.assertIn("Content-Type: text/x-test", head.split("\r\n"))
        self.assertEqual(sent, BODY)
        self.assertEqual(self.ask("GET", "/missing")[::2], (404, "no such thing"))
        self.assertEqual(self.ask("GET", "/broken")[::2], (500, ""))
        self.assertEqual(len(self.server.requests), 4)

    def test_redirects(self) -> None:
        self.assertEqual(self.ask("GET", "/moved")[::2], (302, "moved"))
        self.assertEqual(self.ask("POST", "/moved")[::2], (302, "moved"))
        self.assertEqual(len(self.server.requests), 2)
        self.assertEqual(self.ask("GET", "/moved", redirects=1)[::2], (200, "hello"))
        self.assertEqual(len(self.server.requests), 4)
        # POST never follows redirects even when redirects=1.
        self.assertEqual(self.ask("POST", "/moved", redirects=1)[::2], (302, "moved"))
        self.assertEqual(self.ask("POST", "/moved307", redirects=1)[::2], (307, "moved307"))
        self.assertEqual(len(self.server.requests), 6)
        # Intermediate 3xx body exceeding limit does not fail a redirected GET whose final body fits.
        self.assertEqual(self.ask("GET", "/moved-long", limit=1000, redirects=1)[::2], (200, "hello"))
        self.assertEqual(len(self.server.requests), 8)

    def test_cut_short(self) -> None:
        self.assertEqual(self.ask("GET", "/longer", limit=LONG)[2], "x" * LONG)
        status, _, body, why = self.ask("GET", "/longer", limit=LONG - 1)
        self.assertEqual((status, body, why), (200, None, f"java.io.IOException: longer than {LONG - 1} bytes"))
        status, _, body, why = self.ask("GET", "/half", limit=LONG)
        self.assertEqual((status, body), (200, None))
        self.assertIn("IOException", why)
        status, _, body, why = self.ask("GET", "/file", limit=0)
        self.assertEqual((status, body, why), (200, None, "java.io.IOException: longer than 0 bytes"))
        self.assertEqual(self.ask("GET", "/empty", limit=0)[::2], (204, ""))

    def test_given_up(self) -> None:
        # Pre-cancelled before start: never touches the server.
        for method in ("GET", "POST"):
            status, _, body, why = self.ask(method, "/file", patience=-1, timeout=20)
            self.assertEqual((status, body, why), (0, None, "java.io.IOException: stopped"))
        self.assertEqual(self.server.requests, [])
        # Silent server (before headers) and mid-body stall: both stop promptly and JVM exits cleanly.
        status, ms, body, why = self.ask("GET", "/never", patience=500, timeout=20)
        self.assertEqual((status, body), (0, None))
        self.assertTrue(why)
        self.assertLess(ms, 15000)  # its own limit is 30 s
        status, ms, body, why = self.ask("GET", "/stops", limit=LONG, patience=500, timeout=20)
        self.assertEqual((status, body), (200, None))
        self.assertTrue(why)
        self.assertLess(ms, 15000)  # its own limit is 30 s
        # Content-Length mid-body stall (OpenJDK MeteredStream locks close() against read()): cancel's
        # daemon thread must still let the JVM exit promptly without hanging for the 30 s read timeout.
        status, ms, body, why = self.ask("GET", "/stops-cl", limit=LONG, patience=500, detach=True, timeout=10)
        self.assertEqual((status, body), (200, None))
        self.assertTrue(why)
        self.assertLess(ms, 5000)

    def test_https_only(self) -> None:
        self.assertEqual(self.ask("GET", "/file", local=0)[3], "java.io.IOException: not an https URL")
        # Malformed URL with a query token must not echo the token in why.
        token = "secret-token-42"
        for local in (0, 1):
            status, _, body, why = self.ask_url("GET", f"not-a-url?token={token}", local=local)
            self.assertEqual((status, body, why), (0, None, "java.io.IOException: not an https URL"))
            self.assertNotIn(token, why)
        self.assertEqual(self.server.requests, [])


if __name__ == "__main__":
    unittest.main()
