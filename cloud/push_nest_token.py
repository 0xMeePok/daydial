#!/usr/bin/env python3
"""Sends your Google speakers' local auth tokens to the DayDial calendar feed.

Runs in GitHub Actions every 6 hours (.github/workflows/nest-token.yml), so no
computer of yours has to stay on. The display then reads alarms straight from
the speaker on your Wi-Fi with that token. Tokens only work on your home
network and change about once a day.

Environment:
    GOOGLE_USERNAME       your Google account email
    GOOGLE_MASTER_TOKEN   aas_et/... (from: python3 bridge/nest_alarm_bridge.py token)
    DAYDIAL_FEED_URL      the calendar web app URL, including ?key=...
    NEST_DEVICE_NAME      optional: only send this speaker (name in the Google Home app)
"""

from __future__ import annotations

import json
import os
import sys
import urllib.request

MAX_DEVICES = 6


def pick_devices(raw: list[dict], only: str = "") -> list[dict]:
    """Devices that have a local token, speakers first, at most MAX_DEVICES."""
    found = []
    for d in raw:
        name = (d.get("device_name") or "").strip()
        token = d.get("local_auth_token") or ""
        if not (name and token):
            continue
        if only and name.casefold() != only.casefold():
            continue
        hardware = str(d.get("hardware") or "")
        found.append({"name": name, "token": token, "hardware": hardware})
    # Speakers (Nest Mini, Home Mini, Nest Audio...) before TVs and Chromecasts.
    found.sort(key=lambda d: 0 if any(w in d["hardware"].lower() for w in ("mini", "home", "audio", "hub")) else 1)
    return found[:MAX_DEVICES]


def post(feed_url: str, devices: list[dict]) -> dict:
    body = json.dumps({"devices": devices}).encode()
    req = urllib.request.Request(feed_url, data=body, headers={"Content-Type": "application/json"})
    # Apps Script answers a POST with a redirect; urllib follows it with a GET
    # that returns the script's reply.
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.load(resp)


def main() -> None:
    env = os.environ.get
    username, master, feed = env("GOOGLE_USERNAME", ""), env("GOOGLE_MASTER_TOKEN", ""), env("DAYDIAL_FEED_URL", "")
    missing = [n for n, v in (("GOOGLE_USERNAME", username), ("GOOGLE_MASTER_TOKEN", master),
                              ("DAYDIAL_FEED_URL", feed)) if not v.strip()]
    if missing:
        sys.exit(f"missing secrets: {', '.join(missing)} (see docs/SETUP.md)")

    from glocaltokens.client import GLocalAuthenticationTokens

    client = GLocalAuthenticationTokens(username=username.strip(), master_token=master.strip())
    raw = json.loads(client.get_google_devices_json(disable_discovery=True))
    devices = pick_devices(raw, env("NEST_DEVICE_NAME", "").strip())
    if not devices:
        sys.exit("Google returned no devices with a local token. Is the speaker set up in the "
                 "Google Home app on this account? If the master token stopped working, run the "
                 "token command again.")
    for d in devices:
        print(f"found {d['name']} ({d['hardware'] or 'unknown model'})")  # never print the token

    reply = post(feed.strip(), devices)
    if not reply.get("ok"):
        sys.exit(f"calendar feed refused the tokens: {reply.get('error')}")
    print(f"stored tokens for {reply.get('saved')} device(s)")


if __name__ == "__main__":
    main()
