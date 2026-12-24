# Guitar Lab on a home LAN (Windows)

The desktop shortcut still starts Guitar Lab on this PC only (`http://localhost:8000`). Phone companion needs the studio reachable from the phone on the same Wi-Fi.

Nothing is uploaded to the internet. The engine, songs and takes stay on this computer.

## Start LAN mode

1. Install Guitar Lab as usual (`windows\install.bat`).
2. Double-click **`windows\start-lan.bat`** for HTTP, or **`windows\start-lan-https.bat`** if the phone will record (microphone).
3. Allow Python through Windows Firewall when asked, or add an inbound rule for TCP port 8000 on Private networks.
4. The window prints addresses such as `http://192.168.1.20:8000`. On the TV/PC browser, open that address (or keep `http://localhost:8000` on the PC).
5. In the studio, open **Phone companion → Show pairing code**.
6. On the phone, scan the QR or open `http://192.168.1.20:8000/?phone=1` and enter the code.

Keep the Guitar Lab window open. Close it to stop the server.

### HTTPS (phone microphone and install)

Phone browsers only allow `getUserMedia` (and a reliable PWA install) on HTTPS, except on localhost.

`start-lan-https.bat` creates a self-signed certificate under `guitar-lab\.cache\lan\` (Git for Windows includes OpenSSL). On the phone, open the `https://` address and accept the warning once.

HTTP LAN mode is enough to use the phone as a **remote** (play, pause, loop, speed, sections) while the TV shows the play-along highway.

## What the phone can do

- **Studio on the phone:** the main page is laid out for a small screen: upload or paste a song/tab, read tab and notation, play, record a take, review results. Add to Home Screen after opening the HTTPS address.
- **Remote:** pair with the TV session. Start / pause / stop, loop bars, change speed, pick a verse/chorus lesson. The EasySMX / XInput pad on the PC still works.
- **Microphone:** record on the phone and send the take to the PC session. The TV can keep playing the current bars. Review uses the same take check as a take recorded on the PC.

Live highway scoring still listens to the PC microphone or amp. The phone records a take for review; it does not replace the TV's live pitch listener.

## Gamepad

A select, B back, Start pause — unchanged. Pairing a phone does not disable the pad.

## If the phone cannot connect

- Phone and PC must be on the same Wi-Fi (not a guest network that isolates clients).
- Use the LAN address, not `localhost`, on the phone.
- Start with `start-lan.bat` / `start-lan-https.bat`. The normal shortcut stays bound to this computer only.
- Windows Firewall: allow inbound TCP 8000 for Private networks.
- If the pairing code expired, show a new code on the TV.

## Command line

```bat
windows\start.bat
windows\start.bat -Lan
windows\start.bat -Lan -Https
```
