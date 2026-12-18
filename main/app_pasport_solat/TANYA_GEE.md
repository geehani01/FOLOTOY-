<p align="right">
  <a href="TANYA_GEE.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# NEX AI: xiaozhi.me voice agent

The third screen of Pasport Solat talks directly to the user's agent at
[xiaozhi.me](https://xiaozhi.me). No computer or relay is needed, only Wi-Fi.

## First use (binding)

1. Set the Wi-Fi SSID and password: `idf.py menuconfig` → **Pasport Solat**.
2. Flash, then open **NEX AI** (DOWN twice from PASPORT).
3. The screen shows `KOD AKTIF: 123 456`. At xiaozhi.me, open your agent,
   choose *Add device*, and enter the code. The screen changes to `SEDIA!`.

The binding is kept by xiaozhi.me (device MAC + a Client-Id stored in NVS
namespace `xz`), so the code appears only once.

## Controls

| Button | Action |
| --- | --- |
| Hold OK | talk; release to send |
| OK while NEX AI speaks | interrupt and ask again |
| DOWN long | new conversation |
| UP / DOWN click | other screens (the agent disconnects at once; Wi-Fi turns off after 15 s) |

## How it works

`ps_xz.c` follows the public xiaozhi device protocol (WebSocket, protocol version 1):

- HTTPS check-in to `CONFIG_PS_XZ_OTA_URL` returns the activation code, or the
  WebSocket address and token once bound. Firmware updates offered by the
  server are ignored.
- Hold OK: 16 kHz microphone → Opus (60 ms, complexity 0) → binary frames,
  between `listen start` / `listen stop` (manual mode).
- Answer: `stt` text, `tts sentence_start` text, Opus speech decoded at 16 kHz.
- MCP: the device offers the tool `self.pasport.waktu_solat`, so the agent can
  read today's JAKIM prayer times stored on the device.

Pure helpers (`xz_proto.c`) are covered by `tests/test_xz_proto.c`. The worker
task (26 KB stack), the Opus codecs and the TLS session exist only while the
screen is in use. Text from the agent is shown in ASCII; characters the pixel
font lacks appear as `?`, and emoji are dropped.
