// Capacity probe: is the panel bigger than 240x320?
// Phase 1: normal fillScreen(RED) - baseline window 240x320
// Phase 2: raw window 320x480, three bands: BLUE / BLACK / GREEN (51200 px each)
// Phase 3: raw window 480x320, three bands: CYAN / MAGENTA / YELLOW
// On a true 320x480 panel you see clean full-width bands.
// On a 240x320 panel with wrap, BLUE disappears and you get a black/green mix.

#include <TFT_eSPI.h>
TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  pinMode(33, OUTPUT); digitalWrite(33, HIGH);
  pinMode(5,  OUTPUT); digitalWrite(5,  HIGH);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(0);
}

void loop() {
  tft.fillScreen(TFT_RED);
  Serial.println("phase 1: fillScreen RED (window 240x320)");
  delay(2500);

  tft.setAddrWindow(0, 0, 320, 480);
  tft.pushBlock(TFT_BLUE,   51200);
  tft.pushBlock(TFT_BLACK,  51200);
  tft.pushBlock(TFT_GREEN,  51200);
  Serial.println("phase 2: raw 320x480, bands BLUE/BLACK/GREEN");
  delay(4500);

  tft.setAddrWindow(0, 0, 480, 320);
  tft.pushBlock(TFT_CYAN,    51200);
  tft.pushBlock(TFT_MAGENTA, 51200);
  tft.pushBlock(TFT_YELLOW,  51200);
  Serial.println("phase 3: raw 480x320, bands CYAN/MAGENTA/YELLOW");
  delay(4500);
}
