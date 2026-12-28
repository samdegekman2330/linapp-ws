# LinApp-WS core (`wacore`)

Native WhatsApp core for LinApp-WS. The GTK GUI spawns this binary and talks
JSON lines over stdin/stdout. Logs go to stderr only; secrets and the QR
payload are never logged.

- Messaging: [hypermeow](https://github.com/polymorfa/hypermeow) (linked-device
  QR pairing, history sync, app-state, Muse `@bot` chat incl. WASA).
- Calls: [meowcaller](https://github.com/purpshell/meowcaller) (1:1 audio +
  video; PCM s16le 16 kHz mono via `audio_in`/`audio_out`, H.264 Annex-B via
  `video_in`/`video_out`).
- Session DB + chat/message cache + media cache live in
  `$XDG_DATA_HOME/linapp-ws` (or `~/.local/share/linapp-ws`), dirs `0700`,
  files `0600`.

## Build

```sh
go build -o wacore .
./wacore --mock   # fake data, no network — for GUI development
./wacore          # real WhatsApp; scan the QR from the status event
```

## Protocol

Commands (stdin, one JSON object per line):

```json
{"cmd":"send","jid":"31612345678@s.whatsapp.net","text":"hoi"}
{"cmd":"send_attachment","jid":"...","path":"/home/sam/foto.jpg","caption":""}
{"cmd":"open_chat","jid":"..."}
{"cmd":"refresh"}
{"cmd":"resync"}
{"cmd":"chat_action","jid":"...","action":"pin|archive|mute|read","value":true}
{"cmd":"call_start","jid":"...","video":false}
{"cmd":"call_answer"} {"cmd":"call_reject"} {"cmd":"call_hangup"}
{"cmd":"call_mute","muted":true} {"cmd":"call_video","on":true}
{"cmd":"audio_in","data":"<base64 s16le 16kHz mono>"}
{"cmd":"video_in","data":"<base64 H264 Annex-B access unit>"}
{"cmd":"quit"}
```

`jid` also accepts a bare phone number (`+31612345678`), `@lid`, `@g.us`,
`@bot`, or the literal `muse` for the Muse bot chat.

Events (stdout, one JSON object per line): `status`
(`qr|connecting|connected|disconnected|logged_out|wasa-ready`, QR as
`qr_png_base64`), `chats`, `messages`, `message`, `typing`, `call`
(`calling|incoming|connecting|active|ended|error`), `audio_out`,
`video_out`, `error`, `sent`. Message `ts`/`chat ts` are unix seconds;
`media` is a local cache path ("" when not downloaded); reactions are
attached in the message `reactions` field when the target is known.

`resync` backs up session + cache to `backup-<timestamp>/` in the data dir,
logs out, wipes the session and starts fresh QR pairing.

Attachments are capped at 100 MB. Group calls are not supported yet
(1:1 only); calling the Muse bot is rejected.
