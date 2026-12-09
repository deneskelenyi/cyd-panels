// CYD 2.8" backlight finder. Display config is known-good (TFT_eSPI28, ILI9341 +
// HSPI) - the only missing piece is the backlight GPIO on this clone. Paints the
// screen red, then drives candidate pins in both polarities, 2s each.

#include <TFT_eSPI28.h>

TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  delay(300);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_RED);
  tft.setTextColor(TFT_WHITE, TFT_RED);
  tft.setTextSize(2);
  tft.setCursor(30, 100);
  tft.print("BL PROBE");
  Serial.println("probe: screen painted red; sweeping backlight candidates");

  int blCands[] = {27, 21, 22, 33, 26, 25, 32, 16, 17, 0, 12};
  const int NBL = 11;
  Serial.println("--- sweep A: one pin HIGH, rest LOW (active-high BL) ---");
  for (int i = 0; i < NBL; i++) {
    for (int j = 0; j < NBL; j++) { pinMode(blCands[j], OUTPUT); digitalWrite(blCands[j], LOW); }
    delay(300);
    digitalWrite(blCands[i], HIGH);
    Serial.printf("A: GPIO %d HIGH - lit?\n", blCands[i]);
    delay(2000);
  }
  Serial.println("--- sweep B: one pin LOW, rest HIGH (active-low BL) ---");
  for (int i = 0; i < NBL; i++) {
    for (int j = 0; j < NBL; j++) { digitalWrite(blCands[j], HIGH); }
    delay(300);
    digitalWrite(blCands[i], LOW);
    Serial.printf("B: GPIO %d LOW - lit?\n", blCands[i]);
    delay(2000);
  }
  Serial.println("probe: sweep done");
}

void loop() {}
