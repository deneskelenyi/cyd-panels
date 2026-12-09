// GENERATED from Home Assistant states - regenerate, do not hand-edit
// EXAMPLE/STUB: copy to entities.h and replace with your own entity IDs.
// This is the compiled-in fallback config; the primary config is pages.json
// served by Home Assistant (see README). Real entities.h is gitignored.
#pragma once
struct HaEntity { const char* id; const char* label; const char* id2; };
struct HaPage { const HaEntity* entities; int count; const char* title; };

static const HaEntity PAGE_MAIN[] = {
  {"light.example_lamp", "Lamp", NULL},
  {"switch.example_fan", "Fan", NULL},
  {"light.example_rgb_pair", "RGB Pair", "light.example_rgb_pair_2"},
};

static const HaPage PAGES[] = {
  { PAGE_MAIN, sizeof(PAGE_MAIN) / sizeof(PAGE_MAIN[0]), "House" },
  { NULL, 0, "Board" },     // special: on-device sensor readouts
  { NULL, -1, "Haptics" },  // special: haptic effect test page (count < 0)
};
static const int NUM_PAGES = sizeof(PAGES) / sizeof(PAGES[0]);

// power sparkline sources - replace with your own meter sensor IDs
#define POWER_HOUSE_METER  "sensor.example_house_power"
#define POWER_OFFICE_METER "sensor.example_office_power"
