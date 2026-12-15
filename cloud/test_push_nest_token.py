"""Tests for push_nest_token.py. Run: python3 cloud/test_push_nest_token.py"""

import json
import os
import sys
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import push_nest_token as p  # noqa: E402


class FakeAppsScript(BaseHTTPRequestHandler):
    """Like Apps Script: a POST runs the script, then redirects to its reply."""

    received = None

    def do_POST(self):
        FakeAppsScript.received = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        self.send_response(302)
        self.send_header("Location", "/echo")
        self.end_headers()

    def do_GET(self):
        body = json.dumps({"ok": True, "saved": len(FakeAppsScript.received["devices"])}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class PushTests(unittest.TestCase):
    RAW = [
        {"device_name": "Living room TV", "local_auth_token": "t-tv", "hardware": "Chromecast"},
        {"device_name": "Bedroom speaker", "local_auth_token": "t-bed", "hardware": "Google Nest Mini",
         "network_device": None},
        {"device_name": "Light", "local_auth_token": "", "hardware": "bulb"},
        {"device_name": "", "local_auth_token": "t-x"},
    ]

    def test_speakers_first_and_tokenless_dropped(self):
        got = p.pick_devices(self.RAW)
        self.assertEqual([d["name"] for d in got], ["Bedroom speaker", "Living room TV"])

    def test_only_one_named_device(self):
        got = p.pick_devices(self.RAW, only="bedroom SPEAKER")
        self.assertEqual([d["token"] for d in got], ["t-bed"])

    def test_post_follows_apps_script_redirect(self):
        server = ThreadingHTTPServer(("127.0.0.1", 0), FakeAppsScript)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            url = f"http://127.0.0.1:{server.server_address[1]}/exec?key=k"
            reply = p.post(url, [{"name": "Bedroom speaker", "token": "t-bed"}])
        finally:
            server.shutdown()
            server.server_close()
        self.assertEqual(reply, {"ok": True, "saved": 1})
        self.assertEqual(FakeAppsScript.received["devices"][0]["token"], "t-bed")


if __name__ == "__main__":
    unittest.main()
