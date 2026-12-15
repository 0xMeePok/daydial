#!/usr/bin/env python3
"""DayDial Nest alarm bridge.

Google has no public API for Nest / Google Home alarms. The speakers do answer
an unofficial local API on your home network (the one the Home Assistant
"Google Home" integration uses). This script reads the next alarm from it and
serves it to the ESP32 as a tiny JSON reply:

    GET http://<this computer>:8787/alarm[?key=<BRIDGE_KEY>]
    {"ok": true, "updated": 1765800000, "device": "Bedroom speaker",
     "next": {"epoch": 1765782000, "status": "set", "label": ""}}

    "next" is null when no alarm is set.

Commands:
    python3 nest_alarm_bridge.py token          one-time: get a master token (saved to .env)
    python3 nest_alarm_bridge.py cloud          one-time: send it to your DayDial calendar script,
                                                which then keeps the display's speaker tokens fresh
    python3 nest_alarm_bridge.py devices        list the Google speakers found
    python3 nest_alarm_bridge.py alarms         print every speaker's alarms once
    python3 nest_alarm_bridge.py serve          run the bridge for the display
    python3 nest_alarm_bridge.py serve --demo   fake 07:00 alarm, no Google account needed

Settings come from environment variables or a .env file next to this script
(see .env.example).
"""

from __future__ import annotations

import argparse
import getpass
import json
import os
import ssl
import sys
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from datetime import datetime, timedelta
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

HERE = os.path.dirname(os.path.abspath(__file__))
ENV_FILE = os.path.join(HERE, ".env")

LOCAL_API_PORT = 8443
ALARMS_PATH = "setup/assistant/alarms"
AUTH_HEADER = "cast-local-authorization-token"
# AlarmStatus values used by the speakers (see the ghome-local-api package).
STATUS_NAMES = {0: "none", 1: "set", 2: "ringing", 3: "snoozed", 4: "inactive", 5: "missed"}
ACTIVE_STATUSES = {1, 2, 3}

POLL_SECONDS = 60
TOKEN_REFRESH_SECONDS = 6 * 3600  # local auth tokens last about a day


class TokenRejected(Exception):
    """The speaker answered 401: its local auth token changed."""


@dataclass
class Speaker:
    name: str
    ip: str
    token: str
    hardware: str = ""


@dataclass
class Config:
    username: str
    master_token: str
    device_name: str
    device_ip: str
    local_token: str
    port: int
    key: str
    feed_url: str

    @classmethod
    def from_env(cls) -> "Config":
        e = os.environ.get
        return cls(
            username=e("GOOGLE_USERNAME", "").strip(),
            master_token=e("GOOGLE_MASTER_TOKEN", "").strip(),
            device_name=e("NEST_DEVICE_NAME", "").strip(),
            device_ip=e("NEST_DEVICE_IP", "").strip(),
            local_token=e("NEST_LOCAL_TOKEN", "").strip(),
            port=int(e("BRIDGE_PORT", "8787")),
            key=e("BRIDGE_KEY", "").strip(),
            feed_url=e("DAYDIAL_FEED_URL", "").strip(),
        )


def load_env_file(path: str = ENV_FILE) -> None:
    """Reads KEY=VALUE lines into os.environ (real environment variables win)."""
    if not os.path.exists(path):
        return
    with open(path, encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            name, value = line.split("=", 1)
            value = value.strip()
            if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
                value = value[1:-1]
            elif " #" in value:
                value = value.split(" #", 1)[0].rstrip()
            os.environ.setdefault(name.strip(), value)


def log(msg: str) -> None:
    print(f"{datetime.now():%H:%M:%S} {msg}", flush=True)


# ---- talking to Google ------------------------------------------------------


def _glocaltokens():
    try:
        from glocaltokens.client import GLocalAuthenticationTokens
    except ImportError:
        sys.exit('glocaltokens is not installed. Run: python3 -m pip install -r requirements.txt')
    return GLocalAuthenticationTokens


class SpeakerDirectory:
    """Finds Google speakers and their local auth tokens (via glocaltokens)."""

    def __init__(self, cfg: Config):
        self.cfg = cfg
        self._client = None
        self._speakers: list[Speaker] = []
        self._fetched_at = 0.0

    def _get_client(self):
        if self._client is None:
            if not (self.cfg.username and self.cfg.master_token):
                raise RuntimeError("GOOGLE_USERNAME / GOOGLE_MASTER_TOKEN missing: run the 'token' command")
            client_cls = _glocaltokens()
            self._client = client_cls(username=self.cfg.username, master_token=self.cfg.master_token)
        return self._client

    def speakers(self, force: bool = False) -> list[Speaker]:
        cfg = self.cfg
        if cfg.local_token and cfg.device_ip:  # manual mode, mostly for testing
            return [Speaker(cfg.device_name or cfg.device_ip, cfg.device_ip, cfg.local_token)]
        stale = time.time() - self._fetched_at > TOKEN_REFRESH_SECONDS
        if force or stale or not self._speakers:
            self._speakers = self._load(force)
            self._fetched_at = time.time()
        return self._speakers

    def _load(self, force: bool) -> list[Speaker]:
        cfg = self.cfg
        kwargs = {"force_homegraph_reload": force}
        if cfg.device_ip:
            if not cfg.device_name:
                raise RuntimeError("NEST_DEVICE_IP needs NEST_DEVICE_NAME (the name in the Google Home app)")
            kwargs.update(disable_discovery=True, addresses={cfg.device_name: cfg.device_ip})
        raw = self._get_client().get_google_devices_json(**kwargs)
        found = []
        for d in json.loads(raw):
            name = d.get("device_name") or ""
            ip = (d.get("network_device") or {}).get("ip")
            token = d.get("local_auth_token")
            if not (ip and token):
                continue
            if cfg.device_name and name.casefold() != cfg.device_name.casefold():
                continue
            found.append(Speaker(name, ip, token, str(d.get("hardware") or "")))
        log(f"speakers: {', '.join(f'{s.name} ({s.ip})' for s in found) or 'none found'}")
        return found


def fetch_alarms(ip: str, token: str, timeout: float = 5.0) -> list[dict]:
    """Returns the speaker's raw alarm list. Raises TokenRejected on 401."""
    # The speaker uses a self-signed certificate; this only ever talks to a
    # device on your own network.
    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    req = urllib.request.Request(
        f"https://{ip}:{LOCAL_API_PORT}/{ALARMS_PATH}",
        headers={AUTH_HEADER: token, "content-type": "application/json"},
    )
    try:
        with urllib.request.urlopen(req, timeout=timeout, context=ctx) as resp:
            data = json.load(resp)
    except urllib.error.HTTPError as err:
        if err.code == 401:
            raise TokenRejected("local auth token rejected (401)") from err
        if err.code == 404:  # speaker starting up, or nothing set
            return []
        raise
    alarms = data.get("alarm") if isinstance(data, dict) else None
    return alarms if isinstance(alarms, list) else []


def next_alarm(alarms: list[dict], now: float) -> dict | None:
    """Earliest alarm that is set, ringing or snoozed."""
    best = None
    for a in alarms:
        try:
            status = int(a.get("status", 0))
            epoch = round(float(a["fire_time"]) / 1000)
        except (KeyError, TypeError, ValueError):
            continue
        if status not in ACTIVE_STATUSES:
            continue
        if status != 2 and epoch < now - 15 * 60:  # long past and not ringing
            continue
        label = a.get("label")
        candidate = {
            "epoch": epoch,
            "status": STATUS_NAMES.get(status, "set"),
            "label": label if isinstance(label, str) else "",
        }
        if best is None or epoch < best["epoch"]:
            best = candidate
    return best


# ---- the bridge -------------------------------------------------------------


class Bridge:
    def __init__(self, cfg: Config, demo: bool = False):
        self.cfg = cfg
        self.demo = demo
        self.directory = SpeakerDirectory(cfg)
        self._lock = threading.Lock()
        self._state: dict = {"ok": False, "error": "starting", "updated": 0}

    def state(self) -> dict:
        with self._lock:
            return dict(self._state)

    def _publish(self, state: dict) -> None:
        state["updated"] = int(time.time())
        with self._lock:
            self._state = state

    def poll_once(self) -> dict:
        now = time.time()
        if self.demo:
            seven = datetime.now().replace(hour=7, minute=0, second=0, microsecond=0)
            if seven.timestamp() <= now:
                seven += timedelta(days=1)
            self._publish({"ok": True, "device": "demo", "next": {
                "epoch": int(seven.timestamp()), "status": "set", "label": "demo"}})
            return self.state()

        try:
            speakers = self.directory.speakers()
        except Exception as err:  # login or discovery problem
            self._publish({"ok": False, "error": f"speakers: {err}"[:120]})
            log(f"error: {err}")
            return self.state()

        best, best_device, answered, errors = None, "", 0, []
        for spk in speakers:
            try:
                try:
                    alarms = fetch_alarms(spk.ip, spk.token)
                except TokenRejected:
                    log(f"{spk.name}: token rejected, refreshing tokens")
                    fresh = {s.name: s for s in self.directory.speakers(force=True)}
                    spk = fresh.get(spk.name, spk)
                    alarms = fetch_alarms(spk.ip, spk.token)
            except Exception as err:
                errors.append(f"{spk.name}: {err}")
                continue
            answered += 1
            candidate = next_alarm(alarms, now)
            if candidate and (best is None or candidate["epoch"] < best["epoch"]):
                best, best_device = candidate, spk.name

        if not speakers:
            self._publish({"ok": False, "error": "no Google speakers found"})
        elif answered == 0:
            self._publish({"ok": False, "error": "; ".join(errors)[:120]})
        else:
            self._publish({"ok": True, "device": best_device, "next": best})
        for e in errors:
            log(f"error: {e}")
        return self.state()

    def run_forever(self) -> None:
        while True:
            state = self.poll_once()
            nxt = state.get("next")
            if state.get("ok"):
                when = datetime.fromtimestamp(nxt["epoch"]).strftime("%a %H:%M") if nxt else "none"
                log(f"next alarm: {when}")
            time.sleep(POLL_SECONDS)


def make_handler(bridge: Bridge):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):  # noqa: N802 (http.server naming)
            url = urlparse(self.path)
            if url.path not in ("/", "/alarm"):
                return self._send(404, {"ok": False, "error": "not found"})
            if bridge.cfg.key and parse_qs(url.query).get("key", [""])[0] != bridge.cfg.key:
                return self._send(403, {"ok": False, "error": "wrong key"})
            return self._send(200, bridge.state())

        def _send(self, code: int, body: dict) -> None:
            data = json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, fmt, *args):
            pass  # keep the console for alarm changes and errors

    return Handler


# ---- commands ---------------------------------------------------------------


def cmd_serve(cfg: Config, demo: bool) -> None:
    bridge = Bridge(cfg, demo=demo)
    threading.Thread(target=bridge.run_forever, daemon=True).start()
    server = ThreadingHTTPServer(("0.0.0.0", cfg.port), make_handler(bridge))
    key = f"?key={cfg.key}" if cfg.key else ""
    log(f"serving on port {cfg.port}. Display URL: http://<this computer's IP>:{cfg.port}/alarm{key}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


def cmd_devices(cfg: Config) -> None:
    for s in SpeakerDirectory(cfg).speakers(force=True):
        print(f"{s.name:30} {s.ip:15} {s.hardware}")


def cmd_alarms(cfg: Config) -> None:
    now = time.time()
    for s in SpeakerDirectory(cfg).speakers(force=True):
        try:
            alarms = fetch_alarms(s.ip, s.token)
        except Exception as err:
            print(f"{s.name}: {err}")
            continue
        print(f"{s.name} ({s.ip}): {len(alarms)} alarm(s)")
        for a in alarms:
            fire = datetime.fromtimestamp(float(a.get("fire_time", 0)) / 1000)
            status = STATUS_NAMES.get(int(a.get("status", -1)), "unknown")
            print(f"   {fire:%a %d %b %H:%M}  {status:9} {a.get('label') or ''}")
        print(f"   next: {next_alarm(alarms, now)}")


def cmd_token(cfg: Config) -> None:
    print(
        "Get a one-time sign-in cookie from Google:\n"
        "  1. Open a private/incognito browser window.\n"
        "  2. Go to https://accounts.google.com/EmbeddedSetup and sign in.\n"
        "     (After 'I agree' the page may keep loading. That is expected.)\n"
        "  3. Open developer tools > Application (Chrome) or Storage (Firefox)\n"
        "     > Cookies > https://accounts.google.com\n"
        "  4. Copy the value of the cookie named oauth_token (starts with oauth2_4/).\n"
        "     It works once and expires quickly, so paste it right away.\n"
    )
    username = cfg.username or input("Google account email: ").strip()
    cookie = getpass.getpass("Paste oauth_token (input hidden): ").strip()
    client = _glocaltokens()(username=username, oauth_token=cookie)
    master = client.get_master_token()
    if not master or not master.startswith("aas_et/"):
        sys.exit("Google did not return a master token. Get a fresh cookie and try again.")
    print("\nGot a master token. It gives full access to your Google account: keep it private.")
    _write_env({"GOOGLE_USERNAME": username, "GOOGLE_MASTER_TOKEN": master})
    print(f"Saved to {ENV_FILE} (owner-only file permissions).")
    print("Next: python3 nest_alarm_bridge.py cloud   (or: devices, to run the bridge here)")


def cmd_cloud(cfg: Config) -> None:
    """Sends the master token to the DayDial calendar script, which then
    refreshes the speakers' local tokens on its own every few hours."""
    if not cfg.master_token.startswith("aas_et/") or not cfg.username:
        sys.exit("No master token in .env yet. Run: python3 nest_alarm_bridge.py token")
    feed_url = cfg.feed_url or input("Calendar URL (the one the display uses, with ?key=): ").strip()
    if "?key=" not in feed_url:
        sys.exit("That URL has no ?key=... part. Use the full calendar URL from the display setup.")
    import requests  # installed with glocaltokens

    body = {"google": {"username": cfg.username, "master_token": cfg.master_token}}
    try:
        # Apps Script answers a POST with a redirect; requests follows it as a GET.
        reply = requests.post(feed_url, json=body, timeout=90).json()
    except (requests.RequestException, ValueError) as e:
        sys.exit(f"The calendar script did not answer with JSON ({e.__class__.__name__}). "
                 "Check the URL, and that the script was redeployed after the update.")
    if reply.get("ok"):
        _write_env({"DAYDIAL_FEED_URL": feed_url})
        print("Stored in your calendar script. It now refreshes the speaker tokens every 6 hours.")
        print("Speakers: " + ", ".join(reply.get("speakers", [])))
        print("The display picks them up within 2 minutes (or press BOOT).")
    elif reply.get("stored"):
        sys.exit(f"Stored, but fetching the speaker tokens failed: {reply.get('error')}\n"
                 "Open the script, choose setupNest in the function menu and press Run.")
    else:
        sys.exit(f"The calendar script refused it: {reply.get('error')}")


def _write_env(values: dict) -> None:
    lines = []
    if os.path.exists(ENV_FILE):
        with open(ENV_FILE, encoding="utf-8") as f:
            lines = [ln.rstrip("\n") for ln in f]
    for name, value in values.items():
        new = f"{name}={value}"
        for i, ln in enumerate(lines):
            if ln.split("=", 1)[0].strip() == name:
                lines[i] = new
                break
        else:
            lines.append(new)
    fd = os.open(ENV_FILE, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    os.chmod(ENV_FILE, 0o600)


def main(argv: list[str] | None = None) -> None:
    load_env_file()
    parser = argparse.ArgumentParser(description="Serve your Nest alarm to the DayDial display.")
    sub = parser.add_subparsers(dest="command", required=True)
    serve = sub.add_parser("serve", help="run the bridge")
    serve.add_argument("--demo", action="store_true", help="serve a fake 07:00 alarm")
    serve.add_argument("--port", type=int, help="override BRIDGE_PORT")
    sub.add_parser("devices", help="list Google speakers")
    sub.add_parser("alarms", help="print alarms once")
    sub.add_parser("token", help="get a master token from a browser cookie")
    sub.add_parser("cloud", help="send the master token to your DayDial calendar script")
    args = parser.parse_args(argv)

    cfg = Config.from_env()
    if getattr(args, "port", None):
        cfg.port = args.port
    if args.command == "serve":
        cmd_serve(cfg, args.demo)
    elif args.command == "devices":
        cmd_devices(cfg)
    elif args.command == "alarms":
        cmd_alarms(cfg)
    elif args.command == "token":
        cmd_token(cfg)
    elif args.command == "cloud":
        cmd_cloud(cfg)


if __name__ == "__main__":
    main()
