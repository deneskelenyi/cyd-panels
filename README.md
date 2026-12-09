# CYD Twin Panel

Two "Cheap Yellow Display" ESP32 boards running as Home Assistant control
panels, plus the graveyard of bring-up sketches it took to get there.

| | Big panel | Mini panel |
|---|---|---|
| Board | ESP32-3248S035C clone ([Amazon B0C5DB6RHM](https://www.amazon.com/dp/B0C5DB6RHM)) | ESP32-2432S028R in case ([Amazon B0FB3DBNTN](https://www.amazon.com/dp/B0FB3DBNTN)) |
| Display | ST7796, 480x320 | ILI9341, 320x240 |
| Touch | GT911 capacitive | XPT2046 resistive |
| Sketch | `cyd_ha_buttons/` | `cyd2_demo/` |
| USB device | `/dev/cu.usbserial-11230` | `/dev/cu.usbserial-11210` |

Both panels render the same `pages.json` button config (served by Home
Assistant, cached on the device), drive the onboard RGB LED as a connectivity
status light, and auto-dim their backlight from the onboard light sensor.

## Pin maps

### Big panel (3.5", ESP32-3248S035C clone) — `cyd_ha_buttons`

| Function | GPIO | Notes |
|---|---|---|
| TFT MISO / MOSI / SCLK | 12 / 13 / 14 | HSPI, 40 MHz |
| TFT CS / DC | 15 / 2 | |
| TFT reset | — | tied to the ESP32 reset pin |
| Backlight | 27 | active-high, LEDC PWM (ambient auto-dim) |
| GT911 touch SDA / SCL | 33 / 32 | I2C via TAMC_GT911 library |
| GT911 INT / RST | 21 / 25 | |
| RGB LED R / G / B | 4 / 16 / 17 | active-low, LEDC PWM (duty 255 = off) |
| Light sensor (LDR) | 34 | dark = high reading (~950 covered, 0 bright) |
| DHT11 temp/humidity | 22 | |
| Haptic exciter (on speaker amp out) | 26 | surface exciter glued to the back |
| SD slot CS | 5 | parked high, slot unused |

### Mini panel (2.8", ESP32-2432S028R) — `cyd2_demo`

| Function | GPIO | Notes |
|---|---|---|
| TFT MISO / MOSI / SCLK | 12 / 13 / 14 | HSPI (display must use `ILI9341_DRIVER`, not `_2`) |
| TFT CS / DC | 15 / 2 | |
| TFT reset | — | tied to the ESP32 reset pin (TFT_eSPI28 config says 4; see quirks) |
| Backlight | 21 | active-high, LEDC PWM (ambient auto-dim). NOT 27 like the classic CYD |
| Touch CS / CLK / DIN / DOUT / IRQ | 33 / 25 / 32 / 39 / 36 | XPT2046 on its own VSPI bus, driven in-sketch |
| RGB LED R / G / B | 4 / 16 / 17 | active-low. G/B on LEDC; **red on software PWM** (see quirks) |
| Light sensor (LDR) | 34 | front of board, next to the display |
| Speaker / amp out | 26 | haptics not ported yet |
| Free header pins | 27, 22, 35 | CN1: GND/27/3V3 (+22); P3: GND/35/22/21. 35 is input-only; 21 is the backlight — use **GPIO 27** for the DHT11 |

XPT2046 note: control bytes must use power-down mode `PD=01`
(`0xB1/0xC1/0x91/0xD1`); reading with `PD=00` gives phantom presses.

## Repository layout

- `cyd_ha_buttons/` — the 3.5" panel: button grid (pages.json-driven), power
  sparklines, RGB color modal, haptic effect pages, board status page
- `cyd2_demo/` — the 2.8" panel: same pages.json, resistive-touch handling,
  RGB modal, board status page, Utils page (touch recalibration + LED setter)
- `pages.schema.json` / `pages.example.json` — config schema and example
- `gen_secrets.sh` — generates a sketch's `secrets.h` from `.env`
- `cyd_*/`, `cyd2_*probe/` — one-off bring-up and diagnostic sketches, kept
  for reference (backlight finder, touch probers, pin scanner, ...)

## Build & flash

```sh
CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
FQBN="esp32:esp32:esp32"

# secrets: .env holds WIFI_SSID/WIFI_PASSWORD/HA_URL/HA_TOKEN (gitignored)
./gen_secrets.sh cyd_ha_buttons
./gen_secrets.sh cyd2_demo

# the 3.5" sketch needs its entity fallback table (real one is gitignored):
cp cyd_ha_buttons/entities.example.h cyd_ha_buttons/entities.h

"$CLI" compile --fqbn "$FQBN" --board-options UploadSpeed=460800 <sketch_dir>
"$CLI" upload  -p /dev/cu.usbserial-XXXXX --fqbn "$FQBN" \
               --board-options UploadSpeed=460800 <sketch_dir>
```

Gotchas:

- **Always `UploadSpeed=460800`** — 921600 bricked uploads on both CH340s.
- **Two TFT_eSPI library copies.** The shared `TFT_eSPI` is configured for the
  3.5" ST7796; a renamed clone `TFT_eSPI28` holds the 2.8" ILI9341 config.
  The 2.8" sketches include `<TFT_eSPI28.h>`. Do not merge them back.
- Defining `BRINGUP` in `cyd2_demo.ino` compiles a plain color-cycle display
  test (no touch/WiFi) for isolating display problems.

## Configuration

`pages.json` is the single source of truth for both panels. Serve it from
Home Assistant at `/local/cyd/pages.json`
(`config/www/cyd/pages.json` on the HA host). Schema and example live in
`cyd_ha_buttons/`. The device caches the last good copy in LittleFS and
re-polls every 60s; the Board page has a **Reload** card for on-demand
refetch.

Per page: 4x3 grid, top-right cell is always the pager (page n/m, HA status
dot). Cell types: plain entity toggle, `"type": "power"` (W readout + 24h
sparkline), and RGB lights automatically get a color/brightness modal. One
button can drive two entities via `"entity2"`.

## Operations

- **Touch recalibration** (2.8"): hold a touch during boot, or tap
  Calibrate on the Utils page.
- **RGB LED white balance** (2.8"): serial command `mix <r> <g> <b>`
  (0-100 per channel) — applied live, forced to white so you see the mix,
  and persisted to `/ledmix.cfg`. Current tuned values: 35/75/70.
- **RGB LED status colors** (both): green = HA reachable, red = HA down,
  orange = WiFi down, plus a brief blue flash on touch. The 2.8" LED lives
  on the back of the board.

## Known quirks (learned the hard way)

- **GPIO 4 ignores LEDC** on the 2.8" board: `ledcWrite` to pin 4 never
  reaches the pin (attach "succeeds" silently; green/blue on 16/17 work).
  Red runs on a 100 Hz software PWM in a hardware timer instead.
- The 2.8" red die is far more efficient than G/B — at equal duty, white is
  pink. Hence the per-channel balance above.
- The 2.8" TFT_eSPI28 config defines `TFT_RST 4`; the real reset is tied to
  the ESP32 reset line, so GPIO 4 gets a harmless boot-time pulse. Left as-is
  since everything works.
- Lowest haptic frequencies (2-17 Hz on the 3.5" haptic pages) reboot the
  board — the exciter's load at those frequencies browns out the supply.
- Opening the USB serial port toggles DTR and reboots these boards; capture
  boot logs by holding the port open across an esptool reset.

## Privacy

Safe for a public repo: `.env` and `secrets.h` are gitignored, the real
`cyd_ha_buttons/entities.h` (your HA entity IDs) is untracked — only the
sanitized `entities.example.h` ships. Review `pages.example.json` before
committing changes to it.
