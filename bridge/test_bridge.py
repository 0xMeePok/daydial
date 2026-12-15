"""Tests for nest_alarm_bridge.py that need no Google account.

Runs a fake speaker (HTTPS on 127.0.0.1:8443 with a throwaway certificate)
and the bridge's HTTP server. Run: python3 -m unittest bridge/test_bridge.py
"""

import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nest_alarm_bridge as nab  # noqa: E402

NOW = 1_797_350_400  # 2026-12-15 16:00 UTC


def alarm(epoch, status=1, label=None):
    a = {"id": f"alarm/{epoch}", "fire_time": epoch * 1000.0, "status": status}
    if label is not None:
        a["label"] = label
    return a


class NextAlarmTest(unittest.TestCase):
    def test_picks_earliest_active(self):
        alarms = [alarm(NOW + 7200), alarm(NOW + 3600, status=4), alarm(NOW + 5400, label="Gym")]
        self.assertEqual(nab.next_alarm(alarms, NOW), {"epoch": NOW + 5400, "status": "set", "label": "Gym"})

    def test_ringing_and_snoozed(self):
        self.assertEqual(nab.next_alarm([alarm(NOW - 60, status=2)], NOW)["status"], "ringing")
        self.assertEqual(nab.next_alarm([alarm(NOW + 300, status=3)], NOW)["status"], "snoozed")

    def test_ignores_old_missing_and_bad(self):
        alarms = [alarm(NOW - 3600), alarm(NOW + 60, status=5), {"status": 1}, {"fire_time": "x", "status": 1}]
        self.assertIsNone(nab.next_alarm(alarms, NOW))
        self.assertIsNone(nab.next_alarm([], NOW))


class FakeSpeaker(BaseHTTPRequestHandler):
    token = "local-token-123"
    alarms = []

    def do_GET(self):
        if self.path != "/" + nab.ALARMS_PATH:
            self.send_response(404)
            self.end_headers()
            return
        if self.headers.get(nab.AUTH_HEADER) != self.token:
            self.send_response(401)
            self.end_headers()
            return
        body = json.dumps({"alarm": self.alarms, "timer": []}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


@unittest.skipUnless(shutil.which("openssl"), "needs openssl to make a test certificate")
class EndToEndTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        cert, key = os.path.join(cls.tmp, "c.pem"), os.path.join(cls.tmp, "k.pem")
        subprocess.run(
            ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
             "-subj", "/CN=fake-speaker", "-keyout", key, "-out", cert],
            check=True, capture_output=True)
        cls.speaker = ThreadingHTTPServer(("127.0.0.1", nab.LOCAL_API_PORT), FakeSpeaker)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(cert, key)
        cls.speaker.socket = ctx.wrap_socket(cls.speaker.socket, server_side=True)
        threading.Thread(target=cls.speaker.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.speaker.shutdown()
        cls.speaker.server_close()
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def config(self, token="local-token-123", key=""):
        return nab.Config(username="", master_token="", device_name="Bedroom",
                          device_ip="127.0.0.1", local_token=token, port=0, key=key, feed_url="")

    def serve(self, bridge):
        server = ThreadingHTTPServer(("127.0.0.1", 0), nab.make_handler(bridge))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        return f"http://127.0.0.1:{server.server_address[1]}"

    def get(self, url):
        try:
            with urllib.request.urlopen(url, timeout=5) as r:
                return r.status, json.load(r)
        except urllib.error.HTTPError as err:
            return err.code, json.load(err)

    def test_serves_next_alarm(self):
        soon = int(time.time()) + 3600
        FakeSpeaker.alarms = [alarm(soon + 600), alarm(soon, label="Wake")]
        bridge = nab.Bridge(self.config())
        bridge.poll_once()
        status, body = self.get(self.serve(bridge) + "/alarm")
        self.assertEqual(status, 200)
        self.assertTrue(body["ok"])
        self.assertEqual(body["device"], "Bedroom")
        self.assertEqual(body["next"], {"epoch": soon, "status": "set", "label": "Wake"})

    def test_no_alarm_is_ok_with_null(self):
        FakeSpeaker.alarms = []
        bridge = nab.Bridge(self.config())
        bridge.poll_once()
        self.assertEqual(self.get(self.serve(bridge) + "/alarm")[1]["next"], None)

    def test_rejected_token_is_an_error(self):
        bridge = nab.Bridge(self.config(token="wrong"))
        state = bridge.poll_once()
        self.assertFalse(state["ok"])
        self.assertIn("Bedroom", state["error"])

    def test_key(self):
        bridge = nab.Bridge(self.config(key="s3cret"))
        bridge.poll_once()
        base = self.serve(bridge)
        self.assertEqual(self.get(base + "/alarm")[0], 403)
        self.assertEqual(self.get(base + "/alarm?key=s3cret")[0], 200)

    def test_demo(self):
        state = nab.Bridge(self.config(), demo=True).poll_once()
        self.assertTrue(state["ok"])
        self.assertGreater(state["next"]["epoch"], time.time())


class CloudTest(unittest.TestCase):
    """cmd_cloud against a fake Apps Script: POST, 302, then the reply on GET."""

    def test_sends_master_token_and_saves_url(self):
        posted = []

        class FakeScript(BaseHTTPRequestHandler):
            def do_POST(self):  # noqa: N802
                posted.append((self.path, json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
                self.send_response(302)
                self.send_header("Location", "/echo")
                self.end_headers()

            def do_GET(self):  # noqa: N802
                body = json.dumps({"ok": True, "speakers": ["Bedroom speaker"]}).encode()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        server = ThreadingHTTPServer(("127.0.0.1", 0), FakeScript)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.shutdown)
        tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, tmp, True)
        env_file = os.path.join(tmp, ".env")
        url = f"http://127.0.0.1:{server.server_port}/exec?key=k123"
        cfg = nab.Config(username="me@example.com", master_token="aas_et/abc", device_name="",
                         device_ip="", local_token="", port=0, key="", feed_url=url)
        old_env, nab.ENV_FILE = nab.ENV_FILE, env_file
        try:
            nab.cmd_cloud(cfg)
        finally:
            nab.ENV_FILE = old_env
        self.assertEqual(posted, [("/exec?key=k123",
                                   {"google": {"username": "me@example.com", "master_token": "aas_et/abc"}})])
        with open(env_file, encoding="utf-8") as f:
            self.assertIn(f"DAYDIAL_FEED_URL={url}", f.read())

    def test_needs_a_master_token(self):
        cfg = nab.Config(username="", master_token="", device_name="", device_ip="",
                         local_token="", port=0, key="", feed_url="http://x/?key=1")
        with self.assertRaises(SystemExit):
            nab.cmd_cloud(cfg)


if __name__ == "__main__":
    unittest.main()
