// Rotation sweep: shows "ROT <n>" full-screen for each of the 8 rotations,
// 3 seconds each, with a green frame around the full logical screen.
// Tell me: on which ROT number is the big text upright (and does the green
// frame reach the screen edges on that one)?

#include <TFT_eSPI.h>
TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  pinMode(33, OUTPUT); digitalWrite(33, HIGH);
  pinMode(5,  OUTPUT); digitalWrite(5,  HIGH);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
}

void loop() {
  for (uint8_t r = 0; r < 8; r++) {
    tft.setRotation(r);
    tft.fillScreen(TFT_BLACK);
    tft.drawRect(0, 0, tft.width() - 1, tft.height() - 1, TFT_GREEN);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(4);
    int cx = (tft.width() - 150) / 2;
    int cy = (tft.height() - 30) / 2;
    tft.setCursor(cx, cy);
    tft.print("ROT ");
    tft.print(r);
    Serial.printf("showing ROT %d\n", r);
    delay(3000);
  }
}
