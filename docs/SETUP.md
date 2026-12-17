# DayDial setup

Five steps, in this order: wire it, flash it, make the calendar feed, set up
the Nest alarm, then enter your Wi-Fi in the display's setup page. Once set
up, nothing depends on a computer at home.

## 1. Wire it

Follow [`wiring.png`](../wiring.png). It has a numbered list of all 13 jumpers.

- The ESP32 is wide enough to cover rows b–j, so every ESP32 wire goes in
  **row a**, in the column of that pin.
- The one exception is wire 12, for the light sensor's pin D32 on the
  covered header. It's a short **flat** wire (a pre-cut breadboard jumper, or
  insulated solid-core wire bent flat) from 10h to 21h that lies under the
  ESP32. Put it in before the ESP32, or lift the ESP32 out, add it, and press
  the ESP32 back in over it. Wire 13 then goes from 21f to 25a.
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
   Then add a second file for the market prices: next to **Files** click
   **+ → Script**, name it `Markets`, and paste in all of
   [`apps-script/Markets.gs`](../apps-script/Markets.gs).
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

## 4. Nest alarm (runs in the cloud, no computer needed)

Google has no official way to read Nest alarms, but the speaker answers a local
API on your Wi-Fi (the one the Home Assistant Google Home integration uses).
It needs a "local token" that changes about once a day. Your calendar script
(step 3) gets a fresh one from Google every 6 hours and adds it to the feed.
The display picks it up with the calendar, finds the speaker on your Wi-Fi and
asks it for the next alarm. No computer has to stay on.

**One-time: get a master token and hand it to your script.** This is the only
part that needs a computer, and only once. In a terminal, in this repo:

```bash
cd bridge
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python nest_alarm_bridge.py token
.venv/bin/python nest_alarm_bridge.py cloud
```

Requires Python 3.12 or newer. `token` walks you through it: sign in at
`accounts.google.com/EmbeddedSetup` in a private browser window, copy the
`oauth_token` cookie and paste it into the prompt. It saves the master token in
`bridge/.env`. `cloud` asks for your calendar URL (the full URL from step 3,
including `?key=`), sends the master token to your script once, and lists the
speakers it found.

If `cloud` says "Stored, but fetching the speaker tokens failed" with a
permission error, open the script, choose **setupNest** in the function menu
and press **Run**. Google asks you to allow two more permissions, "Connect to
an external service" and "Allow this application to run when you are not
present": tick both. The log then lists your speakers, and a 6-hour timer is
set up.

> The master token gives full access to your Google account. It's stored in
> `bridge/.env` (readable only by you) and in your script's properties, which
> only your Google account can see. The script never returns it. If it ever
> leaks, change your Google password: that revokes it.

Open your calendar URL in a browser: it now ends with a `"nest"` section. If
the master token stops working, the feed drops that section after 36 hours and
the display shows `--:--`; run `token` and `cloud` again.

**On the display** leave **Nest speaker** empty: it finds the speaker by
name on your Wi-Fi. If that doesn't work on your router, enter the speaker's
IP address instead (Google Home app → the speaker → Settings → Device
information), and give it a fixed IP in your router.

### Alternative: a bridge on a computer at home

`bridge/nest_alarm_bridge.py serve` does the same job from a computer that
stays on (Mac, Raspberry Pi, NAS). Run the `token` command, answer Y to save it
to `bridge/.env`, then `.venv/bin/python nest_alarm_bridge.py serve` and enter
`http://<computer IP>:8787/alarm` as the display's **Nest speaker** setting.
`serve --demo` serves a fake 07:00 alarm for testing.

## 5. Set up the display

On first start the display shows **DayDial setup**.

1. On your phone, join the Wi-Fi network **DayDial-Setup**. A setup page
   should open on its own. If it doesn't, open `http://192.168.4.1`.
2. Tap **Configure WiFi** and fill in:
   - your Wi-Fi network and password (2.4 GHz only)
   - **Calendar URL**: the full URL from step 3, including `?key=…`
   - **Nest speaker**: leave it empty (or the speaker's IP, see step 4)
   - **24-hour clock**: tick it for 24 h, untick it for 12 h with AM/PM
3. Tap **Save**. The display restarts, joins your Wi-Fi and shows your day.

The setup portal closes after 5 minutes with nothing entered, and the display
restarts.

**BOOT button:** a short press syncs now. Hold it for 3 seconds to open the
setup portal again and change any setting.

## Troubleshooting

Serial logging is off in the normal build. To see what the display is doing
(each sync, the alarm it received, the number of prices, and the light sensor
reading every 15 seconds), flash the logging build and open the monitor:

```bash
cd firmware
pio run -e esp32dev-log -t upload
pio device monitor
```

Flash the normal build (`pio run -t upload`) again when you're done.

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
| Alarm shows `--:--` | Check the serial log for a `Nest:` line. "no token in the feed yet": run `cloud` (step 4), then **setupNest** if it asks. "speaker not found": enter the speaker's IP as the Nest speaker setting. "token rejected": the script's 6-hour timer has stopped; run **setupNest** in the script |
| `setupNest` fails with a Google login error | The master token stopped working (for example after a password change): run `token` and `cloud` again |
| Brightness never changes | Watch the `light … mV` log line while covering the sensor. A value stuck at about 3150 mV means the sensor pin is tied to 3.3 V: check that the 10 kΩ resistor's legs are in 25d and 29d (not 30d) and wire 13 is in 25a. A startup warning that GPIO32 looks unconnected means wire 12 isn't seated in 10h and 21h, or wire 13 isn't in 21f. Adjust `kLdrDarkMv` and `kLdrBrightMv` to your room |
| No prices page | Open the calendar URL: it should end with a `"markets"` section. If not, check that `Markets.gs` is in the script project and deploy a new version. The script's **Executions** page shows which price source failed |
| Amber dot at the bottom | No good calendar sync for 30 minutes. The screen shows the last data it got |
| Red dot at the bottom | Wi-Fi or calendar error; the message is on screen |
