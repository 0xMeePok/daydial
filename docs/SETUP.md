# DayDial setup

Five steps, in this order: wire it, flash it, make the calendar feed, start the
alarm bridge, then enter everything in the display's setup page. The calendar
and alarm parts are independent: the display works with either one alone.

## 1. Wire it

Follow [`wiring.png`](../wiring.png). It has a numbered list of all 12 jumpers.

- The ESP32 is wide enough to cover rows b–j, so every ESP32 wire goes in
  **row a**, in the column of that pin.
- The display plugs into row j, columns 24–30, with the screen hanging over
  the top rail.
- Both rails used are the **bottom** ones. Some breadboards split each rail in
  the middle (look for a gap in the red/blue line). If yours does, add a short
  jumper across the gap.
- The photoresistor and resistor can go either way round.

Check the 3V3 and GND wires twice before plugging in USB. Don't use the VIN
pin: it carries 5 V, and the display runs on 3.3 V.

## 2. Flash the firmware

You need [PlatformIO](https://platformio.org/install): either the VS Code
extension, or the command line (`brew install platformio`, or
`pip install platformio`).

Plug the ESP32 in with a USB-C **data** cable. On macOS it shows up as
`/dev/cu.usbserial-*` or `/dev/cu.wchusbserial-*`; recent macOS versions
include the CH340 driver. Then:

```bash
cd firmware
pio run -t upload
pio device monitor
```

The screen should show "starting…" and then the setup screen.

If the upload stops at `Connecting...`: hold the **BOOT** button on the
board until the upload starts. If it fails partway, lower `upload_speed` in
`platformio.ini` to `460800`.

## 3. Calendar feed (Google Apps Script)

This small script runs in your Google account and hands today's events to the
display. The display never gets your Google password.

1. Go to <https://script.google.com> and click **New project**. Name it
   "DayDial".
2. Delete the sample code and paste in all of [`apps-script/Code.gs`](../apps-script/Code.gs).
3. Make a secret key. In the toolbar's function menu pick `makeKey`, click
   **Run**, and copy the long string it prints in the log. Paste it into
   `SECRET_KEY` near the top of the file, replacing `CHANGE-ME`, and save.
4. Pick `testFeed` and click **Run**. Google asks for permission to read your
   calendar. Allow it. (You may see "Google hasn't verified this app". It's
   your own script, so click **Advanced → Go to DayDial**.) The log should
   show today's events.
5. Click **Deploy → New deployment**. Under the gear icon choose **Web app**.
   Set **Execute as: Me** and **Who has access: Anyone**. Click **Deploy** and
   copy the **Web app URL** (it ends in `/exec`).
6. Your calendar URL for the display is that URL plus `?key=` and your secret
   key:
   `https://script.google.com/macros/s/AKfy…/exec?key=3f9c…`
   Open it in a browser. You should see `{"ok":true,…}` with today's events.

To show more calendars, add their IDs to `CALENDAR_IDS` (find them in Google
Calendar → Settings → the calendar → Integrate calendar).

If you edit the script later, use **Deploy → Manage deployments → ✏️ →
Version: New version**. That keeps the same URL. A **New deployment** gets a
new URL, which you'd then have to enter on the display again.

"Anyone" means anyone who has both the URL and the key can read that day's
events. Treat the full URL like a password.

## 4. Alarm bridge (Nest Mini)

Google has no official way to read Nest alarms. The bridge uses the speaker's
local API (the same one the Home Assistant Google Home integration uses). It
needs a computer on the same Wi-Fi that stays on, for example a Mac that
doesn't sleep, a Raspberry Pi or a home server.

Requires Python 3.12 or newer (`python3 --version`; on a Mac,
`brew install python` gives a current one).

```bash
cd bridge
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
```

**Try the bridge without Google first:**

```bash
python3 nest_alarm_bridge.py serve --demo
```

Open `http://localhost:8787/alarm` in a browser. You should see a fake 07:00
alarm. Press Ctrl-C to stop it.

**Get a master token (once):**

```bash
python3 nest_alarm_bridge.py token
```

It walks you through it: sign in at `accounts.google.com/EmbeddedSetup` in a
private browser window, copy the `oauth_token` cookie, and paste it into the
prompt. The token is saved to `bridge/.env` with owner-only permissions.

> The master token gives full access to your Google account. Keep `.env`
> private. It's in `.gitignore`, so it never gets committed. If it leaks,
> change your Google password: that revokes the token.

**Check it can see your speaker and its alarms:**

```bash
python3 nest_alarm_bridge.py devices
python3 nest_alarm_bridge.py alarms
```

If `devices` finds nothing, set `NEST_DEVICE_NAME` (the name shown in the
Google Home app) and `NEST_DEVICE_IP` in `.env`. Give the speaker a fixed IP
in your router so it doesn't change. If you have several speakers,
`NEST_DEVICE_NAME` also picks which one to read.

**Run it:**

```bash
python3 nest_alarm_bridge.py serve
```

On a Mac, allow incoming connections when the firewall asks. Find the
computer's IP address with:

```bash
ipconfig getifaddr en0
```

Your alarm URL for the display is `http://<that IP>:8787/alarm`. Check it
from your phone's browser on the same Wi-Fi. Give this computer a fixed IP in
your router too. To require a key, set `BRIDGE_KEY` in `.env` and add
`?key=<that value>` to the URL.

**Keep it running on a Mac (optional).** Save this as
`~/Library/LaunchAgents/com.daydial.bridge.plist`, replacing `/path/to` with
the real path to the `bridge` folder (it must be a full path):

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>Label</key><string>com.daydial.bridge</string>
  <key>ProgramArguments</key><array>
    <string>/path/to/bridge/.venv/bin/python3</string>
    <string>/path/to/bridge/nest_alarm_bridge.py</string>
    <string>serve</string>
  </array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>StandardOutPath</key><string>/tmp/daydial-bridge.log</string>
  <key>StandardErrorPath</key><string>/tmp/daydial-bridge.log</string>
</dict></plist>
```

Then load it:

```bash
launchctl load ~/Library/LaunchAgents/com.daydial.bridge.plist
```

Also turn on System Settings → Energy (or Battery → Options) → "Prevent
automatic sleeping when the display is off".

## 5. Set up the display

On first start the display shows **DayDial setup**.

1. On your phone, join the Wi-Fi network **DayDial-Setup**. A setup page
   should open on its own. If it doesn't, open `http://192.168.4.1`.
2. Tap **Configure WiFi** and fill in:
   - your Wi-Fi network and password (2.4 GHz only)
   - **Calendar URL**: the full URL from step 3, including `?key=…`
   - **Nest alarm bridge URL**: from step 4, or leave it empty
   - **24-hour clock**: tick it for 24 h, untick it for 12 h with AM/PM
3. Tap **Save**. The display restarts, joins your Wi-Fi and shows your day.

The setup portal closes after 5 minutes with nothing entered, and the display
restarts.

**BOOT button:** a short press syncs now. Hold it for 3 seconds to open the
setup portal again and change any setting.

## Troubleshooting

`pio device monitor` shows what the display is doing: each sync, the alarm
it received, and the light sensor reading every 15 seconds.

| What you see | What to do |
|---|---|
| Screen stays black or white | Check the VCC, GND, RST and CS wires. Make sure the display is in row j and its wires in row g of the same columns |
| Colours look like a negative | Set `kPanelInvert` to `false` in `config.h` |
| Red and blue swapped | Set `kPanelBGR` to `true` |
| Picture rotated | Change `kRotation` (0–3) |
| "Wi-Fi not connected" | Check the password, and that the network is 2.4 GHz. Hold BOOT for 3 s to re-enter it |
| "Calendar error" with "not JSON (check deploy access)" | The deployment's access isn't "Anyone", or the URL is the `/dev` test URL. Deploy again as in step 3 |
| "Calendar error" with "wrong key" | The `?key=` part doesn't match `SECRET_KEY` |
| "Calendar error" with "set SECRET_KEY in Code.gs" | Step 3.3 was skipped, or the deployment is an old version |
| Alarm shows `--:--` | The display hasn't reached the bridge yet. Open the alarm URL on your phone. If that fails, check the bridge is running, the IP and the firewall |
| Bridge log: "token rejected, refreshing tokens" | Normal once a day; it renews by itself. If it keeps happening, run `token` again |
| Brightness never changes | Watch the `light … mV` log line while covering the sensor. If the value doesn't move, check column 25 (D4, sensor, resistor). Adjust `kLdrDarkMv` and `kLdrBrightMv` to your room |
| Amber dot at the bottom | No good calendar sync for 30 minutes. The screen shows the last data it got |
| Red dot at the bottom | Wi-Fi or calendar error; the message is on screen |
