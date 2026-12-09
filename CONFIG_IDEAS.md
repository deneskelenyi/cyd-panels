# Configurable buttons without recompiling

Brainstorm answer, saved here so it doesn't scroll away (asked twice so far).

**Skip sqlite** — there's no SQLite on an ESP32 and you'd be building plumbing
for no benefit. Realistic options, best first:

## A. HA-hosted JSON (recommended)

Store the panel layout as JSON inside Home Assistant — an `input_text` helper
holding the layout — and the panel fetches it at boot and every minute or two.

- Zero files on the device
- Editable from any browser (HA's own UI)
- Takes effect after one poll cycle
- HA is already where entities are managed

Cost: one helper entity on the HA side + ~30 lines of fetch+parse in the
sketch. Example shape:

```json
{"pages":[{"title":"House","entities":[
  {"id":"light.example_lamp","label":"Lamp"},
  {"id":"light.example_rgb","label":"RGB","rgb":true}]}]}
```

## B. JSON file on LittleFS (flash) or microSD

Uploaded via a tiny built-in web server (`http://<panel-ip>/edit`). Works fully
standalone — but you're maintaining a second place that knows about your
entities.

## C. Full web config UI

Form served from the panel's IP, saved to flash. Nicest UX, most work — and the
form ends up re-implementing what HA's own UI already does well.

## Recommendation

Given HA is already home base: **A** is the sweet spot; C is the fun-but-heavy
option.

## Status

Unbuilt as of 2026-11-07. Other brainstorm items since shipped: RGB sliders
(modal with swatches + brightness), Board page (die temp/heap/RSSI/uptime +
LDR ambient & auto-backlight). Flash usage ~86% — keep the parser lean
(static JSON buffer, no streaming) when this gets built.
