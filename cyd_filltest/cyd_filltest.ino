// Fill test: solid colors full-screen, alternating rotation 1 and 3.
// Watch: does a noise strip remain during the solid fills? Where?
// Rot 1 = RED/GREEN/BLUE, Rot 3 = next RED/GREEN/BLUE (9s per cycle).

#include <TFT_eSPI.h>
TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  // Park chip selects of the other SPI devices so nothing floats/contends
  pinMode(33, OUTPUT); digitalWrite(33, HIGH);  // touch XPT2046 CS
  pinMode(5,  OUTPUT); digitalWrite(5,  HIGH);  // SD card CS
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
}

void loop() {
  for (uint8_t rot = 1; rot <= 3; rot += 2) {
    tft.setRotation(rot);
    tft.fillScreen(TFT_RED);   Serial.printf("rot %d RED\n", rot);   delay(1500);
    tft.fillScreen(TFT_GREEN); Serial.printf("rot %d GREEN\n", rot); delay(1500);
    tft.fillScreen(TFT_BLUE);  Serial.printf("rot %d BLUE\n", rot);  delay(1500);
  }
}
