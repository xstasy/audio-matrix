# Headset battery and microphone

[Mixer guide](guide.md#mixer) · [Shortcuts and controllers](controllers.md) · [Source build](development.md)

Choose the headset as **A0** or **A1**. The battery icon beside that output fills in proportion to the reported charge. Hover over it for the exact percentage and charging status when available. Each output follows its own USB device. If the device stops reporting a valid level, the icon disappears.

The battery icons, output buttons and ChatMix controls share the same narrow spacing. In a narrow window, paired battery icons stack vertically. Hover over either battery to see both percentages. The battery fill and charging bolt use the current theme’s accent. Changing levels leave the crossfader in place.

- **Audeze Maxwell** normally refreshes its level every 30 seconds while the window is visible. A lightning bolt marks USB-C charging below 100%. At 100% the bolt disappears and the tooltip says **Fully charged**. Audio Matrix infers power from a direct USB data connection to this computer, even when playback goes through a matching wireless receiver. It cannot detect a wall charger or charge-only cable. If several matching devices make the pairing ambiguous, the wireless output omits the charging status.
- **Arctis Nova Pro Wireless, Nova Elite and Nova Pro Omni** show the headset first and the spare in the base charger second. The battery icon shows the headset charge. The base station icon with a display and round dial shows the spare. An empty charger and a completely flat spare can both report zero, so that reading stays hidden.
- **Arctis GameBuds** show the left and right earbuds in that order. Each battery icon keeps its **L** or **R** marker, even when only one earbud reports a level. The charging case is excluded.

## Voice Mic

Choose the headset input under **Mic** and select **Voice Mic** in the app using your microphone. Only the headset feeding Voice Mic controls its mute. You can listen through a different device. A separate desk mic keeps its own mixer controls.

- Moving the headset switch to mute also mutes Voice Mic. The mixer shows **Muted on headset** and blocks software unmute while the switch stays muted.
- **Releasing the switch unmutes Voice Mic**, even if you had previously muted it in the mixer. The controller must observe both positions on the same connection.
- At startup and after reconnecting, a muted reading immediately mutes Voice Mic. An unmuted or missing first reading leaves the software mute unchanged. Losing contact with the headset clears the hardware lock and preserves software mute.
- Mixer controls, shortcuts and controllers change software mute only. Audio Matrix never sends mute commands to the headset.

While another app is using Voice Mic, the visible **Mic** strip pulses in the theme’s mute color if it detects speech during software mute. The mixer follows PipeWire links through effects such as EasyEffects to the recording app. Filters and meters alone leave the warning off. The mixer receives a local activity signal from the voice processor, keeps Voice Mic muted and opens no extra recording stream. A hardware mute suppresses the reminder. Speech detection can miss quiet words or respond to other voices.

The resident controller keeps tracking mute with the window closed. On desktops with a system tray, a red crossed microphone means muted. After unmuting, a green microphone appears for ten seconds before the application icon returns. Hover for the current state or click to open the mixer.

## Maxwell dongle recovery

**Settings → Audio Recovery → Automatically reset unresponsive Maxwell dongles** is enabled by default. It applies while Audio Matrix monitors a Maxwell receiver for the selected microphone or a visible headphone output.

After three consecutive silent checks, Audio Matrix asks the receiver itself for its firmware version. A reply rules out a reset even when the headset is asleep or out of range. A busy device, failed request or uncertain PipeWire state also prevents a reset.

Audio Matrix waits for calls, recordings and screen shares to end and checks again before resetting. Other playback can briefly drop out. Recovery resets only the matched receiver and leaves the audio services running. It tries once per outage and requires a fresh headset reading at least a minute after the attempt before it can try again. If the dongle still fails to respond, a physical replug may be necessary.

Recovery applies to wireless receivers with vendor `3329` and product `4b18`, `4b19`, `4b28`, `4b29`, `4ba8` or `4ba9`. Direct USB headset connections and Arctis devices are excluded. The single status check below never resets a device.

## USB protocol coverage

These are the USB vendor and product IDs the helper recognizes. Bluetooth-only connections are outside this list. Model names group variants sharing a protocol.

| Headset | Vendor | Product IDs (hex) | Battery | Mic switch |
| --- | --- | --- | --- | --- |
| Audeze Maxwell | `3329` | `4b18`, `4b19`, `4b1a`, `4b1e` | Percent | Polled |
| Audeze Maxwell 2 and 2 ANC | `3329` | `4b28`, `4b29`, `4b2a`, `4b2e`, `4ba8`, `4ba9` | Percent | Polled |
| Arctis 1 Wireless | `1038` | `12b3`, `12b6`, `12d0`, `12d2` | Percent | Polled |
| Arctis 7 | `1038` | `1260`, `12ad` | Percent | Polled |
| Arctis 7+, 7P+, 7X+ | `1038` | `220e`, `2236`, `2212`, `2216` | 25% steps | — |
| Arctis 9 | `1038` | `12c2` | — | Polled |
| Arctis Pro Wireless | `1038` | `1290` (control), `1294` (audio) | 25% steps | — |
| Arctis Nova 3 Wireless | `1038` | `2269`, `226d` | Percent | Polled and events |
| Arctis Nova 4 | `1038` | `12f2`, `12f6` | 25% steps | — |
| Arctis Nova 5 Wireless | `1038` | `2232`, `2253`, `2264` | Percent | — |
| Arctis Nova 7 and 7P | `1038` | `2202`, `227a`, `223a`, `2206`, `2258`, `220a` | 25% steps | — |
| Arctis Nova 7 Gen 2 protocol | `1038` | `227e`, `229e`, `2298`, `22a1`, `22a5`, `22ad`, `22a7`, `22ab`, `22a9` | Percent | Polled and events |
| Arctis Nova Pro Wireless | `1038` | `12e0`, `12e5`, `225d` | Headset and spare, 9 levels | Polled |
| Arctis Nova Elite and Nova Pro Omni | `1038` | `2244`, `2270`, `2272`, `2290` | Headset and spare, percent | Polled and events |
| Arctis GameBuds dongle | `1038` | `230a`, `2317` | Per earbud | Events only |

Arctis 9 reports raw battery measurements without a known percentage scale. A direct GameBuds connection needs a switch event before Audio Matrix knows the mute position. Devices with a dash in the switch column still support manual software mute.

If Linux Arctis Manager’s **Next** service is already running, the helper reads its session D-Bus status. The manager combines device data, so the helper accepts it only when a single supported Arctis receiver is present and its product ID matches the manager’s primary device. Otherwise it withholds the readings. Without the service, the helper can query individual receivers directly.

**Validation.** The Arctis tests exercise packet and daemon fixtures against the device layouts in Linux Arctis Manager 3.0.0-rc1. Physical Arctis units still need verification. A Maxwell receiver with ID `3329:4b28` returned battery and switch readings after a replug. The recovery tests simulate an outage and leave working USB devices untouched.

## Check a headset from a source build

Run these commands as your desktop user from the source checkout. See [Development](development.md) for build dependencies.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target audio-matrix-helper
cat /proc/asound/cards
```

Find the number at the start of the headset’s ALSA card entry. For card **2**, run

```sh
cat /proc/asound/card2/usbid
build/audio-matrix-helper headset 2
```

Use the current card number in both commands. It can change when USB devices reconnect. The first command shows the audio device’s vendor and product IDs. The second makes a single read-only status check. It sends status requests without changing device settings, recording audio or changing Voice Mic.

An example result is `{"level":72,"muted":true}`. A Maxwell on USB power also reports `"usbPowered":true`. Compatible Arctis stations use `dock` for the spare percentage. GameBuds use `left` and `right`. Missing fields mean the corresponding reading was unavailable. An empty `{}` is an unknown state, so check that the headset is awake, paired and in range. An error opening `/dev/hidrawN` can indicate missing device permissions.

## Optional host access

Direct queries require permission to send a request and read the reply through HID. If your desktop user already has access, skip this step. On a system using udev and systemd-logind, an administrator can add a rule in `/etc/udev/rules.d/70-audio-matrix-headset.rules` for your exact device. For a Maxwell receiver with ID `3329:4b18`, use

```udev
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="3329", ATTRS{idProduct}=="4b18", TAG+="uaccess"
```

For another supported device, replace both four-digit values using the table. Use `1038:1290` for the Arctis Pro Wireless control interface. The rule grants the active local session access to the matching device’s HID nodes. Keep both IDs in the rule and run Audio Matrix as your normal user.

Automatic Maxwell recovery also needs read and write access to the receiver’s USB device node. If necessary, add this second rule using the exact wireless receiver ID on your system.

```udev
SUBSYSTEM=="usb", ENV{DEVTYPE}=="usb_device", ATTR{idVendor}=="3329", ATTR{idProduct}=="4b18", TAG+="uaccess"
```

After saving the file, reload rules with `sudo udevadm control --reload-rules`. The rule applies the next time the device connects. Check the ALSA card number again before repeating the diagnostic.
