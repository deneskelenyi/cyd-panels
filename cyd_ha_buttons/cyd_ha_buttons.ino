// Home Assistant touch button panel, multi-page + RGB control modal + board sensors
// Board: ESP32-3248S035C clone - ST7796 480x320 landscape, GT911 touch, LDR on GPIO34

#include <WiFi.h>
#include <HTTPClient.h>
#include <TFT_eSPI.h>
#include <TAMC_GT911.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <DHTesp.h>
#include <esp_timer.h>
#include "secrets.h"

#define TOUCH_SDA 33
#define TOUCH_SCL 32
#define TOUCH_INT 21
#define TOUCH_RST 25

#define GRID_COLS 4
#define GRID_ROWS 3
#define HEADER_H 0                // headerless: full-height grid, no top bar
#define MAX_BUTTONS (GRID_COLS * GRID_ROWS)
#define PAGER_CELL 3              // top-right grid cell is the pager on entity pages
#define BOARD_RELOAD_X 244        // Board page: visible pages.json reload card, left of the pager
#define BOARD_RELOAD_Y 8
#define BOARD_RELOAD_W 112
#define BOARD_RELOAD_H 88

// onboard RGB status LED (active LOW)
#define LED_R 4
#define LED_G 16
#define LED_B 17

TFT_eSPI tft = TFT_eSPI();
TAMC_GT911 tp(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, 480, 320);
HTTPClient http;

#include "entities.h"

String states[MAX_BUTTONS];
String states2[MAX_BUTTONS];   // secondary entity state for paired cells
uint8_t rgbVals[MAX_BUTTONS][3];
uint8_t brightVals[MAX_BUTTONS];
bool hasRgb[MAX_BUTTONS];
bool haOk = false;
int currentPage = 0;
unsigned long lastRefresh = 0;
unsigned long lastTap = 0;
unsigned long extraRefreshAt = 0;
bool touchWasDown = false;

// ---- power cells (page 1): live wattage + 24h sparkline ----
// 24h of samples (~1400 per entity at 1/min) is ~100KB of JSON, so the history
// response is scanned as a byte stream for "state":"..." values and downsampled
// on the fly - it is never fully parsed or buffered.
#define HIST_N 96
#define HIST_FETCH_MS (15UL * 60 * 1000)
// entity IDs live in entities.h (generated, gitignored) - see README
static const char* POWER_ENTS[2] = { POWER_HOUSE_METER, POWER_OFFICE_METER };
float hist[2][HIST_N];
uint8_t histN[2] = {0, 0};
unsigned long lastHistFetch = 0;

// ---- RGB modal state ----
bool modalActive = false;
int modalIdx = -1;
uint8_t mRed = 255, mGreen = 255, mBlue = 255, mBright = 255;
unsigned long lastColorSend = 0;
bool modalDown = false;

// ---- Board page ----
String boardVals[8];
String prevBoardVals[8];

// ---- ambient auto-dim: LDR on GPIO34 wired to GND with pull-up (dark = high reading) ----
#define LDR_PIN 34
#define BACKLIGHT_MIN 25        // never let the panel go fully dark
unsigned long lastAmbRead = 0;
float ambEma = 0;
int lastBacklightDuty = -1;
int backlightPct = 100;

// ---- DHT11 climate sensor on GPIO22 (Extended IO header) ----
#define DHT_PIN 22
DHTesp dht;
float dhtTemp = 0, dhtHum = 0;
bool dhtOk = false;
unsigned long lastDhtRead = 0;

void cellRect(int idx, int& x, int& y, int& w, int& h);  // fwd decl for drawPager

// ---- runtime config: pages.json from HA /local/, cached on LittleFS, built-in fallback ----
#define CFG_MAX_PAGES 12
#define CFG_MAX_CELLS 11
#define CELL_ID_LEN 56
#define CELL_LABEL_LEN 18
#define CFG_PATH "/pages.json"
#define CFG_URL_PATH "/local/cyd/pages.json"
#define CFG_REFRESH_MS 60000UL
#define CFG_MAX_BYTES 16384

struct RtCell { char id[CELL_ID_LEN]; char label[CELL_LABEL_LEN]; char id2[CELL_ID_LEN]; uint8_t type; };
struct RtPage { RtCell cells[CFG_MAX_CELLS]; char title[12]; int8_t builtin; int8_t hmode; uint8_t count; };

RtPage pages[CFG_MAX_PAGES];
RtPage pagesNew[CFG_MAX_PAGES];
int numPages = 0;
int cfgParsedCount = 0;
String cfgRaw;
unsigned long lastCfgFetch = 0;

struct PowerCell { uint8_t page; uint8_t cell; };
PowerCell powerCells[2];
uint8_t numPowerCells = 0;

RtCell* ents() { return pages[currentPage].cells; }
int entCount() { int c = pages[currentPage].count; return c < MAX_BUTTONS - 1 ? c : MAX_BUTTONS - 1; }  // pager cell eats one slot
bool isBoardPage() { return pages[currentPage].builtin == 1; }
bool isHapticPage() { return pages[currentPage].builtin == 2; }   // special test page
int cellOf(int entIdx) { return entIdx < PAGER_CELL ? entIdx : entIdx + 1; }   // entity index -> grid cell
int entOf(int cellIdx) { return cellIdx < PAGER_CELL ? cellIdx : cellIdx - 1; } // grid cell -> entity index

void setAuth() {
  http.addHeader("Authorization", String("Bearer ") + HA_TOKEN);
}

String domainOf(const char* entityId) {
  String s = entityId;
  return s.substring(0, s.indexOf('.'));
}

bool isStateful(const char* entityId) {
  String d = domainOf(entityId);
  return d == "light" || d == "switch" || d == "fan" || d == "input_boolean" ||
         d == "cover" || d == "media_player" || d == "automation" || d == "lock";
}

String serviceFor(const char* entityId, const char* state) {
  String d = domainOf(entityId);
  if (d == "scene" || d == "script") return "turn_on";
  if (d == "button") return "press";
  if (d == "media_player") return "media_play_pause";
  if (d == "cover") return (String(state) == "open") ? "close_cover" : "open_cover";
  if (d == "lock") return (String(state) == "locked") ? "unlock" : "lock";
  return "toggle";
}

bool haCall(const char* entityId, const char* service) {
  String url = String(HA_URL) + "/api/services/" + domainOf(entityId) + "/" + service;
  http.begin(url);
  setAuth();
  http.addHeader("Content-Type", "application/json");
  String body = String("{\"entity_id\":\"") + entityId + "\"}";
  int code = http.POST(body);
  http.end();
  haOk = (code >= 200 && code < 300);
  return haOk;
}

void refreshStates() {
  int n = entCount();
  haOk = true;
  for (int i = 0; i < n; i++) {
    states[i] = "unknown";
    hasRgb[i] = false;
    brightVals[i] = 255;
    String url = String(HA_URL) + "/api/states/" + ents()[i].id;
    http.begin(url);
    setAuth();
    http.setTimeout(3000);
    int code = http.GET();
    if (code == 200) {
      JsonDocument doc;
      DeserializationError err = deserializeJson(doc, http.getString());
      if (!err) {
        const char* st = doc["state"];
        if (st && *st) states[i] = st;
        int br = doc["attributes"]["brightness"] | -1;
        if (br >= 0) brightVals[i] = br > 255 ? 255 : br;
        JsonArray rgb = doc["attributes"]["rgb_color"];
        if (rgb && rgb.size() >= 3) {
          rgbVals[i][0] = rgb[0].as<int>();
          rgbVals[i][1] = rgb[1].as<int>();
          rgbVals[i][2] = rgb[2].as<int>();
          hasRgb[i] = true;
        }
      } else {
        haOk = false;
      }
    } else {
      haOk = false;
      Serial.printf("state fail %d for %s\n", code, ents()[i].id);
    }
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


int powerSlot(const char* id) {
  for (int i = 0; i < 2; i++) if (!strcmp(id, POWER_ENTS[i])) return i;
  return -1;
}

// RFC1123 server date from HA's HTTP Date header -> epoch (LAN clock, no NTP)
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
  // days-from-civil (no timegm/TZ dependence on this core)
  long y = year - (mo <= 1);
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (unsigned)(mo + (mo > 1 ? -2 : 10)) + 2) / 5 + (unsigned)day - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  out = (time_t)((era * 146097 + (long)doe - 719468) * 86400 + hh * 3600 + mm * 60 + ss);
  return out > 100000;
}

// fetch 24h history for one power entity into hist[slot], downsampled to <= HIST_N
bool fetchHistory(int slot) {
  const char* entId = pages[powerCells[slot].page].cells[powerCells[slot].cell].id;
  static const char* HDRS[] = {"Date"};
  http.collectHeaders(HDRS, 1);
  http.begin(String(HA_URL) + "/api/states/" + entId);   // tiny request, we want its Date header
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
  String url = String(HA_URL) + "/api/history/period/" + iso +
               "?filter_entity_id=" + entId + "&minimal_response";
  http.begin(url);
  setAuth();
  http.setTimeout(8000);
  if (http.GET() != 200) { http.end(); return false; }
  int total = http.getSize();
  WiFiClient* s = http.getStreamPtr();
  static const char* KEY = "\"state\":\"";
  char tail[16] = {0};
  int oldTail = 0, keyPos = 0, vN = 0, keepEvery = 15;   // ~1 sample/min -> ~96 pts/24h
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
              if (n >= HIST_N) {   // denser than expected: drop every other point, widen stride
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
    for (int i = 0; i < keep; i++) {          // carry trailing bytes across chunk boundary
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

// power cell body: label, live watts, 24h sparkline strip at the bottom
void drawPowerCell(int idx, bool pressed) {
  int x, y, w, h;
  cellRect(cellOf(idx), x, y, w, h);
  int slot = -1;
  for (uint8_t k = 0; k < numPowerCells; k++)
    if (powerCells[k].page == currentPage && powerCells[k].cell == idx) slot = k;
  uint16_t fill = pressed ? 0x39E7 : 0x10A2;
  uint16_t lineCol = slot == 0 ? TFT_GREEN : TFT_CYAN;
  tft.fillRoundRect(x, y, w, h, 8, fill);
  tft.drawRoundRect(x, y, w, h, 8, TFT_CYAN);

  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, fill);
  String label = ents()[idx].label;
  while (label.length() > 1 && tft.textWidth(label) > w - 40) label.remove(label.length() - 1);
  tft.setCursor(x + 6, y + 6);
  tft.print(label);
  tft.setTextColor(TFT_DARKGREY, fill);
  tft.setCursor(x + w - 28, y + 6);
  tft.print("24h");

  bool numeric = states[idx].length() > 0 &&
                 (isdigit((uint8_t)states[idx][0]) || states[idx][0] == '-');
  String v = numeric ? String(lroundf(states[idx].toFloat())) + " W" : "--";
  tft.setTextSize(3);
  tft.setTextColor(TFT_WHITE, fill);
  tft.setCursor(x + (w - tft.textWidth(v)) / 2, y + 24);
  tft.print(v);

  int sy = y + h - 26, sh = 19, n = histN[slot];
  if (n >= 2) {
    float lo = hist[slot][0], hi = hist[slot][0];
    for (int i = 1; i < n; i++) {
      if (hist[slot][i] < lo) lo = hist[slot][i];
      if (hist[slot][i] > hi) hi = hist[slot][i];
    }
    if (hi - lo < 1.0f) hi = lo + 1.0f;
    int px = x + 6;
    int py = sy + sh - (int)((hist[slot][0] - lo) * sh / (hi - lo));
    for (int i = 1; i < n; i++) {
      int nx = x + 6 + (w - 12) * i / (n - 1);
      int ny = sy + sh - (int)((hist[slot][i] - lo) * sh / (hi - lo));
      tft.drawLine(px, py, nx, ny, lineCol);
      px = nx; py = ny;
    }
  } else {
    tft.setTextSize(1);
    tft.setTextColor(TFT_DARKGREY, fill);
    String m = "fetching 24h...";
    tft.setCursor(x + (w - tft.textWidth(m)) / 2, sy + 6);
    tft.print(m);
  }
}


// ---------------- config: fetch -> parse -> LittleFS cache -> built-in fallback ----------------
// Edit pages.json in HA (config/www/cyd/pages.json); the panel picks it up within
// CFG_REFRESH_MS. A broken edit is ignored (previous config keeps running). When HA
// is unreachable at boot, the last cached copy on LittleFS is used.
void rebuildPowerIndex() {
  numPowerCells = 0;
  for (uint8_t p = 0; p < numPages && numPowerCells < 2; p++)
    for (uint8_t c = 0; c < pages[p].count && numPowerCells < 2; c++)
      if (pages[p].cells[c].type == 1) { powerCells[numPowerCells].page = p; powerCells[numPowerCells].cell = c; numPowerCells++; }
}

// parser unit-tested on the desktop against pages.example.json
static bool parseConfig(const char* json, RtPage* out, int* outCount) {
  memset(out, 0, sizeof(RtPage) * CFG_MAX_PAGES);
  JsonDocument doc;
  if (deserializeJson(doc, json)) return false;
  if ((int)(doc["version"] | 0) < 1) return false;
  JsonArrayConst pgs = doc["pages"].as<JsonArrayConst>();
  if (!pgs || pgs.size() == 0 || pgs.size() > CFG_MAX_PAGES) return false;
  int n = 0;
  for (JsonObjectConst p : pgs) {
    RtPage& rp = out[n];
    strlcpy(rp.title, p["title"] | "Page", sizeof(rp.title));
    const char* type = p["type"] | "entities";
    if (!strcmp(type, "board")) { rp.builtin = 1; n++; continue; }
    if (!strcmp(type, "haptics")) { rp.builtin = 2; rp.hmode = p["mode"] | 0; n++; continue; }
    JsonArrayConst cells = p["cells"].as<JsonArrayConst>();
    if (!cells) continue;
    if (cells.size() > CFG_MAX_CELLS) return false;
    int c = 0;
    for (JsonObjectConst cell : cells) {
      const char* e = cell["entity"] | cell["entity_id"] | "";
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

bool applyConfig(const String& body) {
  if (body.length() == 0 || body.length() > CFG_MAX_BYTES) return false;
  if (!parseConfig(body.c_str(), pagesNew, &cfgParsedCount)) return false;
  memcpy(pages, pagesNew, sizeof(RtPage) * CFG_MAX_PAGES);
  numPages = cfgParsedCount;
  if (currentPage >= numPages) currentPage = 0;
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

// compiled-in pages (entities.h) = the factory fallback and the HA-down safety net
void applyBuiltinConfig() {
  numPages = 0;
  for (int p = 0; p < NUM_PAGES && p < CFG_MAX_PAGES; p++) {
    RtPage& rp = pages[numPages];
    memset(&rp, 0, sizeof(rp));
    strlcpy(rp.title, PAGES[p].title, sizeof(rp.title));
    if (PAGES[p].count == 0) { rp.builtin = 1; numPages++; continue; }
    if (PAGES[p].count < 0) {
      rp.builtin = 2;
      switch (PAGES[p].count) {
        case -2: rp.hmode = 1; break;
        case -3: rp.hmode = 2; break;
        case -4: rp.hmode = 3; break;
        case -5: rp.hmode = 4; break;
        default: rp.hmode = 0;
      }
      numPages++; continue;
    }
    int cnt = PAGES[p].count < CFG_MAX_CELLS ? PAGES[p].count : CFG_MAX_CELLS;
    for (int i = 0; i < cnt; i++) {
      const HaEntity& e = PAGES[p].entities[i];
      strlcpy(rp.cells[i].id, e.id, CELL_ID_LEN);
      strlcpy(rp.cells[i].label, e.label, CELL_LABEL_LEN);
      if (e.id2) strlcpy(rp.cells[i].id2, e.id2, CELL_ID_LEN);
      rp.cells[i].type = powerSlot(e.id) >= 0 ? 1 : 0;
    }
    rp.count = cnt;
    numPages++;
  }
  rebuildPowerIndex();
  cfgRaw = "";   // a later successful fetch must re-apply even with identical content
}

void loadConfig() {
  String body;
  if (fetchConfigBody(body) && applyConfig(body)) {
    persistConfig(body);
    Serial.println("config: applied from HA");
    return;
  }
  String cached = readConfigCache();
  if (cached.length() && applyConfig(cached)) {
    Serial.println("config: applied from LittleFS cache");
    return;
  }
  applyBuiltinConfig();
  Serial.println("config: using built-in pages");
}

void refreshConfig() {          // called every CFG_REFRESH_MS from the loop
  String body;
  if (!fetchConfigBody(body) || body == cfgRaw) return;
  if (applyConfig(body)) {
    persistConfig(body);
    Serial.println("config: updated from HA");
    if (modalActive) { modalActive = false; modalIdx = -1; }
    refreshStates();
    refreshBoardPage();
    drawAll();
    for (int i = 0; i < MAX_BUTTONS; i++) snapshotCell(i);
  }
}

// Board page pager left half: re-fetch pages.json on demand. Flashes the pager
// either way so a no-change or failed reload still gives feedback.
void forceConfigReload() {
  tft.fillRoundRect(BOARD_RELOAD_X, BOARD_RELOAD_Y, BOARD_RELOAD_W, BOARD_RELOAD_H, 8, 0x39E7);
  delay(150);
  drawBoardReload();
  String body;
  if (fetchConfigBody(body) && body != cfgRaw && applyConfig(body)) {
    persistConfig(body);
    Serial.println("config: manual reload applied");
    refreshStates();
    refreshBoardPage();
    drawAll();
    for (int i = 0; i < MAX_BUTTONS; i++) snapshotCell(i);
  } else {
    Serial.println("config: manual reload (no change or fetch failed)");
  }
}

bool stateIsOn(const String& st) {
  return st == "on" || st == "open" || st == "playing" || st == "home" || st == "unlocked";
}

// pager cell: page n/m + page title + HA status dot
void drawPager() {
  int x, y, w, h;
  cellRect(PAGER_CELL, x, y, w, h);
  tft.fillRoundRect(x, y, w, h, 8, 0x2104);
  tft.drawRoundRect(x, y, w, h, 8, TFT_CYAN);
  tft.setTextSize(3);
  tft.setTextColor(TFT_CYAN, 0x2104);
  String s = String(currentPage + 1) + "/" + numPages;
  tft.setCursor(x + (w - tft.textWidth(s)) / 2, y + 16);
  tft.print(s);
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, 0x2104);
  String t = pages[currentPage].title;
  while (t.length() > 1 && tft.textWidth(t) > w - 10) t.remove(t.length() - 1);
  tft.setCursor(x + (w - tft.textWidth(t)) / 2, y + 48);
  tft.print(t);
  tft.fillCircle(x + w - 17, y + 17, 8, haOk ? 0x07E0 : 0xF800);
  tft.drawCircle(x + w - 17, y + 17, 8, TFT_WHITE);
}

// cell geometry helper (grid cells)
void cellRect(int idx, int& x, int& y, int& w, int& h) {
  int col = idx % GRID_COLS, row = idx / GRID_COLS;
  int cw = 480 / GRID_COLS, ch = (320 - HEADER_H) / GRID_ROWS;
  x = col * cw + 4;
  y = HEADER_H + row * ch + 4;
  w = cw - 8;
  h = ch - 8;
}

void drawCell(int idx, bool pressed) {
  if (ents()[idx].type == 1) { drawPowerCell(idx, pressed); return; }
  int x, y, w, h;
  cellRect(cellOf(idx), x, y, w, h);

  bool stateful = isStateful(ents()[idx].id);
  bool on = stateful && (stateIsOn(states[idx]) || stateIsOn(states2[idx]));
  bool rgbOn = on && hasRgb[idx];

  uint16_t fill = pressed ? 0x39E7 : 0x10A2;
  uint16_t frame = pressed ? TFT_WHITE : (stateful ? (on ? TFT_GREEN : TFT_DARKGREY) : TFT_CYAN);
  if (rgbOn) fill = tft.color565(rgbVals[idx][0], rgbVals[idx][1], rgbVals[idx][2]);
  int lum = (rgbVals[idx][0] * 299 + rgbVals[idx][1] * 587 + rgbVals[idx][2] * 114) / 1000;
  uint16_t textCol = rgbOn ? (lum > 140 ? TFT_BLACK : TFT_WHITE) : TFT_WHITE;
  uint16_t stateCol = rgbOn ? (lum > 140 ? 0x4228 : 0x7BEF) : (on ? TFT_GREEN : TFT_LIGHTGREY);

  tft.fillRoundRect(x, y, w, h, 8, fill);
  tft.drawRoundRect(x, y, w, h, 8, frame);

  tft.setTextSize(2);
  tft.setTextColor(textCol, fill);
  String label = ents()[idx].label;
  while (label.length() > 1 && tft.textWidth(label) > w - 34) label.remove(label.length() - 1);
  int tx = x + (w - tft.textWidth(label)) / 2;
  int ty = y + (h - 16) / 2 - (stateful ? 7 : 0);
  tft.setCursor(tx, ty);
  tft.print(label);

  if (stateful) {
    String st;
    if (domainOf(ents()[idx].id) == "scene") {
      st = "SCENE";
      stateCol = TFT_CYAN;
    } else {
      st = states[idx];
      st.toUpperCase();
    }
    tft.setTextSize(1);
    tft.setTextColor(stateCol, fill);
    int sx = x + (w - tft.textWidth(st)) / 2;
    tft.setCursor(sx, ty + 24);
    tft.print(st);
  }

  // settings corner on RGB-capable cells
  if (hasRgb[idx]) {
    int cx = x + w - 30, cy = y + h - 30;
    tft.fillTriangle(cx, cy + 26, cx + 26, cy + 26, cx + 26, cy, TFT_YELLOW);
    tft.setTextSize(2);
    tft.setTextColor(TFT_BLACK, TFT_YELLOW);
    tft.setCursor(cx + 9, cy + 8);
    tft.print("*");
  }
}

void refreshBoardPage() {
  unsigned long s = millis() / 1000;
  boardVals[0] = String(temperatureRead(), 1) + " C";                              // die temp
  boardVals[1] = String(ESP.getFreeHeap() / 1024) + "K free";                      // memory line 1
  boardVals[2] = "up " + String(s / 3600) + "h " + String((s % 3600) / 60) + "m";  // memory line 2
  boardVals[3] = WiFi.localIP().toString();                                        // network line 1
  boardVals[4] = String(WiFi.RSSI()) + " dBm";                                     // network line 2
  boardVals[5] = dhtOk ? String(dhtTemp, 1) + " C" : "DHT error";                  // climate line 1
  boardVals[6] = dhtOk ? String(dhtHum, 0) + " %" : "--";                          // climate line 2
  boardVals[7] = String((int)ambEma) + ", " + backlightPct + "% bl";               // ambient
}

static const char* BOARD_LABELS[] = {"ESP32 die temp", "Memory", "Network", "Climate", "Ambient light"};
static const uint8_t BOARD_SLOT[] = {0, 2, 3, 4, 5};   // slot 1 (top-right) is the pager card

// data lines per card: card 0 -> [0], cards 1-3 -> two lines starting at 2c-1, card 4 -> [7]
int boardBase(int c) { return c == 0 ? 0 : (c == 4 ? 7 : 2 * c - 1); }
int boardLines(int c) { return (c >= 1 && c <= 3) ? 2 : 1; }

void drawBoardCard(int c) {
  int slot = BOARD_SLOT[c];
  int x = 12 + (slot % 2) * 232, y = 8 + (slot / 2) * 96;
  int w = 224, h = 88;
  tft.fillRoundRect(x, y, w, h, 8, 0x10A2);
  tft.drawRoundRect(x, y, w, h, 8, TFT_CYAN);
  tft.setTextSize(2);
  tft.setTextColor(TFT_LIGHTGREY, 0x10A2);
  tft.setCursor(x + 12, y + 10);
  tft.print(BOARD_LABELS[c]);
  int b = boardBase(c);
  if (boardLines(c) == 2) {
    tft.setTextColor(TFT_WHITE, 0x10A2);
    tft.setCursor(x + 12, y + 36);
    tft.print(boardVals[b]);
    tft.setTextColor(TFT_LIGHTGREY, 0x10A2);
    tft.setCursor(x + 12, y + 58);
    tft.print(boardVals[b + 1]);
  } else {
    String v = boardVals[b];
    tft.setTextSize(3);
    if (tft.textWidth(v) > w - 24) tft.setTextSize(2);   // shrink long values instead of truncating
    while (v.length() > 1 && tft.textWidth(v) > w - 24) v.remove(v.length() - 1);
    tft.setCursor(x + 12, y + 42);
    tft.print(v);
  }
}

void drawBoardReload() {
  tft.fillRoundRect(BOARD_RELOAD_X, BOARD_RELOAD_Y, BOARD_RELOAD_W, BOARD_RELOAD_H, 8, 0x10A2);
  tft.drawRoundRect(BOARD_RELOAD_X, BOARD_RELOAD_Y, BOARD_RELOAD_W, BOARD_RELOAD_H, 8, TFT_CYAN);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, 0x10A2);
  tft.setCursor(BOARD_RELOAD_X + 12, BOARD_RELOAD_Y + 24);
  tft.print("Reload");
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, 0x10A2);
  tft.setCursor(BOARD_RELOAD_X + 12, BOARD_RELOAD_Y + 48);
  tft.print("pages.json");
}

void drawBoardPage() {
  for (int c = 0; c < 5; c++) drawBoardCard(c);
  drawBoardReload();
  drawPager();
  tft.setTextSize(1);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(12, 302);
  tft.print("Reload card = fetch pages.json. Pager = pages. Tap card = refresh. DHT11 on GPIO22.");
}

// repaint only cards whose values changed, so the page stays alive without flicker
void updateBoardPage() {
  for (int i = 0; i < 8; i++) prevBoardVals[i] = boardVals[i];
  refreshBoardPage();
  for (int c = 0; c < 5; c++) {
    bool changed = false;
    for (int k = 0; k < boardLines(c); k++) {
      int i = boardBase(c) + k;
      if (prevBoardVals[i] != boardVals[i]) changed = true;
    }
    if (changed) drawBoardCard(c);
  }
}

// ---------------- haptic effects (actuator on the speaker amp, GPIO26) ----------------
// Low frequencies (35-90Hz) keep the panel from audibly singing; per-step PWM duty
// shapes amplitude like the Taptic Engine's envelopes (attack/decay, not hard on/off).
// Step = {freq Hz, ms, duty 0-255}; duty 0 = silent gap. Non-blocking player.
#define HAP_PIN 26
#define HAP_MAX_STEPS 14
#define HAP_STRIP_Y 294
struct HapStep { uint16_t freq; uint16_t ms; uint8_t duty; };

static const HapStep HAP_EFFECTS[12][HAP_MAX_STEPS] = {
  // Tactile-first set for a voice-coil surface exciter: every fundamental <= 60Hz
  // (below panel sound-radiating modes), short shaped bursts instead of sustained
  // tones, modest peak duty. The hand reads transients; the ear barely does.
  {{60, 6, 170}, {46, 16, 220}},                                                             // 0 Tap
  {{55, 8, 150}, {42, 28, 220}, {0, 90, 0}, {55, 8, 150}, {42, 28, 220}},                     // 1 Tap x2
  {{55, 8, 150}, {42, 28, 220}, {0, 70, 0}, {55, 8, 150}, {42, 28, 220},
   {0, 70, 0}, {55, 8, 150}, {42, 28, 220}},                                                 // 2 Tap x3
  {{45, 10, 180}, {35, 60, 240}},                                                            // 3 Thump
  {{30, 60, 120}, {38, 60, 170}, {48, 90, 220}},                                             // 4 Whoomp
  {{58, 18, 130}, {0, 22, 0}, {58, 18, 130}, {0, 22, 0}, {58, 18, 130}, {0, 22, 0},
   {58, 18, 130}, {0, 22, 0}, {58, 18, 130}, {0, 22, 0}, {58, 18, 130}, {0, 22, 0}},          // 5 Texture
  {{40, 250, 170}},                                                                          // 6 Rumble
  {{38, 12, 200}, {32, 70, 235}},                                                            // 7 Deep
  {{50, 60, 220}, {0, 90, 0}, {40, 110, 200}},                                               // 8 Heartbeat
  {{45, 10, 180}, {35, 60, 240}, {0, 100, 0}, {38, 50, 190}},                                // 9 ThumpEcho
  {{60, 15, 190}, {0, 35, 0}, {48, 20, 190}, {0, 35, 0},
   {60, 15, 190}, {0, 35, 0}, {48, 20, 190}},                                                // 10 TickTock
  {{55, 8, 150}, {42, 22, 200}, {0, 60, 0}, {55, 8, 150}, {42, 22, 200},
   {0, 60, 0}, {55, 8, 150}, {42, 22, 200}, {0, 140, 0}, {38, 120, 210}},                    // 11 SOS
};
static const uint8_t HAP_LEN[12] = {2, 5, 8, 2, 3, 12, 1, 2, 3, 4, 7, 10};
static const char* HAP_NAMES[12] = {
  "Tap", "Tap x2", "Tap x3", "Thump", "Whoomp", "Texture",
  "Rumble", "Deep", "Heartbeat", "ThumpEcho", "TickTock", "SOS"
};

// frequency-sweep test pages: one pure tone per button, 400ms @ duty 210
static const uint16_t LOW_FREQS[12]  = { 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 70 };
static const uint16_t HIGH_FREQS[12] = { 80, 120, 180, 270, 400, 600, 900, 1400, 2100, 3200, 5000, 7500 };
static const uint16_t SUB_FREQS[12]  = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 17 };

// high-frequency twin of the quiet effect set (150-500Hz)
static const HapStep HAPFX_HI[12][HAP_MAX_STEPS] = {
  {{250, 22, 210}},                                                              // 0 Click
  {{250, 20, 210}, {0, 70, 0}, {250, 20, 210}},                                   // 1 DblClick
  {{250, 18, 210}, {0, 55, 0}, {250, 18, 210}, {0, 55, 0}, {250, 18, 210}},        // 2 TriClick
  {{350, 10, 255}, {500, 28, 150}},                                              // 3 Pop
  {{300, 16, 220}, {0, 26, 0}, {300, 16, 220}, {0, 26, 0},
   {300, 16, 220}, {0, 26, 0}, {300, 16, 220}, {0, 26, 0},
   {300, 16, 220}, {0, 26, 0}, {300, 16, 220}, {0, 26, 0}},                        // 4 Drag
  {{200, 350, 230}},                                                             // 5 Buzz
  {{180, 900, 230}},                                                             // 6 Long
  {{150, 70, 200}, {220, 70, 210}, {320, 70, 220}, {450, 90, 235}},               // 7 Rise
  {{450, 70, 235}, {320, 70, 220}, {220, 70, 210}, {150, 90, 200}},               // 8 Fall
  {{260, 55, 240}, {0, 75, 0}, {200, 120, 225}},                                  // 9 Heartbeat
  {{300, 22, 210}, {0, 45, 0}, {220, 22, 210}, {0, 45, 0},
   {300, 22, 210}, {0, 45, 0}, {220, 22, 210}},                                   // 10 TickTock
  {{260, 25, 220}, {0, 55, 0}, {260, 25, 220}, {0, 55, 0}, {260, 25, 220},
   {0, 120, 0}, {150, 260, 230}},                                                // 11 SOS
};

// page count selects the mode: -1 = quiet effects, -2 = low sweep, -3 = high sweep,
// -4 = high-freq effects, -5 = sub sweep
int hapticMode() { return pages[currentPage].hmode; }

// runtime copy of the playing effect (sweeps synthesize a single step here)
HapStep liveSteps[HAP_MAX_STEPS];
uint8_t liveLen = 0;

bool hapActive = false;
int hapEffect = -1;
int hapStep = 0;
unsigned long hapStepEnd = 0;
unsigned long hapCooldownUntil = 0;   // re-trigger guard (see hapticLoad)
volatile bool hapRedraw = false;      // player -> loop: refresh the haptics cell

// Hardware kill-switch: the main loop can be blocked for seconds by HA HTTP
// calls after a tap, and the PWM would keep droning the current step the whole
// time. A one-shot esp_timer stops the amp exactly when the effect should end,
// independent of the loop. (Runs in timer-task context; ledcWrite is safe.)
esp_timer_handle_t hapKillTimer = NULL;
void hapKillCb(void*) {
  ledcWrite(HAP_PIN, 0);
  hapActive = false;
  hapCooldownUntil = millis() + 200;
  hapRedraw = true;
}

// RGB LED = connectivity status lamp: faint green (HA ok), red (HA unreachable),
// orange (WiFi connecting). A tap briefly overrides it with a blue blink, then the
// timer restores the status color. Everything faint PWM duty; full power is blinding.
esp_timer_handle_t ledFlashTimer = NULL;
unsigned long ledFlashEnd = 0;
unsigned long lastLedStatus = 0;
int8_t linkLedOverride = -1;   // P1 serial link LED demo: -1 auto, 0 off, 1 red, 2 green, 3 blue

void ledShowStatus() {
  if ((long)(millis() - ledFlashEnd) < 0) return;   // tap blink in progress
  if (linkLedOverride >= 0) {                       // serial-link demo owns the LED
    ledcWrite(LED_R, linkLedOverride == 1 ? 128 : 255);
    ledcWrite(LED_G, linkLedOverride == 2 ? 128 : 255);
    ledcWrite(LED_B, linkLedOverride == 3 ? 128 : 255);
    return;
  }
  uint8_t r = 255, g = 255, b = 255;
  if (WiFi.status() != WL_CONNECTED) { r = 251; g = 253; }   // faint orange
  else if (haOk) { g = 252; }                                // faint green
  else { r = 252; }                                          // faint red
  ledcWrite(LED_R, r);
  ledcWrite(LED_G, g);
  ledcWrite(LED_B, b);
}

void ledFlashOffCb(void*) { ledShowStatus(); }

// soft blue blink paired with the tap tick; not a flashbang
void tapFlash() {
  ledFlashEnd = millis() + 45;
  ledcWrite(LED_R, 255);
  ledcWrite(LED_G, 251);
  ledcWrite(LED_B, 246);
  if (ledFlashTimer) {
    esp_timer_stop(ledFlashTimer);
    esp_timer_start_once(ledFlashTimer, 45000);
  }
}

// same 4x3 grid as the entity pages, shrunk to leave the bottom strip for the pager
void hapticCellRect(int idx, int& x, int& y, int& w, int& h) {
  int col = idx % GRID_COLS, row = idx / GRID_COLS;
  int cw = 480 / GRID_COLS, ch = (HAP_STRIP_Y - 4) / GRID_ROWS;
  x = col * cw + 4;
  y = row * ch + 4;
  w = cw - 8;
  h = ch - 8;
}

void drawHapticCell(int i) {
  int x, y, w, h;
  hapticCellRect(i, x, y, w, h);
  bool active = hapActive && hapEffect == i;
  uint16_t fill = active ? 0x39E7 : 0x10A2;
  tft.fillRoundRect(x, y, w, h, 8, fill);
  tft.drawRoundRect(x, y, w, h, 8, active ? TFT_GREEN : TFT_CYAN);
  tft.setTextSize(2);
  tft.setTextColor(active ? TFT_GREEN : TFT_WHITE, fill);
  int mode = hapticMode();
  String n;
  if (mode == 0 || mode == 3) n = HAP_NAMES[i];
  else n = String(mode == 1 ? LOW_FREQS[i] : (mode == 2 ? HIGH_FREQS[i] : SUB_FREQS[i])) + "Hz";
  while (n.length() > 1 && tft.textWidth(n) > w - 10) n.remove(n.length() - 1);
  tft.setCursor(x + (w - tft.textWidth(n)) / 2, y + (h - 16) / 2);
  tft.print(n);
}

void drawHapticPage() {
  for (int i = 0; i < 12; i++) drawHapticCell(i);
  // bottom strip: prev pill (left), page n/m (center), next pill (right)
  tft.fillRoundRect(12, HAP_STRIP_Y, 120, 24, 6, 0x2104);
  tft.drawRoundRect(12, HAP_STRIP_Y, 120, 24, 6, TFT_CYAN);
  tft.fillRoundRect(348, HAP_STRIP_Y, 120, 24, 6, 0x2104);
  tft.drawRoundRect(348, HAP_STRIP_Y, 120, 24, 6, TFT_CYAN);
  tft.setTextSize(2);
  tft.setTextColor(TFT_CYAN, 0x2104);
  tft.setCursor(66, HAP_STRIP_Y + 5);
  tft.print("<");
  tft.setCursor(402, HAP_STRIP_Y + 5);
  tft.print(">");
  String s = String(currentPage + 1) + "/" + numPages;
  tft.setCursor((480 - tft.textWidth(s)) / 2, HAP_STRIP_Y + 5);
  tft.print(s);
}

void hapPlayStep() {
  const HapStep& st = liveSteps[hapStep];
  if (st.freq == 0 || st.duty == 0) { ledcWrite(HAP_PIN, 0); return; }
  ledcWriteTone(HAP_PIN, st.freq);
  ledcWrite(HAP_PIN, st.duty);
}

// load effect e into the player and start it (no drawing). Returns false when a
// guard blocks it: one effect at a time + post-effect cooldown. The exciter shakes
// the display and the touch chip reads that as phantom taps - without the guard at
// THIS level (covers every caller, incl. the nav strip) they chain into an endless
// tap loop.
bool hapticLoad(int e) {
  if (e < 0 || e >= 12) return false;
  if (hapActive || (long)(millis() - hapCooldownUntil) < 0) return false;
  hapActive = true;
  hapEffect = e;
  hapStep = 0;
  int mode = hapticMode();
  if (mode == 0 || mode == 3) {
    memcpy(liveSteps, mode == 0 ? HAP_EFFECTS[e] : HAPFX_HI[e], sizeof(HapStep) * HAP_LEN[e]);
    liveLen = HAP_LEN[e];
  } else if (mode == 4 && SUB_FREQS[e] < 10) {
    // True 2-9Hz drive is near-DC: a voice coil there is just its few-ohm DC
    // resistance, so the amp dumps maximum current (and heat) and the 5V rail
    // sags until the brownout detector reboots the board.
    // Gate a 35Hz carrier at the labeled rate instead: same felt rhythm, no stall.
    uint16_t period = 1000 / SUB_FREQS[e];
    uint16_t onMs = period * 2 / 5;
    int pairs = constrain(2000 / (int)period, 2, HAP_MAX_STEPS / 2);
    liveLen = 0;
    for (int k = 0; k < pairs && liveLen < HAP_MAX_STEPS - 1; k++) {
      liveSteps[liveLen++] = HapStep{ 35, onMs, 210 };
      liveSteps[liveLen++] = HapStep{ 0, (uint16_t)(period - onMs), 0 };
    }
  } else {
    uint16_t f = mode == 1 ? LOW_FREQS[e] : (mode == 2 ? HIGH_FREQS[e] : SUB_FREQS[e]);
    liveSteps[0] = HapStep{ f, 400, 210 };
    liveLen = 1;
  }
  hapStepEnd = millis() + liveSteps[0].ms;
  hapPlayStep();
  uint32_t totalMs = 0;
  for (int i = 0; i < liveLen; i++) totalMs += liveSteps[i].ms;
  if (hapKillTimer) {
    esp_timer_stop(hapKillTimer);
    esp_timer_start_once(hapKillTimer, (uint64_t)totalMs * 1000);
  }
  return true;
}

void hapticStart(int e) {   // haptics-page button: play + highlight cells
  bool wasActive = hapActive;
  int oldEffect = hapEffect;
  if (!hapticLoad(e)) return;
  if (isHapticPage()) {
    if (wasActive && oldEffect != e) drawHapticCell(oldEffect);
    drawHapticCell(e);
  }
}

void hapticFeedback() {     // short tick + soft LED blink on UI presses
  if (hapticLoad(0)) tapFlash();
}

// The player runs on a 5ms esp_timer, NOT the main loop: the loop can freeze for
// seconds (HA HTTP, touch I2C glitches under vibration), and a loop-driven player
// sticks mid-effect - droning on a sounding step, silent on a gap step, button
// latched forever. The timer task keeps perfect time regardless of the loop.
esp_timer_handle_t hapPlayerTimer = NULL;

void hapPlayerCb(void*) {
  if (!hapActive) return;
  if ((long)(millis() - hapStepEnd) < 0) return;
  hapStep++;
  if (hapStep >= liveLen) {
    ledcWrite(HAP_PIN, 0);
    hapActive = false;
    hapCooldownUntil = millis() + 200;
    hapRedraw = true;          // loop-side redraws the cell when it wakes
    return;
  }
  hapPlayStep();
  hapStepEnd += liveSteps[hapStep].ms;
}

void hapticUpdate() {          // loop-side: only consumes pending cell redraws
  if (hapRedraw) {
    hapRedraw = false;
    if (isHapticPage()) drawHapticCell(hapEffect);
  }
}

void drawAll() {
  tft.fillScreen(TFT_BLACK);   // full erase kills modal/page leftovers
  if (isBoardPage()) {
    drawBoardPage();
    return;
  }
  if (isHapticPage()) {
    drawHapticPage();
    return;
  }
  for (int i = 0; i < entCount(); i++) drawCell(i, false);
  drawPager();
  for (int i = 0; i < MAX_BUTTONS; i++) snapshotCell(i);
}

// onboard LED is unused for now (too bright for a status light) - keep it off.
void boardLedOff() {
  digitalWrite(LED_R, HIGH);
  digitalWrite(LED_G, HIGH);
  digitalWrite(LED_B, HIGH);
}

// ---- incremental redraw: only repaint cells whose data changed ----
String dStates[MAX_BUTTONS];
String dStates2[MAX_BUTTONS];
uint8_t dRgbVals[MAX_BUTTONS][3];
uint8_t dBrightVals[MAX_BUTTONS];
bool dHasRgb[MAX_BUTTONS];

bool cellChanged(int i) {
  if (states[i] != dStates[i] || states2[i] != dStates2[i] || hasRgb[i] != dHasRgb[i] || brightVals[i] != dBrightVals[i]) return true;
  if (hasRgb[i] && (rgbVals[i][0] != dRgbVals[i][0] || rgbVals[i][1] != dRgbVals[i][1] || rgbVals[i][2] != dRgbVals[i][2])) return true;
  return false;
}

void snapshotCell(int i) {
  dStates[i] = states[i];
  dStates2[i] = states2[i];
  dHasRgb[i] = hasRgb[i];
  dBrightVals[i] = brightVals[i];
  memcpy(dRgbVals[i], rgbVals[i], 3);
}

void updateChangedCells() {
  if (isBoardPage()) {
    drawBoardPage();   // cards overwrite themselves; no full erase
    return;
  }
  for (int i = 0; i < entCount(); i++) {
    if (cellChanged(i)) {
      drawCell(i, false);
      snapshotCell(i);
    }
  }
}

void nextPage() {
  currentPage = (currentPage + 1) % numPages;
  Serial.printf("page %d: %s\n", currentPage, pages[currentPage].title);
  refreshStates();
  refreshBoardPage();
  drawAll();
}

void prevPage() {
  currentPage = (currentPage + numPages - 1) % numPages;
  Serial.printf("page %d: %s\n", currentPage, pages[currentPage].title);
  refreshStates();
  refreshBoardPage();
  drawAll();
}

// ---------------- RGB modal ----------------
static const uint8_t SWATCHES[9][3] = {
  {255, 0, 0}, {255, 140, 0}, {255, 255, 0}, {0, 255, 0}, {0, 255, 255},
  {0, 0, 255}, {128, 0, 255}, {255, 0, 128}, {255, 255, 255}
};

#define MODAL_X 30
#define MODAL_Y 30
#define MODAL_W 420
#define MODAL_H 264
#define PREV_X 55
#define PREV_Y 70
#define PREV_W 170
#define PREV_H 160
#define SL_X 300
#define SL_Y 70
#define SL_W 40
#define SL_H 160
#define SW_Y 245
#define SW_X0 50
#define SW_SZ 34
#define SW_GAP 6
#define CLOSE_X 420
#define CLOSE_Y 36

uint16_t dimColor(uint8_t r, uint8_t g, uint8_t b, uint8_t v) {
  return tft.color565((uint16_t)r * v / 255, (uint16_t)g * v / 255, (uint16_t)b * v / 255);
}

void sendModalColor(bool force) {
  if (!force && millis() - lastColorSend < 600) return;   // gentle for rate-limited cloud APIs (Govee)
  lastColorSend = millis();
  String url = String(HA_URL) + "/api/services/light/turn_on";
  http.begin(url);
  setAuth();
  http.addHeader("Content-Type", "application/json");
  char body[180];
  if (ents()[modalIdx].id2[0])
    snprintf(body, sizeof(body),
             "{\"entity_id\":[\"%s\",\"%s\"],\"rgb_color\":[%d,%d,%d],\"brightness\":%d}",
             ents()[modalIdx].id, ents()[modalIdx].id2, mRed, mGreen, mBlue, mBright);
  else
    snprintf(body, sizeof(body),
             "{\"entity_id\":\"%s\",\"rgb_color\":[%d,%d,%d],\"brightness\":%d}",
             ents()[modalIdx].id, mRed, mGreen, mBlue, mBright);
  int code = http.POST(body);
  http.end();
  haOk = (code >= 200 && code < 300);
  Serial.printf("color %s -> %d\n", ents()[modalIdx].id, code);
}

void drawRgbModal() {
  tft.fillRect(0, HEADER_H, 480, 320 - HEADER_H, 0x2104);  // dim
  tft.fillRoundRect(MODAL_X, MODAL_Y, MODAL_W, MODAL_H, 10, 0x18E3);
  tft.drawRoundRect(MODAL_X, MODAL_Y, MODAL_W, MODAL_H, 10, TFT_CYAN);

  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, 0x18E3);
  String t = String(ents()[modalIdx].label) + " color";
  tft.setCursor(MODAL_X + 15, MODAL_Y + 12);
  tft.print(t);

  tft.fillRect(CLOSE_X, CLOSE_Y, 22, 22, 0x18E3);
  tft.drawRect(CLOSE_X, CLOSE_Y, 22, 22, TFT_RED);
  tft.setTextColor(TFT_RED, 0x18E3);
  tft.setCursor(CLOSE_X + 6, CLOSE_Y + 4);
  tft.print("X");

  // preview
  tft.fillRect(PREV_X, PREV_Y, PREV_W, PREV_H, dimColor(mRed, mGreen, mBlue, mBright));
  tft.drawRect(PREV_X, PREV_Y, PREV_W, PREV_H, TFT_WHITE);
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, TFT_DARKGREY);
  String info = String(mRed) + "," + String(mGreen) + "," + String(mBlue) + " @" + String(mBright);
  tft.fillRect(PREV_X, PREV_Y + PREV_H - 22, PREV_W, 22, TFT_DARKGREY);
  tft.setCursor(PREV_X + 8, PREV_Y + PREV_H - 19);
  tft.print(info);

  // slider
  tft.fillRect(SL_X, SL_Y, SL_W, SL_H, TFT_DARKGREY);
  int fillH = (int)mBright * SL_H / 255;
  tft.fillRect(SL_X, SL_Y + SL_H - fillH, SL_W, fillH, dimColor(mRed, mGreen, mBlue, 255));
  tft.drawRect(SL_X, SL_Y, SL_W, SL_H, TFT_WHITE);
  int knobY = SL_Y + SL_H - fillH;
  tft.fillRect(SL_X - 5, knobY - 3, SL_W + 10, 6, TFT_WHITE);
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, 0x18E3);
  tft.setCursor(SL_X + 6, SL_Y - 14);
  tft.print("BRT");

  // swatches
  for (int i = 0; i < 9; i++) {
    int sx = SW_X0 + i * (SW_SZ + SW_GAP);
    tft.fillRect(sx, SW_Y, SW_SZ, SW_SZ, tft.color565(SWATCHES[i][0], SWATCHES[i][1], SWATCHES[i][2]));
    tft.drawRect(sx, SW_Y, SW_SZ, SW_SZ, TFT_WHITE);
  }
}

void openRgbModal(int idx) {
  modalIdx = idx;
  modalActive = true;
  modalDown = true;   // ignore the finger still held from the opening tap
  if (hasRgb[idx]) {
    mRed = rgbVals[idx][0]; mGreen = rgbVals[idx][1]; mBlue = rgbVals[idx][2];
  } else {
    mRed = mGreen = mBlue = 255;
  }
  mBright = brightVals[idx] ? brightVals[idx] : 255;
  drawRgbModal();
}

void closeRgbModal() {
  sendModalColor(true);          // final color FIRST - needs modalIdx still valid
  modalActive = false;
  modalIdx = -1;
  drawAll();                     // erase modal immediately, no leftovers
  refreshStates();               // then re-sync states in the background
  drawAll();
}

void handleModalTouch() {
  tp.read();
  bool down = tp.isTouched;
  if (!down) {
    if (modalDown) {          // finger just released: final send
      modalDown = false;
      sendModalColor(true);
    }
    return;
  }
  TP_Point p = tp.points[0];
  bool justPressed = !modalDown;
  modalDown = true;

  // close zone (X button only - outside taps no longer close, so drags
  // that slip past the panel edge can't kill the modal)
  if (p.x >= CLOSE_X - 6 && p.x <= CLOSE_X + 28 && p.y >= CLOSE_Y - 6 && p.y <= CLOSE_Y + 28) {
    if (justPressed) closeRgbModal();
    return;
  }
  // ignore anything outside the panel (but don't close)
  if (p.x < MODAL_X || p.x > MODAL_X + MODAL_W || p.y < MODAL_Y || p.y > MODAL_Y + MODAL_H) {
    return;
  }
  // swatch row
  if (p.y >= SW_Y && p.y <= SW_Y + SW_SZ) {
    int i = (p.x - SW_X0) / (SW_SZ + SW_GAP);
    int sx = SW_X0 + i * (SW_SZ + SW_GAP);
    if (i >= 0 && i < 9 && p.x >= sx && p.x <= sx + SW_SZ) {
      if (mRed != SWATCHES[i][0] || mGreen != SWATCHES[i][1] || mBlue != SWATCHES[i][2] || justPressed) {
        mRed = SWATCHES[i][0]; mGreen = SWATCHES[i][1]; mBlue = SWATCHES[i][2];
        drawRgbModal();
        sendModalColor(false);
      }
    }
    return;
  }
  // slider
  if (p.x >= SL_X - 12 && p.x <= SL_X + SL_W + 12 && p.y >= SL_Y - 8 && p.y <= SL_Y + SL_H + 8) {
    int v = map(constrain((int)p.y, SL_Y, SL_Y + SL_H), SL_Y, SL_Y + SL_H, 255, 0);
    if (v != mBright) {
      mBright = v;
      drawRgbModal();
      sendModalColor(false);
    }
    return;
  }
}

// ---------------- WiFi ----------------
void connectWiFi() {
  tft.setTextSize(2);
  tft.setTextColor(TFT_ORANGE, TFT_BLACK);
  tft.setCursor(15, 120);
  tft.print("Connecting to WiFi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 60) {
    delay(500);
    tries++;
  }
  tft.fillRect(15, 120, 300, 24, TFT_BLACK);
  if (WiFi.status() != WL_CONNECTED) {
    tft.setTextColor(TFT_RED, TFT_BLACK);
    tft.setCursor(15, 120);
    tft.print("WiFi FAILED - rebooting");
    delay(3000);
    ESP.restart();
  }
}

// ---------------- grid touch ----------------

// ---- P1 serial link (UART0, shared with the USB console) ----
// In:  newline-terminated "ping" or "led <0-3>"
// Out: {"hello":"cyd35"} at boot, {"pong":ms}, {"led":n}, {"tap":...,"svc":...}
char linkBuf[72];
uint8_t linkLen = 0;
void linkEmitTap(const char* id, const char* svc) {
  Serial.printf("{\"tap\":\"%s\",\"svc\":\"%s\"}\n", id, svc);
}
void handleSerialLink() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c != '\n') {
      if (linkLen < sizeof(linkBuf) - 1) linkBuf[linkLen++] = c;
      continue;
    }
    linkBuf[linkLen] = 0;
    linkLen = 0;
    if (!strcmp(linkBuf, "ping")) {
      Serial.printf("{\"pong\":%lu}\n", millis());
    } else if (!strncmp(linkBuf, "led ", 4)) {
      linkLedOverride = constrain(atoi(linkBuf + 4), 0, 3);
      ledShowStatus();
      Serial.printf("{\"led\":%d}\n", linkLedOverride);
    } else if (linkBuf[0]) {
      Serial.println("{\"err\":\"?\"}");
    }
  }
}

void handleTouch() {
  tp.read();
  bool down = tp.isTouched;
  bool freshPress = down && !touchWasDown;
  touchWasDown = down;
  if (!freshPress) return;
  if (tp.touches == 0) return;
  TP_Point p = tp.points[0];
  if (p.x < 0 || p.x >= 480 || p.y < 0 || p.y >= 320) return;
  if (millis() - lastTap < 300) return;
  lastTap = millis();

  if (isBoardPage()) {
    if (p.x >= BOARD_RELOAD_X && p.x < BOARD_RELOAD_X + BOARD_RELOAD_W &&
        p.y >= BOARD_RELOAD_Y && p.y < BOARD_RELOAD_Y + BOARD_RELOAD_H) {
      hapticFeedback();
      forceConfigReload();
      return;
    }
    int px, py, pw, ph;
    cellRect(PAGER_CELL, px, py, pw, ph);
    if (p.x >= px && p.x < px + pw && p.y >= py && p.y < py + ph) {
      hapticFeedback();
      nextPage();
      return;
    }
    hapticFeedback();
    updateBoardPage();
    return;
  }

  if (isHapticPage()) {
    if (p.y >= HAP_STRIP_Y) {          // bottom strip: left half = back, right half = next
      if (!hapActive && (long)(millis() - hapCooldownUntil) >= 0) {
        hapticFeedback();
        if (p.x < 240) prevPage(); else nextPage();
      }
      return;
    }
    int col = p.x * GRID_COLS / 480;
    int row = p.y * GRID_ROWS / (HAP_STRIP_Y - 4);
    int idx = row * GRID_COLS + col;
    if (idx >= 0 && idx < 12) hapticStart(idx);
    return;
  }

  int col = p.x * GRID_COLS / 480;
  int row = p.y * GRID_ROWS / 320;
  int cell = row * GRID_COLS + col;
  if (cell == PAGER_CELL) {
    hapticFeedback();
    nextPage();
    return;
  }
  int idx = entOf(cell);
  if (idx >= entCount()) return;
  hapticFeedback();

  // settings corner on RGB cells opens the color modal
  int x, y, w, h;
  cellRect(cell, x, y, w, h);
  if (hasRgb[idx] && p.x >= x + w - 28 && p.y >= y + h - 28) {
    openRgbModal(idx);
    return;
  }

  if (!isStateful(ents()[idx].id)) {   // read-out cells (power sensors): press flash only, no HA call
    drawCell(idx, true);
    delay(120);
    drawCell(idx, false);
    return;
  }



  drawCell(idx, true);
  bool combinedOn = stateIsOn(states[idx]) || stateIsOn(states2[idx]);
  String svc = serviceFor(ents()[idx].id, combinedOn ? "on" : "off");
  Serial.printf("tap %s -> %s\n", ents()[idx].id, svc.c_str());
  linkEmitTap(ents()[idx].id, svc.c_str());
  String d = domainOf(ents()[idx].id);
  if (svc == "toggle") {
    states[idx] = combinedOn ? "off" : "on";
    states2[idx] = states[idx];
    drawCell(idx, false);
  }
  haCall(ents()[idx].id, svc.c_str());
  if (ents()[idx].id2[0]) haCall(ents()[idx].id2, svc.c_str());
  extraRefreshAt = millis() + 2500;
  delay(120);
  refreshStates();
  updateChangedCells();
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

// ---- DHT11 climate read, every 5s (sensor needs >=2s between reads) ----
void updateClimate() {
  if (millis() - lastDhtRead < 5000) return;
  lastDhtRead = millis();
  TempAndHumidity th = dht.getTempAndHumidity();
  dhtOk = (dht.getStatus() == DHTesp::ERROR_NONE);
  if (dhtOk) {
    dhtTemp = th.temperature;
    dhtHum = th.humidity;
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);   // SD CS parked
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  boardLedOff();
  analogReadResolution(12);
  analogSetPinAttenuation(34, ADC_11db);
  dht.setup(DHT_PIN, DHTesp::DHT11);
  tft.init();
  tft.setRotation(1);
  ledcAttach(TFT_BL, 5000, 8);   // backlight PWM (after tft.init, which grabs BL)
  ledcWrite(TFT_BL, 255);
  ledcAttach(HAP_PIN, 50, 8);    // haptic amp PWM, idle
  ledcWrite(HAP_PIN, 0);
  ledcAttach(LED_R, 5000, 8);    // RGB LED PWM (active-low: duty 255 = off)
  ledcAttach(LED_G, 5000, 8);
  ledcAttach(LED_B, 5000, 8);
  ledcWrite(LED_R, 255);
  ledcWrite(LED_G, 255);
  ledcWrite(LED_B, 255);
  esp_timer_create_args_t hapKillArgs = { .callback = hapKillCb, .name = "hapkill" };
  esp_timer_create(&hapKillArgs, &hapKillTimer);
  esp_timer_create_args_t ledArgs = { .callback = ledFlashOffCb, .name = "ledflash" };
  esp_timer_create(&ledArgs, &ledFlashTimer);
  ledShowStatus();               // orange while WiFi connects
  esp_timer_create_args_t hapPlayArgs = { .callback = hapPlayerCb, .name = "happlay" };
  esp_timer_create(&hapPlayArgs, &hapPlayerTimer);
  esp_timer_start_periodic(hapPlayerTimer, 5000);   // 5ms player tick, loop-independent
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(3);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(15, 60);
  tft.println("HA Panel");

  tp.begin();
  tp.setRotation(ROTATION_RIGHT);

  LittleFS.begin(true);   // 1.4MB spiffs partition; formats on first-ever boot
  connectWiFi();
  ledShowStatus();
  tft.setTextSize(2);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setCursor(15, 150);
  tft.print("Loading states...");
  loadConfig();
  refreshStates();
  refreshBoardPage();
  drawAll();
  for (int i = 0; i < MAX_BUTTONS; i++) snapshotCell(i);
  lastHistFetch = millis();
  fetchPowerHistories();
  Serial.println("{\"hello\":\"cyd35\"}");
  if (currentPage == 0) { drawCell(0, false); drawCell(1, false); }
}

void loop() {
  handleSerialLink();
  updateBacklight();   // ambient auto-dim keeps working even while the modal is open
  updateClimate();     // DHT11 on GPIO22, every 5s
  hapticUpdate();      // advance any playing haptic effect
  if (millis() - lastLedStatus > 1000) {   // keep the status lamp honest
    lastLedStatus = millis();
    ledShowStatus();
  }
  if (modalActive) {
    handleModalTouch();
    return;
  }
  handleTouch();
  if (extraRefreshAt && (long)(millis() - extraRefreshAt) >= 0) {
    extraRefreshAt = 0;
    bool wasOk = haOk;
    refreshStates();
    updateChangedCells();
    if (wasOk != haOk) drawPager();
    return;
  }
  if (millis() - lastCfgFetch > CFG_REFRESH_MS) {
    lastCfgFetch = millis();
    refreshConfig();
  }
  if (millis() - lastHistFetch > HIST_FETCH_MS) {
    lastHistFetch = millis();
    if (fetchPowerHistories() && currentPage == 0) { drawCell(0, false); drawCell(1, false); }
  }
  unsigned long period = isBoardPage() ? 2000 : 5000;
  if (millis() - lastRefresh > period) {
    lastRefresh = millis();
    bool wasOk = haOk;
    if (isBoardPage()) {
      updateBoardPage();
    } else {
      refreshStates();
      updateChangedCells();
    }
    if (wasOk != haOk) drawPager();
  }
}
