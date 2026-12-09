// ADC scan v2: decisive LDR test on GPIO 34/35/36/39.
// A real light sensor (voltage divider) gives a STABLE value that follows light.
// A floating pin gives a DRIFTING value that follows your hand (capacitive pickup).
// We show both signals: averaged value + bar, and the min/max spread over ~2s.
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();
const uint8_t pins[] = {34, 35, 36, 39};
const int np = 4;
const int hist = 12;              // ~12 * 150ms = 1.8s window
int vals[np][hist];
int vi = 0;

int readAvg(uint8_t pin) {
  uint32_t s = 0;
  for (int i = 0; i < 16; i++) s += analogRead(pin);
  return s / 16;
}

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);   // park SD CS
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  analogReadResolution(12);
  for (int i = 0; i < np; i++) {
    analogSetPinAttenuation(pins[i], ADC_11db);
    int v = readAvg(pins[i]);
    for (int h = 0; h < hist; h++) vals[i][h] = v;
  }
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(10, 8);
  tft.println("ADC v2: light sensor hunt");
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.setCursor(10, 30);
  tft.println("1. shine flashlight at board edges");
  tft.setCursor(10, 48);
  tft.println("2. then fully cover with hand");
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.setCursor(10, 72);
  tft.println("spread=drift: HIGH spread -> floating");
}

void loop() {
  for (int i = 0; i < np; i++) vals[i][vi] = readAvg(pins[i]);
  vi = (vi + 1) % hist;

  for (int i = 0; i < np; i++) {
    int mn = 4095, mx = 0, sum = 0;
    for (int h = 0; h < hist; h++) {
      int v = vals[i][h];
      if (v < mn) mn = v;
      if (v > mx) mx = v;
      sum += v;
    }
    int avg = sum / hist;
    int spread = mx - mn;

    int x = 20 + i * 115;
    tft.setTextSize(2);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.fillRect(x, 100, 105, 18, TFT_BLACK);
    tft.setCursor(x, 100);
    tft.printf("GP%d", pins[i]);

    tft.setTextSize(3);
    tft.fillRect(x, 122, 105, 26, TFT_BLACK);
    tft.setCursor(x, 122);
    tft.print(avg);

    tft.setTextSize(2);
    tft.setCursor(x, 154);
    tft.printf("s%d", spread);
    tft.fillRect(x + 30, 154, 70, 16, TFT_BLACK);
    tft.setTextColor(spread > 150 ? TFT_RED : TFT_DARKGREY, TFT_BLACK);
    tft.setCursor(x + 30, 154);
    tft.print(spread);

    tft.drawRect(x, 176, 100, 120, TFT_DARKGREY);
    int bh = avg * 116 / 4095;
    tft.fillRect(x + 2, 294 - bh, 96, 116, TFT_BLACK);
    tft.fillRect(x + 2, 294 - bh, 96, bh, TFT_CYAN);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
  }
  delay(150);
}
