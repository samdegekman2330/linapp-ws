# Third-party dependencies

Go dependencies are **not vendored**; they are fetched by the Go
toolchain (`go mod download`) at the exact versions pinned in
`core/go.mod` / `core/go.sum`. Each module ships its own license file in
the module cache. System libraries (GTK, libadwaita, GStreamer) are
dynamically linked from the user's distribution and are not bundled.

## Go core (`core/`)

Direct dependencies:

| Module | License |
|---|---|
| github.com/polymorfa/hypermeow (whatsmeow fork) | MPL-2.0, with MIT-licensed additions |
| github.com/purpshell/meowcaller | MIT |
| modernc.org/sqlite | BSD-3-Clause (SQLite itself: public domain) |
| google.golang.org/protobuf | BSD-3-Clause |
| github.com/skip2/go-qrcode (QR code generation) | MIT |

Notable transitive dependencies:

| Module | License |
|---|---|
| github.com/polymorfa/libsignal-protocol-go | **GPL-3.0** |
| go.mau.fi/util | MPL-2.0 |
| github.com/pion/* (datachannel, dtls, sctp, transport, opus, …) | MIT |
| github.com/rs/zerolog | MIT |
| github.com/coder/websocket | ISC |
| github.com/cloudflare/circl | BSD-3-Clause |
| golang.org/x/{crypto,net,sync,sys,text,exp} | BSD-3-Clause |
| modernc.org/{libc,mathutil,memory,…} | BSD-3-Clause |
| github.com/hajimehoshi/go-mp3 | Apache-2.0 |
| github.com/google/uuid | BSD-3-Clause |

Because libsignal-protocol-go is GPL-3.0 and is linked into the core
binary, distributed binaries of this project must be offered under
GPL-3.0-or-later with corresponding source. That is the reason this
project as a whole is GPL-3.0-or-later. MPL-2.0, MIT, BSD and Apache-2.0
components are all compatible with that.

Full license texts in this directory:

- `LICENSE-MPL-2.0-hypermeow.txt` — Mozilla Public License 2.0
  (hypermeow)
- `LICENSE-MIT-meowcaller.txt` — MIT License (meowcaller)

The GPL-3.0 text is the project `LICENSE` at the repository root.

## System libraries (GUI)

These are provided by the distribution and dynamically linked; they are
not included in this repository:

| Library | License |
|---|---|
| GTK4 | LGPL-2.1-or-later |
| libadwaita | LGPL-2.1-or-later |
| GLib / GObject / Gio | LGPL-2.1-or-later |
| json-glib | LGPL-2.1-or-later |
| GStreamer and plugins | LGPL-2.1-or-later (some plugin sets vary; check your distro's packages) |
| PipeWire | MIT (libraries) / LGPL-2.1-or-later (parts) |
