// CYD 2.8" (ESP32-2432S028R) touch button demo
// Renders the SAME pages.json as the 3.5" panel: real buttons, toggles, paired
// entities, power sparklines. Differences vs the big panel: ILI9341 display,
// XPT2046 resistive touch (TFT_eSPI built-in), 320x240, no RGB modal/haptics/
// board page. Display config is sketch-local (USER_SETUP_LOADED) so the shared
// TFT_eSPI User_Setup.h for the 3.5" stays untouched.

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "secrets.h"

// Display/touch config lives in the TFT_eSPI28 library copy (its User_Setup.h is
// the CYD 2.8" ILI9341 + XPT2046 setup), so the main TFT_eSPI library stays
// configured for the 3.5" ST7796 panel.
#include <TFT_eSPI28.h>

TFT_eSPI tft = TFT_eSPI();
HTTPClient http;

#define GRID_COLS 4
#define GRID_ROWS 3
#define MAX_BUTTONS (GRID_COLS * GRID_ROWS)
#define PAGER_CELL 3              // top-right grid cell is the pager
#define CFG_MAX_PAGES 12
#define CFG_MAX_CELLS 11
#define CELL_ID_LEN 56
#define CELL_LABEL_LEN 18
#define HIST_N 96
#define HIST_FETCH_MS (15UL * 60 * 1000)
#define CFG_PATH "/pages.json"
#define CFG_URL_PATH "/local/cyd/pages.json"
#define CFG_REFRESH_MS 60000UL
#define CAL_PATH "/touch3.cal"
#define AUTO_PAGE_MS 8000UL   // touchless panel: cycle pages automatically

struct RtCell { char id[CELL_ID_LEN]; char label[CELL_LABEL_LEN]; char id2[CELL_ID_LEN]; uint8_t type; };
struct RtPage { RtCell cells[CFG_MAX_CELLS]; char title[12]; uint8_t count; };

RtPage pages[CFG_MAX_PAGES];
RtPage pagesNew[CFG_MAX_PAGES];
int numPages = 0;
int cfgParsedCount = 0;
String cfgRaw;
unsigned long lastCfgFetch = 0;

String states[MAX_BUTTONS];
String states2[MAX_BUTTONS];
uint8_t rgbVals[MAX_BUTTONS][3];
uint8_t brightVals[MAX_BUTTONS];
bool hasRgb[MAX_BUTTONS];
bool haOk = false;

// ---- onboard extras: RGB LED (GPIO 4/16/17, active-low) + LDR (GPIO 34) ----
// Pin mapping empirically confirmed on this board during backlight bring-up
// (LED lit when GPIO 17 sat LOW); matches the 2432S028R reference schematic.
#define LED_R 4
#define LED_G 16
#define LED_B 17
#define LDR_PIN 34
int boardPage = -1;            // appended status page index
uint8_t cfgSource = 0;         // 0 builtin, 1 LittleFS cache, 2 HA
int8_t ledOverride = -1;       // -1 auto status, 0 off, 1 red, 2 green, 3 blue, 4 white
unsigned long bootMs = 0;
struct TouchCal { int xlo, xhi, ylo, yhi, xFromY; };  // (defined here: status page reads it)
TouchCal tcal = { 300, 3700, 300, 3700, 0 };

// ---- RGB channel balance ----
// This clone's red die is far more efficient than G/B: at equal drive, red
// dominates and "white" looks pink. Per-channel percents compensate. Green/blue
// run on LEDC; GPIO 4 ignores LEDC on this board (probe-verified), so red gets
// a 100 Hz software PWM on a hardware timer instead. Tunable live via the
// serial "mix <r> <g> <b>" command; persisted to LittleFS.
#define RED_PERIOD 20                    // ticks at 2 kHz -> 100 Hz PWM
#define MIX_PATH "/ledmix.cfg"
volatile uint8_t redOnTicks = 0;
volatile uint8_t redPhase = 0;
uint8_t redPct = 35, greenPct = 75, bluePct = 70;   // tuned live 2026-12-08 (this clone's white point)

void IRAM_ATTR redPwmIsr() {
  redPhase++;
  if (redPhase >= RED_PERIOD) redPhase = 0;
  gpio_set_level((gpio_num_t)LED_R, redPhase < redOnTicks ? 0 : 1);   // active-low
}

void rgbLedWrite(uint8_t r, uint8_t g, uint8_t b) {
  redOnTicks = (uint8_t)((uint32_t)r * redPct * RED_PERIOD / 25500);
  ledcWrite(LED_G, 255 - (uint8_t)((uint16_t)g * greenPct / 100));
  ledcWrite(LED_B, 255 - (uint8_t)((uint16_t)b * bluePct / 100));
}
void ledStatusUpdate() {
  switch (ledOverride) {         // manual setter (Utils page) wins over status colors
    case 0: rgbLedWrite(0, 0, 0); return;
    case 1: rgbLedWrite(255, 0, 0); return;
    case 2: rgbLedWrite(0, 255, 0); return;
    case 3: rgbLedWrite(0, 0, 255); return;
    case 4: rgbLedWrite(255, 255, 255); return;
  }
  if (WiFi.status() != WL_CONNECTED) rgbLedWrite(255, 60, 0);   // orange: no wifi
  else if (haOk) rgbLedWrite(0, 255, 0);                        // green: HA ok
  else rgbLedWrite(255, 0, 0);                                  // red: HA down
}
void ledFlash() {          // brief tap acknowledgement, then back to current color
  rgbLedWrite(70, 70, 255);
  delay(70);
  ledStatusUpdate();
}
void loadLedMix() {
  fs::File f = LittleFS.open(MIX_PATH, "r");
  if (!f) return;
  uint8_t v[3];
  if (f.read(v, 3) == 3) { redPct = v[0]; greenPct = v[1]; bluePct = v[2]; }
  f.close();
}
void saveLedMix() {
  fs::File f = LittleFS.open(MIX_PATH, "w");
  if (!f) return;
  uint8_t v[3] = { redPct, greenPct, bluePct };
  f.write(v, 3);
  f.close();
}

// serial tuning: "mix <r> <g> <b>" (0-100 per channel). Forces the LED to white
// so the mix is visible immediately; saved to LittleFS so it survives reboots.
void handleSerial() {
  if (!Serial.available()) return;
  String c = Serial.readStringUntil('\n');
  c.trim();
  if (!c.startsWith("mix ")) return;
  int p1 = c.indexOf(' '), p2 = c.indexOf(' ', p1 + 1), p3 = c.indexOf(' ', p2 + 1);
  if (p2 < 0 || p3 < 0) return;
  redPct = constrain(c.substring(p1 + 1, p2).toInt(), 0, 100);
  greenPct = constrain(c.substring(p2 + 1, p3).toInt(), 0, 100);
  bluePct = constrain(c.substring(p3 + 1).toInt(), 0, 100);
  ledOverride = 4;
  ledStatusUpdate();
  saveLedMix();
  Serial.printf("mix r%d g%d b%d\n", redPct, greenPct, bluePct);
}

// preset color for a sys.led* Utils cell ('r','g','b','w'; else dark for off/auto)
void ledCellColor(char c, uint8_t& r, uint8_t& g, uint8_t& b) {
  r = g = b = 0;
  if (c == 'r') r = 255;
  else if (c == 'g') g = 255;
  else if (c == 'b') b = 255;
  else if (c == 'w') { r = g = b = 255; }
}

// ---- RGB modal (2.8" scaled) ----
bool modalActive = false;
int modalIdx = -1;
uint8_t mRed = 255, mGreen = 255, mBlue = 255, mBright = 255;
unsigned long lastColorSend = 0;
bool modalDown = false;
#define M_X 10
#define M_Y 10
#define M_W 300
#define M_H 220
#define M_CLOSE_X 278
#define M_CLOSE_Y 18
#define M_PREV_X 24
#define M_PREV_Y 42
#define M_PREV_W 130
#define M_PREV_H 110
#define M_SL_X 236
#define M_SL_Y 42
#define M_SL_W 28
#define M_SL_H 110
#define M_SW_Y 170
#define M_SW_SZ 26
#define M_SW_GAP 5
#define M_SW_X0 23
static const uint8_t SWATCHES[9][3] = {
  {255, 0, 0}, {255, 140, 0}, {255, 255, 0}, {0, 255, 0}, {0, 255, 255},
  {0, 0, 255}, {128, 0, 255}, {255, 0, 128}, {255, 255, 255}
};
int currentPage = 0;
unsigned long lastRefresh = 0, lastTap = 0;
bool touchWasDown = false;

// ---- power sparkline history (same design as the 3.5" panel) ----
float hist[2][HIST_N];
uint8_t histN[2] = {0, 0};
struct PowerCell { uint8_t page; uint8_t cell; };
PowerCell powerCells[2];
uint8_t numPowerCells = 0;
unsigned long lastHistFetch = 0;

// ---- page accessors ----
RtCell* ents() { return pages[currentPage].cells; }
int entCount() { int c = pages[currentPage].count; return c < MAX_BUTTONS - 1 ? c : MAX_BUTTONS - 1; }
void cellRect(int idx, int& x, int& y, int& w, int& h) {
  int cw = tft.width() / GRID_COLS, ch = tft.height() / GRID_ROWS;
  int col = idx % GRID_COLS, row = idx / GRID_COLS;
  x = col * cw + 3;
  y = row * ch + 3;
  w = cw - 6;
  h = ch - 6;
}
int cellOf(int i) { return i < PAGER_CELL ? i : i + 1; }
int entOf(int c) { return c < PAGER_CELL ? c : c - 1; }

void setAuth() { http.addHeader("Authorization", String("Bearer ") + HA_TOKEN); }

String domainOf(const char* id) {
  String s = id;
  return s.substring(0, s.indexOf('.'));
}
bool isStateful(const char* id) {
  String d = domainOf(id);
  return d == "light" || d == "switch" || d == "fan" || d == "input_boolean" ||
         d == "cover" || d == "media_player" || d == "automation" || d == "lock";
}
String serviceFor(const char* id, const char* state) {
  String d = domainOf(id);
  if (d == "scene" || d == "script") return "turn_on";
  if (d == "button") return "press";
  if (d == "media_player") return "media_play_pause";
  if (d == "cover") return (String(state) == "open") ? "close_cover" : "open_cover";
  if (d == "lock") return (String(state) == "locked") ? "unlock" : "lock";
  return "toggle";
}
bool stateIsOn(const String& st) {
  return st == "on" || st == "open" || st == "playing" || st == "home" || st == "unlocked";
}

bool haCall(const char* entityId, const char* service) {
  String url = String(HA_URL) + "/api/services/" + domainOf(entityId) + "/" + service;
  http.begin(url);
  setAuth();
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(String("{\"entity_id\":\"") + entityId + "\"}");
  http.end();
  haOk = (code >= 200 && code < 300);
  return haOk;
}

// ---------------- config: HA /local/ -> LittleFS cache ----------------
static bool parseConfig(const char* json, RtPage* out, int* outCount) {
  memset(out, 0, sizeof(RtPage) * CFG_MAX_PAGES);
  JsonDocument doc;
  if (deserializeJson(doc, json)) return false;
  if ((int)(doc["version"] | 0) < 1) return false;
  JsonArrayConst pgs = doc["pages"].as<JsonArrayConst>();
  if (!pgs || pgs.size() > CFG_MAX_PAGES) return false;
  int n = 0;
  for (JsonObjectConst p : pgs) {
    const char* type = p["type"] | "entities";
    if (strcmp(type, "entities")) continue;    // demo: entity pages only (no board/haptics)
    RtPage& rp = out[n];
    strlcpy(rp.title, p["title"] | "Page", sizeof(rp.title));
    JsonArrayConst cells = p["cells"].as<JsonArrayConst>();
    if (!cells) continue;
    if (cells.size() > CFG_MAX_CELLS) return false;
    int c = 0;
    for (JsonObjectConst cell : cells) {
      const char* e = cell["entity"] | "";
      if (!*e) continue;
      RtCell& rc = rp.cells[c];
      strlcpy(rc.id, e, sizeof(rc.id));
      strlcpy(rc.label, cell["label"] | e, sizeof(rc.label));
      strlcpy(rc.id2, cell["entity2"] | "", sizeof(rc.id2));
      rc.type = !strcmp(cell["type"] | "", "power") ? 1 : 0;
      c++;
    }
    rp.count = c;
    n++;
  }
  if (n == 0) return false;
  *outCount = n;
  return true;
}

void rebuildPowerIndex() {
  numPowerCells = 0;
  for (uint8_t p = 0; p < numPages && numPowerCells < 2; p++)
    for (uint8_t c = 0; c < pages[p].count && numPowerCells < 2; c++)
      if (pages[p].cells[c].type == 1) { powerCells[numPowerCells].page = p; powerCells[numPowerCells].cell = c; numPowerCells++; }
}

// utility page appended after the configured pages: touch recalibration etc.
void appendUtilsPage() {
  if (numPages >= CFG_MAX_PAGES) return;
  RtPage& up = pages[numPages];
  memset(&up, 0, sizeof(up));
  strlcpy(up.title, "Utils", sizeof(up.title));
  strlcpy(up.cells[0].id, "sys.calibrate", CELL_ID_LEN);
  strlcpy(up.cells[0].label, "Calibrate", CELL_LABEL_LEN);
  static const char* ledIds[6] = {"sys.ledr", "sys.ledg", "sys.ledb", "sys.ledw", "sys.ledoff", "sys.ledauto"};
  static const char* ledLabels[6] = {"Red", "Green", "Blue", "White", "Off", "Auto"};
  for (int i = 0; i < 6; i++) {
    strlcpy(up.cells[1 + i].id, ledIds[i], CELL_ID_LEN);
    strlcpy(up.cells[1 + i].label, ledLabels[i], CELL_LABEL_LEN);
  }
  up.count = 7;
  numPages++;
}

// built-in status page (text lines, drawn specially) appended after Utils
void appendStatusPage() {
  if (numPages >= CFG_MAX_PAGES) { boardPage = -1; return; }
  boardPage = numPages;
  RtPage& sp = pages[numPages];
  memset(&sp, 0, sizeof(sp));
  strlcpy(sp.title, "Board", sizeof(sp.title));
  sp.count = 0;
  numPages++;
}

bool applyConfig(const String& body) {
  if (body.length() == 0 || body.length() > 16384) return false;
  if (!parseConfig(body.c_str(), pagesNew, &cfgParsedCount)) return false;
  memcpy(pages, pagesNew, sizeof(RtPage) * CFG_MAX_PAGES);
  numPages = cfgParsedCount;
  if (currentPage >= numPages) currentPage = 0;
  appendUtilsPage();
  appendStatusPage();
  rebuildPowerIndex();
  cfgRaw = body;
  return true;
}

bool fetchConfigBody(String& body) {
  http.begin(String(HA_URL) + CFG_URL_PATH);
  http.setTimeout(4000);
  if (http.GET() != 200) { http.end(); return false; }
  body = http.getString();
  http.end();
  return true;
}

void persistConfig(const String& body) {
  fs::File f = LittleFS.open(CFG_PATH, "w");
  if (!f) return;
  f.write((const uint8_t*)body.c_str(), body.length());
  f.close();
}

String readConfigCache() {
  if (!LittleFS.exists(CFG_PATH)) return "";
  fs::File f = LittleFS.open(CFG_PATH, "r");
  if (!f) return "";
  String s = f.readString();
  f.close();
  return s;
}

// built-in fallback so the demo shows something before pages.json exists
void applyBuiltinConfig() {
  numPages = 0;
  RtPage& rp = pages[0];
  memset(&rp, 0, sizeof(rp));
  strlcpy(rp.title, "Demo", sizeof(rp.title));
  const char* demo[4][2] = {
    {"light.example_lamp", "Lamp"}, {"light.example_desk", "Desk"},
    {"switch.example_fan", "Fan"}, {"light.example_porch", "Porch"},
  };
  for (int i = 0; i < 4; i++) {
    strlcpy(rp.cells[i].id, demo[i][0], CELL_ID_LEN);
    strlcpy(rp.cells[i].label, demo[i][1], CELL_LABEL_LEN);
  }
  rp.count = 4;
  numPages = 1;
  appendUtilsPage();
  appendStatusPage();
  rebuildPowerIndex();
  cfgRaw = "";
}

void loadConfig() {
  String body;
  if (fetchConfigBody(body) && applyConfig(body)) {
    persistConfig(body);
    cfgSource = 2;
    Serial.println("config: applied from HA");
    return;
  }
  String cached = readConfigCache();
  if (cached.length() && applyConfig(cached)) {
    cfgSource = 1;
    Serial.println("config: applied from LittleFS cache");
    return;
  }
  applyBuiltinConfig();
  Serial.println("config: using built-in demo page");
}

// ---------------- drawing ----------------
void drawPager() {
  int x, y, w, h;
  cellRect(PAGER_CELL, x, y, w, h);
  tft.fillRoundRect(x, y, w, h, 6, 0x2104);
  tft.drawRoundRect(x, y, w, h, 6, TFT_CYAN);
  tft.setTextSize(2);
  tft.setTextColor(TFT_CYAN, 0x2104);
  String s = String(currentPage + 1) + "/" + numPages;
  tft.setCursor(x + (w - tft.textWidth(s)) / 2, y + 14);
  tft.print(s);
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, 0x2104);
  String t = pages[currentPage].title;
  while (t.length() > 1 && tft.textWidth(t) > w - 8) t.remove(t.length() - 1);
  tft.setCursor(x + (w - tft.textWidth(t)) / 2, y + 36);
  tft.print(t);
  tft.fillCircle(x + w - 9, y + 9, 5, haOk ? 0x07E0 : 0xF800);
}

// ---------------- Board page (same card design as the 3.5" panel) ----------------
String boardVals[8];
String prevBoardVals[8];
#define BACKLIGHT_MIN 25        // never let the panel go fully dark
unsigned long lastAmbRead = 0;
float ambEma = 0;
int lastBacklightDuty = -1;
int backlightPct = 100;

void refreshBoardPage() {
  unsigned long s = millis() / 1000;
  boardVals[0] = String(temperatureRead(), 1) + " C";                              // die temp
  boardVals[1] = String(ESP.getFreeHeap() / 1024) + "K free";                      // memory
  boardVals[2] = "up " + String(s / 3600) + "h " + String((s % 3600) / 60) + "m";  // uptime
  boardVals[3] = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "--"; // network
  boardVals[4] = String(WiFi.RSSI()) + " dBm";
  boardVals[5] = "no sensor";                                                      // climate (DHT later)
  boardVals[6] = "DHT11 -> GPIO 27";
  boardVals[7] = String((int)ambEma) + ", " + backlightPct + "% bl";               // ambient
}

static const char* BOARD_LABELS[] = {"ESP32 die temp", "Memory", "Network", "Climate", "Ambient light"};
static const uint8_t BOARD_SLOT[] = {0, 2, 3, 4, 5};   // slot 1 (top-right) is the pager
int boardBase(int c) { return c == 0 ? 0 : (c == 4 ? 7 : 2 * c - 1); }
int boardLines(int c) { return (c >= 1 && c <= 3) ? 2 : 1; }

void drawBoardCard(int c) {
  int slot = BOARD_SLOT[c];
  int x = 8 + (slot % 2) * 156, y = 6 + (slot / 2) * 72;
  int w = 148, h = 64;
  tft.fillRoundRect(x, y, w, h, 6, 0x10A2);
  tft.drawRoundRect(x, y, w, h, 6, TFT_CYAN);
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, 0x10A2);
  tft.setCursor(x + 8, y + 6);
  tft.print(BOARD_LABELS[c]);
  int b = boardBase(c);
  if (boardLines(c) == 2) {
    tft.setTextColor(TFT_WHITE, 0x10A2);
    tft.setTextSize(2);
    tft.setCursor(x + 8, y + 22);
    tft.print(boardVals[b]);
    tft.setTextSize(1);
    tft.setTextColor(TFT_LIGHTGREY, 0x10A2);
    tft.setCursor(x + 8, y + 46);
    tft.print(boardVals[b + 1]);
  } else {
    String v = boardVals[b];
    tft.setTextSize(2);
    if (tft.textWidth(v) > w - 16) tft.setTextSize(1);   // shrink long values, never truncate
    tft.setCursor(x + 8, y + 30);
    tft.print(v);
  }
}

#define BOARD_RELOAD_X 164
#define BOARD_RELOAD_Y 6
#define BOARD_RELOAD_W 74
#define BOARD_RELOAD_H 64
void drawBoardReload() {
  tft.fillRoundRect(BOARD_RELOAD_X, BOARD_RELOAD_Y, BOARD_RELOAD_W, BOARD_RELOAD_H, 6, 0x10A2);
  tft.drawRoundRect(BOARD_RELOAD_X, BOARD_RELOAD_Y, BOARD_RELOAD_W, BOARD_RELOAD_H, 6, TFT_CYAN);
  tft.setTextSize(1);
  tft.setTextColor(TFT_WHITE, 0x10A2);
  tft.setCursor(BOARD_RELOAD_X + 8, BOARD_RELOAD_Y + 20);
  tft.print("Reload");
  tft.setTextColor(TFT_LIGHTGREY, 0x10A2);
  tft.setCursor(BOARD_RELOAD_X + 8, BOARD_RELOAD_Y + 36);
  tft.print("pages.json");
}

void drawBoardPage() {
  refreshBoardPage();
  for (int c = 0; c < 5; c++) drawBoardCard(c);
  drawBoardReload();
  drawPager();
  tft.setTextSize(1);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(8, 224);
  tft.print("Reload = fetch pages.json. Tap card = refresh.");
}

// repaint only cards whose values changed: page stays alive without flicker
void updateBoardPage() {
  for (int i = 0; i < 8; i++) prevBoardVals[i] = boardVals[i];
  refreshBoardPage();
  for (int c = 0; c < 5; c++) {
    bool changed = false;
    for (int k = 0; k < boardLines(c); k++)
      if (prevBoardVals[boardBase(c) + k] != boardVals[boardBase(c) + k]) changed = true;
    if (changed) drawBoardCard(c);
  }
}

// Board page reload card: re-fetch pages.json on demand. Flashes either way so
// a no-change or failed reload still gives feedback.
void forceConfigReload() {
  tft.fillRoundRect(BOARD_RELOAD_X, BOARD_RELOAD_Y, BOARD_RELOAD_W, BOARD_RELOAD_H, 6, 0x39E7);
  delay(150);
  drawBoardReload();
  String body;
  if (fetchConfigBody(body) && body != cfgRaw && applyConfig(body)) {
    persistConfig(body);
    Serial.println("config: manual reload applied");
    currentPage = boardPage;   // page set may have changed; land back on Board
    refreshStates();
    drawBoardPage();
  } else {
    Serial.println("config: manual reload (no change or fetch failed)");
  }
}

// ---- ambient light -> backlight PWM, ~2x/sec, smoothed so it never strobes ----
void updateBacklight() {
  if (millis() - lastAmbRead < 500) return;
  lastAmbRead = millis();
  uint32_t s = 0;
  for (int i = 0; i < 8; i++) s += analogRead(LDR_PIN);
  int raw = s / 8;
  if (ambEma == 0) ambEma = raw;
  ambEma += (raw - ambEma) * 0.25f;
  int duty = map(constrain((int)ambEma, 0, 1000), 0, 1000, 255, BACKLIGHT_MIN);
  duty = constrain(duty, BACKLIGHT_MIN, 255);
  if (abs(duty - lastBacklightDuty) > 1) {
    ledcWrite(TFT_BL, duty);
    lastBacklightDuty = duty;
  }
  backlightPct = duty * 100 / 255;
}

void drawPowerCell(int idx, bool pressed) {
  int x, y, w, h;
  cellRect(cellOf(idx), x, y, w, h);
  int slot = -1;
  for (uint8_t k = 0; k < numPowerCells; k++)
    if (powerCells[k].page == currentPage && powerCells[k].cell == idx) slot = k;
  uint16_t fill = pressed ? 0x39E7 : 0x10A2;
  tft.fillRoundRect(x, y, w, h, 6, fill);
  tft.drawRoundRect(x, y, w, h, 6, TFT_CYAN);
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, fill);
  String label = ents()[idx].label;
  while (label.length() > 1 && tft.textWidth(label) > w - 26) label.remove(label.length() - 1);
  tft.setCursor(x + 4, y + 4);
  tft.print(label);
  tft.setTextColor(TFT_DARKGREY, fill);
  tft.setCursor(x + w - 22, y + 4);
  tft.print("24h");
  bool numeric = states[idx].length() > 0 && (isdigit((uint8_t)states[idx][0]) || states[idx][0] == '-');
  String v = numeric ? String(lroundf(states[idx].toFloat())) + " W" : "--";
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, fill);
  tft.setCursor(x + (w - tft.textWidth(v)) / 2, y + 17);
  tft.print(v);
  int sy = y + h - 16, sh = 12, n = (slot >= 0) ? histN[slot] : 0;
  if (n >= 2) {
    float lo = hist[slot][0], hi = hist[slot][0];
    for (int i = 1; i < n; i++) { if (hist[slot][i] < lo) lo = hist[slot][i]; if (hist[slot][i] > hi) hi = hist[slot][i]; }
    if (hi - lo < 1.0f) hi = lo + 1.0f;
    int px = x + 4;
    int py = sy + sh - (int)((hist[slot][0] - lo) * sh / (hi - lo));
    for (int i = 1; i < n; i++) {
      int nx = x + 4 + (w - 8) * i / (n - 1);
      int ny = sy + sh - (int)((hist[slot][i] - lo) * sh / (hi - lo));
      tft.drawLine(px, py, nx, ny, slot == 0 ? TFT_GREEN : TFT_CYAN);
      px = nx; py = ny;
    }
  }
}

void drawCell(int idx, bool pressed) {
  if (ents()[idx].type == 1) { drawPowerCell(idx, pressed); return; }
  int x, y, w, h;
  cellRect(cellOf(idx), x, y, w, h);
  bool stateful = isStateful(ents()[idx].id);
  bool on = stateful && (stateIsOn(states[idx]) || stateIsOn(states2[idx]));
  bool rgbOn = on && hasRgb[idx];
  uint16_t fill = pressed ? 0x39E7 : 0x10A2;
  uint16_t frame = pressed ? TFT_WHITE : (!strncmp(ents()[idx].id, "sys.", 4) ? TFT_YELLOW : (stateful ? (on ? TFT_GREEN : TFT_DARKGREY) : TFT_CYAN));
  uint8_t cr = rgbVals[idx][0], cg = rgbVals[idx][1], cb = rgbVals[idx][2];
  bool colCell = rgbOn;
  if (!strncmp(ents()[idx].id, "sys.led", 7)) {   // onboard-LED preset cells show their color
    ledCellColor(ents()[idx].id[7], cr, cg, cb);
    colCell = true;
  }
  if (colCell) fill = tft.color565(cr, cg, cb);
  int lum = (cr * 299 + cg * 587 + cb * 114) / 1000;
  uint16_t textCol = colCell ? (lum > 140 ? TFT_BLACK : TFT_WHITE) : TFT_WHITE;
  uint16_t stateCol = colCell ? (lum > 140 ? 0x4228 : 0x7BEF) : (on ? TFT_GREEN : TFT_LIGHTGREY);
  tft.fillRoundRect(x, y, w, h, 6, fill);
  tft.drawRoundRect(x, y, w, h, 6, frame);
  tft.setTextSize(2);
  tft.setTextColor(textCol, fill);
  String label = ents()[idx].label;
  while (label.length() > 1 && tft.textWidth(label) > w - 12) label.remove(label.length() - 1);
  tft.setCursor(x + (w - tft.textWidth(label)) / 2, y + (h - 16) / 2 - (stateful ? 6 : 0));
  tft.print(label);
  if (stateful) {
    String st = (domainOf(ents()[idx].id) == "scene") ? "SCENE" : states[idx];
    st.toUpperCase();
    if (domainOf(ents()[idx].id) == "scene") stateCol = TFT_CYAN;
    tft.setTextSize(1);
    tft.setTextColor(stateCol, fill);
    tft.setCursor(x + (w - tft.textWidth(st)) / 2, y + (h - 16) / 2 + 14);
    tft.print(st);
  }
  if (hasRgb[idx]) {   // RGB corner: 16px indicator, opens the color modal
    int cx = x + w - 20, cy = y + h - 20;
    tft.fillRect(cx, cy, 16, 16, tft.color565(rgbVals[idx][0], rgbVals[idx][1], rgbVals[idx][2]));
    tft.drawRect(cx, cy, 16, 16, TFT_WHITE);
  }
}

void drawAll() {
  tft.fillScreen(TFT_BLACK);
  if (currentPage == boardPage) { drawBoardPage(); return; }
  for (int i = 0; i < entCount(); i++) drawCell(i, false);
  drawPager();
}

bool haPing() {
  http.begin(String(HA_URL) + "/api/");
  setAuth();
  http.setTimeout(2000);
  bool ok = http.GET() == 200;
  http.end();
  return ok;
}

// ---------------- state polling ----------------
void refreshStates() {
  int n = entCount();
  haOk = true;
  if (currentPage == boardPage) {   // no cells to poll: single lightweight ping
    haOk = haPing();
    ledStatusUpdate();
    return;
  }
  for (int i = 0; i < n; i++) {
    states[i] = "unknown";
    hasRgb[i] = false;
    brightVals[i] = 255;
    states2[i] = "unknown";
    if (!strncmp(ents()[i].id, "sys.", 4)) continue;   // local utility cells: no HA
    http.begin(String(HA_URL) + "/api/states/" + ents()[i].id);
    setAuth();
    http.setTimeout(3000);
    if (http.GET() == 200) {
      JsonDocument doc;
      if (!deserializeJson(doc, http.getString())) {
        const char* st = doc["state"];
        if (st && *st) states[i] = st;
        JsonArray rgb = doc["attributes"]["rgb_color"];
        if (rgb && rgb.size() >= 3) {
          rgbVals[i][0] = rgb[0].as<int>();
          rgbVals[i][1] = rgb[1].as<int>();
          rgbVals[i][2] = rgb[2].as<int>();
          hasRgb[i] = true;
        }
        int br = doc["attributes"]["brightness"] | -1;
        brightVals[i] = br >= 0 ? (br > 255 ? 255 : br) : 255;
      } else haOk = false;
    } else haOk = false;
    http.end();
    states2[i] = "unknown";
    if (ents()[i].id2[0]) {
      http.begin(String(HA_URL) + "/api/states/" + ents()[i].id2);
      setAuth();
      http.setTimeout(3000);
      if (http.GET() == 200) {
        JsonDocument doc2;
        if (!deserializeJson(doc2, http.getString())) {
          const char* st2 = doc2["state"];
          if (st2 && *st2) states2[i] = st2;
        }
      }
      http.end();
    }
  }
}

// ---------------- 24h history (ported from the 3.5" panel) ----------------
bool parseHttpDate(const String& d, time_t& out) {
  static const char* MON[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
  int ci = d.indexOf(',');
  if (ci < 0) return false;
  int day, year, hh, mm, ss;
  char mon[4] = {0, 0, 0, 0};
  if (sscanf(d.c_str() + ci + 1, "%d %3s %d %d:%d:%d", &day, mon, &year, &hh, &mm, &ss) != 6) return false;
  int mo = 0;
  while (mo < 12 && strcmp(mon, MON[mo])) mo++;
  if (mo == 12 || year < 2020) return false;
  long y = year - (mo <= 1);
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (unsigned)(mo + (mo > 1 ? -2 : 10)) + 2) / 5 + (unsigned)day - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  out = (time_t)((era * 146097 + (long)doe - 719468) * 86400 + hh * 3600 + mm * 60 + ss);
  return out > 100000;
}

bool fetchHistory(int slot) {
  const char* entId = pages[powerCells[slot].page].cells[powerCells[slot].cell].id;
  static const char* HDRS[] = {"Date"};
  http.collectHeaders(HDRS, 1);
  http.begin(String(HA_URL) + "/api/states/" + entId);
  setAuth();
  http.setTimeout(3000);
  if (http.GET() != 200) { http.end(); return false; }
  time_t now = 0;
  parseHttpDate(http.header("Date"), now);
  http.end();
  if (now <= 0) return false;
  char iso[24];
  time_t start = now - 24 * 3600;
  strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", gmtime(&start));
  http.begin(String(HA_URL) + "/api/history/period/" + iso + "?filter_entity_id=" + entId + "&minimal_response");
  setAuth();
  http.setTimeout(8000);
  if (http.GET() != 200) { http.end(); return false; }
  WiFiClient* s = http.getStreamPtr();
  int total = http.getSize();
  static const char* KEY = "\"state\":\"";
  char tail[16] = {0};
  int oldTail = 0, keyPos = 0, vN = 0, keepEvery = 15;
  bool inVal = false;
  char vbuf[16];
  long cnt = 0, got = 0;
  uint8_t n = 0;
  unsigned long wd = millis();
  while ((long)(millis() - wd) < 10000) {
    int avail = s->available();
    if (!avail) {
      if (!s->connected() || (total > 0 && got >= total)) break;
      delay(1);
      continue;
    }
    uint8_t buf[1024];
    int rd = s->read(buf, avail > 1024 ? 1024 : avail);
    if (rd <= 0) break;
    got += rd;
    for (int bi = -oldTail; bi < rd; bi++) {
      char c = bi < 0 ? tail[oldTail + bi] : (char)buf[bi];
      if (inVal) {
        if (c == '"') {
          inVal = false;
          vbuf[vN] = 0;
          if (vN > 0 && (isdigit((uint8_t)vbuf[0]) || vbuf[0] == '-')) {
            if (cnt % keepEvery == 0) {
              if (n >= HIST_N) {
                for (int i = 0; i < HIST_N / 2; i++) hist[slot][i] = hist[slot][i * 2];
                n = HIST_N / 2;
                keepEvery *= 2;
              }
              hist[slot][n++] = strtof(vbuf, nullptr);
            }
            cnt++;
          }
        } else if (vN < 15) vbuf[vN++] = c;
      } else if (c == KEY[keyPos]) {
        if (++keyPos == 9) { keyPos = 0; inVal = true; vN = 0; }
      } else {
        keyPos = (c == KEY[0]) ? 1 : 0;
      }
    }
    int tot = oldTail + rd, keep = tot < 15 ? tot : 15;
    for (int i = 0; i < keep; i++) {
      int t2 = tot - keep + i;
      tail[i] = t2 < oldTail ? tail[t2] : buf[t2 - oldTail];
    }
    oldTail = keep;
  }
  http.end();
  if (n >= 2) { histN[slot] = n; return true; }
  return false;
}

bool fetchPowerHistories() {
  bool ok = false;
  for (uint8_t k = 0; k < numPowerCells; k++) ok |= fetchHistory(k);
  return ok;
}

// ---------------- RGB color modal (2.8" scaled) ----------------
uint16_t dimColor(uint8_t r, uint8_t g, uint8_t b, uint8_t v) {
  return tft.color565((uint16_t)r * v / 255, (uint16_t)g * v / 255, (uint16_t)b * v / 255);
}

void sendModalColor(bool force) {
  if (!force && millis() - lastColorSend < 400) return;
  lastColorSend = millis();
  http.begin(String(HA_URL) + "/api/services/light/turn_on");
  setAuth();
  http.addHeader("Content-Type", "application/json");
  char body[190];
  if (ents()[modalIdx].id2[0])
    snprintf(body, sizeof(body), "{\"entity_id\":[\"%s\",\"%s\"],\"rgb_color\":[%d,%d,%d],\"brightness\":%d}",
             ents()[modalIdx].id, ents()[modalIdx].id2, mRed, mGreen, mBlue, mBright);
  else
    snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"rgb_color\":[%d,%d,%d],\"brightness\":%d}",
             ents()[modalIdx].id, mRed, mGreen, mBlue, mBright);
  int code = http.POST(body);
  http.end();
  haOk = (code >= 200 && code < 300);
}

void drawRgbModal() {
  tft.fillRect(0, 0, 320, 240, 0x2104);
  tft.fillRoundRect(M_X, M_Y, M_W, M_H, 8, 0x18E3);
  tft.drawRoundRect(M_X, M_Y, M_W, M_H, 8, TFT_CYAN);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, 0x18E3);
  tft.setCursor(M_X + 10, M_Y + 8);
  tft.print(String(ents()[modalIdx].label) + " color");
  tft.fillRect(M_CLOSE_X, M_CLOSE_Y, 22, 22, 0x18E3);
  tft.drawRect(M_CLOSE_X, M_CLOSE_Y, 22, 22, TFT_RED);
  tft.setTextColor(TFT_RED, 0x18E3);
  tft.setCursor(M_CLOSE_X + 6, M_CLOSE_Y + 4);
  tft.print("X");
  tft.fillRect(M_PREV_X, M_PREV_Y, M_PREV_W, M_PREV_H, dimColor(mRed, mGreen, mBlue, mBright));
  tft.drawRect(M_PREV_X, M_PREV_Y, M_PREV_W, M_PREV_H, TFT_WHITE);
  tft.setTextSize(1);
  tft.setTextColor(TFT_WHITE, TFT_DARKGREY);
  tft.fillRect(M_PREV_X, M_PREV_Y + M_PREV_H - 16, M_PREV_W, 16, TFT_DARKGREY);
  tft.setCursor(M_PREV_X + 6, M_PREV_Y + M_PREV_H - 13);
  tft.print(String(mRed) + "," + String(mGreen) + "," + String(mBlue) + " @" + String(mBright));
  tft.fillRect(M_SL_X, M_SL_Y, M_SL_W, M_SL_H, TFT_DARKGREY);
  int fillH = (int)mBright * M_SL_H / 255;
  tft.fillRect(M_SL_X, M_SL_Y + M_SL_H - fillH, M_SL_W, fillH, dimColor(mRed, mGreen, mBlue, 255));
  tft.drawRect(M_SL_X, M_SL_Y, M_SL_W, M_SL_H, TFT_WHITE);
  tft.fillRect(M_SL_X - 4, M_SL_Y + M_SL_H - fillH - 3, M_SL_W + 8, 6, TFT_WHITE);
  tft.setTextColor(TFT_LIGHTGREY, 0x18E3);
  tft.setCursor(M_SL_X + 4, M_SL_Y - 12);
  tft.print("BRT");
  for (int i = 0; i < 9; i++) {
    int sx = M_SW_X0 + i * (M_SW_SZ + M_SW_GAP);
    tft.fillRect(sx, M_SW_Y, M_SW_SZ, M_SW_SZ, tft.color565(SWATCHES[i][0], SWATCHES[i][1], SWATCHES[i][2]));
    tft.drawRect(sx, M_SW_Y, M_SW_SZ, M_SW_SZ, TFT_WHITE);
  }
}

void openRgbModal(int idx) {
  modalIdx = idx;
  modalActive = true;
  modalDown = true;
  mRed = rgbVals[idx][0]; mGreen = rgbVals[idx][1]; mBlue = rgbVals[idx][2];
  mBright = brightVals[idx] ? brightVals[idx] : 255;
  drawRgbModal();
}

void closeRgbModal() {
  sendModalColor(true);
  modalActive = false;
  modalIdx = -1;
  refreshStates();
  drawAll();
}

void handleModalTouch() {
  uint16_t tx, ty;
  bool down = touchGetMapped(tx, ty);
  if (!down) {
    if (modalDown) { modalDown = false; sendModalColor(true); }
    return;
  }
  bool just = !modalDown;
  modalDown = true;
  if (tx >= M_CLOSE_X - 4 && tx <= M_CLOSE_X + 26 && ty >= M_CLOSE_Y - 4 && ty <= M_CLOSE_Y + 26) {
    if (just) closeRgbModal();
    return;
  }
  if (tx < M_X || tx > M_X + M_W || ty < M_Y || ty > M_Y + M_H) return;
  if (ty >= M_SW_Y - 5 && ty <= M_SW_Y + M_SW_SZ + 5) {
    int i = ((int)tx - M_SW_X0 + (M_SW_SZ + M_SW_GAP) / 2) / (M_SW_SZ + M_SW_GAP);
    if (i >= 0 && i < 9) {
      int sx = M_SW_X0 + i * (M_SW_SZ + M_SW_GAP);
      if ((int)tx >= sx - 3 && (int)tx <= sx + M_SW_SZ + 3) {
        mRed = SWATCHES[i][0]; mGreen = SWATCHES[i][1]; mBlue = SWATCHES[i][2];
        drawRgbModal();
        sendModalColor(false);
      }
    }
    return;
  }
  if ((int)tx >= M_SL_X - 14 && (int)tx <= M_SL_X + M_SL_W + 14 && (int)ty >= M_SL_Y - 8 && (int)ty <= M_SL_Y + M_SL_H + 8) {
    int v = map(constrain((int)ty, M_SL_Y, M_SL_Y + M_SL_H), M_SL_Y, M_SL_Y + M_SL_H, 255, 0);
    if (v != mBright) { mBright = v; drawRgbModal(); sendModalColor(false); }
  }
}

// ---------------- touch: XPT2046 on dedicated bus, bit-banged ----------------
// clk=25 din=32 dout=39 cs=33 (PD=01 recipe). Bit-banged on purpose: zero
// conflict with the display's SPI peripheral, and it reaches the chip through
// the GPIO matrix regardless of peripheral pin routing.
#define TCLK 25
#define TDIN 32
#define TOUT 39
#define TCS  33

uint16_t zLast1 = 0, zLast2 = 0;

SPIClass tspi(VSPI);   // display lives on HSPI; touch takes VSPI - no conflict

uint16_t tRead(uint8_t ctrl) {           // one CS frame per conversion (TFT_eSPI style)
  tspi.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
  digitalWrite(TCS, LOW);
  tspi.transfer(ctrl);
  uint16_t v = tspi.transfer16(0x0000) >> 3;
  digitalWrite(TCS, HIGH);
  tspi.endTransaction();
  return v & 0x0FFF;
}
bool touchRaw(uint16_t &x, uint16_t &y, uint16_t &z) {
  uint16_t z1 = tRead(0xB1);
  uint16_t z2 = tRead(0xC1);
  z = z1 + 4095 - z2;
  zLast1 = z1; zLast2 = z2;
  bool ok = z2 > z1 && z >= 400;
  if (ok) {
    tRead(0x91);                                 // dummy X
    uint16_t y1 = tRead(0xD1), x1 = tRead(0x91);
    uint16_t y2 = tRead(0xD1), x2 = tRead(0x91);
    tRead(0xD0);                                 // power down + PENIRQ armed
    x = (x1 + x2) / 2;
    y = (y1 + y2) / 2;
  }
  return ok;
}
bool touchGetMapped(uint16_t &sx, uint16_t &sy) {
  uint16_t x, y, z;
  if (!touchRaw(x, y, z)) return false;
  sx = constrain(map((long)(tcal.xFromY ? y : x), tcal.xlo, tcal.xhi, 0L, 319L), 0, 319);
  sy = constrain(map((long)(tcal.xFromY ? x : y), tcal.ylo, tcal.yhi, 0L, 239L), 0, 239);
  return true;
}
void touchSaveCal() {
  fs::File f = LittleFS.open(CAL_PATH, "w");
  if (f) { f.write((const uint8_t*)&tcal, sizeof(tcal)); f.close(); }
}
void calTarget(int px, int py, const char* step, uint16_t &rx, uint16_t &ry) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(8, 8);
  tft.print("Touch calibration ");
  tft.print(step);
  tft.setCursor(8, 20);
  tft.print("tap the circle, hold steady");
  tft.fillCircle(px, py, 12, TFT_RED);
  tft.drawCircle(px, py, 15, TFT_WHITE);
  long ax = 0, ay = 0; int cnt = 0;
  unsigned long stable = 0;
  while (cnt < 10 || millis() - stable < 400) {
    uint16_t x, y, z;
    if (touchRaw(x, y, z)) { ax += x; ay += y; cnt++; stable = millis(); }
    delay(25);
  }
  rx = ax / cnt;
  ry = ay / cnt;
  delay(500);   // wait for release
}
void touchCalibrate() {
  uint16_t ax, ay, bx, by;
  calTarget(24, 24, "1/2", ax, ay);
  calTarget(296, 216, "2/2", bx, by);
  if (labs((long)bx - ax) >= labs((long)by - ay)) {   // raw X channel = screen X
    tcal.xlo = ax; tcal.xhi = bx; tcal.ylo = ay; tcal.yhi = by; tcal.xFromY = 0;
  } else {                                            // raw Y channel = screen X
    tcal.xlo = ay; tcal.xhi = by; tcal.ylo = ax; tcal.yhi = bx; tcal.xFromY = 1;
  }
  touchSaveCal();
}
void touchInit() {
  pinMode(TCS, OUTPUT); digitalWrite(TCS, HIGH);
  tspi.begin(25, 39, 32, -1);              // sck, miso, mosi (CS manual)
  tspi.setFrequency(2000000);
  // hold a touch during boot to force recalibration
  unsigned long t0 = millis();
  while (millis() - t0 < 900) {
    uint16_t x, y, z;
    if (touchRaw(x, y, z)) { touchCalibrate(); return; }
    delay(30);
  }
  if (LittleFS.exists(CAL_PATH)) {
    fs::File f = LittleFS.open(CAL_PATH, "r");
    bool ok = f && f.read((uint8_t*)&tcal, sizeof(tcal)) == sizeof(tcal);
    if (f) f.close();
    if (ok) return;
  }
  touchCalibrate();
}

void handleTouch() {
  uint16_t tx, ty;
  bool down = touchGetMapped(tx, ty);
  bool fresh = down && !touchWasDown;
  touchWasDown = down;
  if (!fresh) return;
  if (millis() - lastTap < 300) return;
  lastTap = millis();
  ledFlash();
  int col = tx * GRID_COLS / tft.width();
  int row = ty * GRID_ROWS / tft.height();
  if (col < 0 || col >= GRID_COLS || row < 0 || row >= GRID_ROWS) return;
  int cell = row * GRID_COLS + col;
  if (cell == PAGER_CELL) { nextPage(); return; }
  if (currentPage == boardPage) {         // Board page: reload card, tap any card to refresh
    if (tx >= BOARD_RELOAD_X && tx <= BOARD_RELOAD_X + BOARD_RELOAD_W &&
        ty >= BOARD_RELOAD_Y && ty <= BOARD_RELOAD_Y + BOARD_RELOAD_H) forceConfigReload();
    else updateBoardPage();
    return;
  }
  int idx = entOf(cell);
  if (idx >= entCount()) return;
  if (!strcmp(ents()[idx].id, "sys.calibrate")) {
    touchCalibrate();
    drawAll();
    return;
  }
  if (!strncmp(ents()[idx].id, "sys.led", 7)) {   // onboard LED setter
    char c = ents()[idx].id[7];
    ledOverride = c == 'r' ? 1 : c == 'g' ? 2 : c == 'b' ? 3 : c == 'w' ? 4 : c == 'o' ? 0 : -1;
    ledStatusUpdate();
    Serial.printf("LED override -> %d\n", ledOverride);
    drawCell(idx, true); delay(120); drawCell(idx, false);
    return;
  }
  int rx, ry, rw, rh;
  cellRect(cell, rx, ry, rw, rh);
  if (hasRgb[idx] && tx >= rx + rw - 26 && ty >= ry + rh - 26) { openRgbModal(idx); return; }
  if (!isStateful(ents()[idx].id)) { drawCell(idx, true); delay(120); drawCell(idx, false); return; }
  bool combinedOn = stateIsOn(states[idx]) || stateIsOn(states2[idx]);
  String svc = serviceFor(ents()[idx].id, combinedOn ? "on" : "off");
  drawCell(idx, true);
  if (svc == "toggle") { states[idx] = combinedOn ? "off" : "on"; states2[idx] = states[idx]; drawCell(idx, false); }
  haCall(ents()[idx].id, svc.c_str());
  if (ents()[idx].id2[0]) haCall(ents()[idx].id2, svc.c_str());
  Serial.printf("tap %s -> %s\n", ents()[idx].id, svc.c_str());
  delay(120);
  refreshStates();
  drawAll();
}

void nextPage() {
  currentPage = (currentPage + 1) % numPages;
  Serial.printf("page %d: %s\n", currentPage, pages[currentPage].title);
  refreshStates();
  drawAll();
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);
  pinMode(LED_R, OUTPUT); digitalWrite(LED_R, HIGH);   // red: software PWM (active-low)
  hw_timer_t* redTimer = timerBegin(1000000);          // 1 MHz
  timerAttachInterrupt(redTimer, &redPwmIsr);
  timerAlarm(redTimer, 500, true, 0);                  // 2 kHz ISR -> 100 Hz PWM
  ledcAttach(LED_G, 5000, 8);
  ledcAttach(LED_B, 5000, 8);
  bootMs = millis();
#ifdef BRINGUP
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  Serial.println("tft: init ok");
  const uint16_t cols[] = { TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE };
  int i = 0;
  while (true) {
    tft.fillScreen(cols[i % 4]);
    tft.setTextColor(TFT_BLACK, cols[i % 4]);
    tft.setTextSize(2);
    tft.setCursor(20, 100);
    tft.print("BRINGUP ");
    tft.print(i % 4);
    Serial.printf("bringup color %d\n", i % 4);
    i++;
    delay(2000);
  }
#endif
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  ledcAttach(TFT_BL, 5000, 8);   // backlight PWM for ambient auto-dim
  ledcWrite(TFT_BL, 255);
  tft.fillScreen(TFT_BLACK);
  Serial.println("tft: init ok");
  LittleFS.begin(true);
  loadLedMix();
  touchInit();
  tft.setTextSize(2);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(8, 40);
  tft.println("CYD 2.8 demo");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 60) { delay(500); tries++; }
  tft.setTextSize(1);
  tft.setCursor(8, 70);
  tft.setTextColor(WiFi.status() == WL_CONNECTED ? TFT_CYAN : TFT_RED, TFT_BLACK);
  tft.println(WiFi.status() == WL_CONNECTED ? "wifi ok" : "wifi FAILED (offline mode)");
  ledStatusUpdate();
  loadConfig();
  refreshStates();
  ledStatusUpdate();
  lastHistFetch = millis();
  fetchPowerHistories();
  drawAll();
}

void loop() {
  updateBacklight();
  handleSerial();
  if (modalActive) { handleModalTouch(); delay(10); return; }
  handleTouch();
  if (millis() - lastCfgFetch > CFG_REFRESH_MS) {
    lastCfgFetch = millis();
    String body;
    if (fetchConfigBody(body) && body != cfgRaw && applyConfig(body)) {
      persistConfig(body);
      refreshStates();
      drawAll();
    }
  }
  if (numPowerCells && millis() - lastHistFetch > HIST_FETCH_MS) {
    lastHistFetch = millis();
    if (fetchPowerHistories()) drawAll();
  }
  unsigned long period = currentPage == boardPage ? 2000UL : 5000UL;
  if (WiFi.status() == WL_CONNECTED && millis() - lastRefresh > period) {
    lastRefresh = millis();
    if (currentPage == boardPage) {
      static unsigned long lastPing = 0;
      if (millis() - lastPing > 10000) { lastPing = millis(); haOk = haPing(); }
      ledStatusUpdate();
      updateBoardPage();
    } else {
      refreshStates();
      ledStatusUpdate();
      drawAll();
    }
  }
}
