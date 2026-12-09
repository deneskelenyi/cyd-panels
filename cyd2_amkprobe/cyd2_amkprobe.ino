// CYD 2.8" touch detection via AMK_CYD_Universal_TFT runtime auto-probing.
// Prints what it detects (verbose) and streams touch coordinates.

#include <AMK_CYD_Universal_TFT.h>

AMK_display display;
AMK_touch   touch;
TFT_eSPI    tft;

void setup() {
  Serial.begin(115200);
  delay(300);
  tft.autoSetup(3, false, true);            // rotation 3, no auto-cal, verbose report
  Serial.printf("touch chip detected: %s\n", tft.getTouchChipName());
  pinMode(21, OUTPUT); digitalWrite(21, HIGH);   // this clone's backlight
  pinMode(27, OUTPUT); digitalWrite(27, HIGH);   // classic CYD backlight, just in case
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(10, 100);
  tft.print("AMK PROBE - touch me");
  Serial.println("loop: streaming touches for 4 minutes");
}

void loop() {
  static unsigned long t0 = millis();
  uint16_t x, y;
  if (tft.getTouch(&x, &y)) Serial.printf("TOUCH x=%u y=%u\n", x, y);
  if (millis() - t0 > 240000) { Serial.println("probe done"); t0 = millis() + 99999999; }
  delay(80);
}
