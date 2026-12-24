# TallyStick

A hub-free WiFi tally light for OSEE GoStream switchers, running on M5StickC-family sticks.
The stick talks straight to the switcher. No hub, computer or cloud.

It only reads from the switcher. It never sends a control command.

| Screen | Meaning |
|---|---|
| Red, LIVE | On program, in an on-air PIP / key / MultiSource, or part of an auto transition |
| Green, PREVIEW | On preview |
| Black, STANDBY | Connected, camera not in use |
| Dark blue | No tally: NO WIFI, FINDING OSEE or NO SWITCHER |

## Hardware

One firmware file for all of these:

| Stick | Status |
|---|---|
| M5StickC Plus | Tested |
| M5StickC Plus2 | Tested. Can't sense USB power, so it always counts as running on battery |
| M5StickC | Should work, not tested |

Tested with a GoStream Duet 8 ISO (reports firmware 2.1.0). Other GoStream models use the same protocol but are untested.

## Install

Plug the stick into a computer and open **[zacstudios.github.io/TallyStick](https://zacstudios.github.io/TallyStick/)**
in Chrome or Edge, then press Install. This replaces whatever is on the stick.

Or build it yourself with [PlatformIO](https://platformio.org): `pio run -t upload`

After that, updates can be installed from the stick's web page.

## Set up WiFi

The stick and the switcher must be on the same network. A repeater or second router in between can block the connection.
Only 2.4 GHz WiFi works.

- **First stick:** scan the QR code on its screen with a phone, tap your network and type the password.
- **More sticks:** on a working stick's web page press **Share WiFi**, then turn on the new stick. If both show the
  same 4-digit code, press the front button on the working one. The new stick takes the next camera number.
- **No typing:** on the WiFi page, choose a screenshot or photo of your network's WiFi QR code and it fills in the
  name and password. If your phone's WiFi pop-up won't open photos, open `192.168.4.1` in its browser instead.
- **Change later:** web page, **Change WiFi**. Or hold the side button for 3 seconds. The last 4 networks are remembered.

## Buttons

- **Front (M5):** hold to choose the camera, then tap for the next number. Saves after 3 seconds. When a message is showing, tap to mark it as seen.
- **Side:** tap for brightness. Hold 3 seconds for WiFi setup.

## Web page

Open the IP address shown at the bottom left of the screen. There is no password: anyone on the same WiFi can change settings.

- All 8 cameras live, and tap to choose this light's camera
- **All lights:** `/all` shows every TallyStick on this WiFi, with its camera, tally, battery and signal, and can
  change its camera. **Update all** makes every stick check for a new version and ask on its own screen: front
  button for yes, side button for not now. Works from any stick.
  **Message to operators** puts a short text on one stick or all of them. It fills the screen in standby and only uses a
  strip at the bottom on LIVE and PREVIEW. Networks that keep devices apart (guest WiFi) hide the others
- **Use phone as tally:** `/tally?cam=3` turns a phone into a tally light
- **Flash this light:** shows which stick you are setting up
- **Going live:** the screen flashes for a second and a half, then stays red. Can also beep (off at first, because
  microphones may pick it up; not on the original M5StickC, which has no buzzer)
- Screen name, brightness, dim in standby, LED, upside-down mounting, power saving
- **Check for updates:** looks at this project's GitHub page. The stick also looks once after starting and once a day.
  Nothing installs until you press Install and then the front button. Tally keeps running during the download, which
  takes under a minute. The stick waits until its camera is off air before restarting.

## Develop

    python3 tools/fake_osee.py                      # simulated switcher
    pio run -e test_listen -t upload                # bench build: approves updates and sharing by itself
    python3 tools/fake_osee.py --connect STICK_IP   # drive a bench build
    pio run -e test_update -t upload                # bench build: logs tally gaps and memory during an update
    tools/release.sh                                # build and publish a release

Never put a `test_` build on a light you use.

Uploads run at 115200 baud because one of the test sticks fails above that.

## Credits

Protocol details came from the [Bitfocus Companion GoStream module](https://github.com/bitfocus/companion-module-osee-gostream-series)
and [vortecguy/gostream-duet-controller](https://github.com/vortecguy/gostream-duet-controller).
WiFi QR codes are read with [jsQR](https://github.com/cozmo/jsQR) (Apache 2.0).
Not affiliated with OSEE or M5Stack.
