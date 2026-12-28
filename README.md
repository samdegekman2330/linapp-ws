# LinApp-WS

An unofficial, native Linux client for WhatsApp, built for Arch Linux,
Debian and Ubuntu. No Electron, no browser tab in a trench coat, and no
bridge or relay server: the app talks to WhatsApp directly from your
machine as a linked device, the same way WhatsApp Web does.

The interface is GTK4 + libadwaita, so it looks and behaves like a proper
GNOME application. The WhatsApp protocol side is a small Go core
(`wacore`, based on hypermeow/meowcaller) that the GUI spawns as a child
process and talks to over a JSON-lines protocol on stdin/stdout. Both
parts live in this repository and ship together; there is nothing extra
to host or keep running.

## Features

- **QR pairing** as a linked device, straight from the app.
- **Chat list and history**, with live incoming messages.
- **Send text messages and attachments** (images, documents, etc.).
- **Muse (@bot) chats** work too — messaging the Muse bot from the
  desktop, including the WASA flow, is supported like any other chat.
  (Calling the @bot is not possible; that is a WhatsApp-side limitation.)
- **1:1 audio and video calls**, implemented on top of meowcaller.
  Calls are the newest and roughest part of the app — they work, but
  expect the occasional hiccup, and group calls are not supported yet.
- **Microphone, speaker and camera selection** in settings.
- **English by default, Dutch optional** — switch the interface language
  in settings.

Not (yet) supported: group calls, status/stories, channels, and anything
else that is not listed above. This is a young project; if something
breaks, a bug report with terminal output helps a lot.

## Requirements

- A Linux desktop with GTK4 and libadwaita (Arch, Debian and Ubuntu are
  the tested targets; other distros with recent enough libraries should
  work too).
- **Go 1.26 or newer** to build the core (`core/go.mod` is the source of
  truth for the exact version).
- **CMake** and a C/C++ compiler to build the GUI.
- Development packages for GTK4, libadwaita, json-glib and GStreamer,
  plus GStreamer plugins and PipeWire at runtime for calls.

`./setup_dev.sh` installs the system packages for Arch and
Debian/Ubuntu. Go is deliberately not installed by that script — install
a current Go from [go.dev](https://go.dev/dl/) or your distro's package
manager (check the version; distro packages are often too old).

### Packages by distro

Arch Linux:

```sh
sudo pacman -S --needed base-devel cmake gtk4 libadwaita gstreamer \
    gst-plugins-base gst-plugins-good gst-plugins-bad pipewire
```

Debian / Ubuntu:

```sh
sudo apt update
sudo apt install -y build-essential cmake libgtk-4-dev libadwaita-1-dev \
    libjson-glib-dev libgstreamer1.0-dev \
    libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good \
    gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly pipewire
```

## Building

```sh
git clone https://github.com/samdegekman2330/linapp-ws.git
cd linapp-ws
./setup_dev.sh   # system packages (Arch / Debian / Ubuntu)
./build.sh       # builds the Go core, then the GUI
./build/linapp-ws
```

`build.sh` does two things: it builds the core with
`cd core && go build -o wacore .`, then configures and builds the GUI
with CMake into `build/`, and places the `wacore` binary next to the
GUI binary in `build/` so the app can find it. If a tool or library is
missing, the script stops early and tells you what to install.

### Running

```sh
./build/linapp-ws
# or, from inside the build directory:
cd build && ./linapp-ws
```

Two environment variables are useful while hacking on the app:

- `LINAPP_MOCK=1 ./build/linapp-ws` — mock mode: the GUI runs against
  fake data with no core process and no WhatsApp connection. Handy for
  UI work.
- `LINAPP_CORE=/path/to/wacore ./build/linapp-ws` — use a specific core
  binary instead of the one next to the GUI executable.

## Pairing

On first launch the app shows a QR code. On your phone, open WhatsApp →
**Settings → Linked devices → Link a device** and scan it. The app then
syncs your chats and stays linked, like WhatsApp Web. You can unlink it
again from the same screen on your phone at any time.

## Data locations

Everything stays on your machine, under `~/.local/share/linapp-ws/`:

- the linked-device **session** (stored with `0600` permissions — treat
  it like a password; anyone with this file can act as your linked
  device),
- the local message/contact database,
- downloaded media and other cache files.

Deleting that directory logs the app out completely (you will need to
scan the QR code again, and you may also want to remove the linked
device on your phone).

## Repository layout

```
src/          GTK4/libadwaita GUI
core/         Go core (wacore): hypermeow + meowcaller, JSON-lines protocol
third_party/  third-party license texts and the dependency list
build.sh      build core + GUI
setup_dev.sh  install system build dependencies
```

The GUI and the core only communicate through the JSON-lines protocol
between them, so either side can be worked on (or replaced) without
touching the other.

## History

LinApp-WS started in March 2026 as a GTK interface mockup — a window, a
chat list, and not much else. It has since been turned into a working
client with a real protocol core, real chats and real calls.

## License

LinApp-WS is free software, licensed under the GNU General Public
License, version 3 or (at your option) any later version — see
[LICENSE](LICENSE). Third-party components and their licenses are
listed in [third_party/THIRD_PARTY.md](third_party/THIRD_PARTY.md); the
GPL-3.0-licensed libsignal-protocol-go in the core is the reason the
project as a whole is GPL-3.0-or-later.

## Disclaimer

LinApp-WS is an **unofficial** client. It is not affiliated with,
endorsed by, or sponsored by WhatsApp LLC or Meta Platforms, Inc.
WhatsApp is a trademark of Meta Platforms, Inc.

Using an unofficial client carries risk: WhatsApp's terms of service do
not provide for third-party clients, and accounts using them can in
principle be restricted or banned. Use it at your own risk, ideally not
on an account you cannot afford to lose.

This project was built with the help of Muse (Meta AI). That does not
imply any affiliation with, or endorsement by, Meta — the same goes for
the Muse @bot support mentioned above, which is just a chat like any
other.
