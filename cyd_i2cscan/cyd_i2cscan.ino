// I2C scanner: find the capacitive touch controller.
// GT911 answers at 0x5D (sometimes 0x14), CST820 at 0x15, FT6236 at 0x38.
// Scans several candidate SDA/SCL pin pairs used on these clones.

#include <Wire.h>
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

struct PinPair { uint8_t sda; uint8_t scl; };
PinPair pairs[] = {
  {27, 22}, {21, 22}, {33, 32}, {32, 33},
  {18, 23}, {19, 23}, {26, 25}, {25, 26}
};
const int np = sizeof(pairs) / sizeof(pairs[0]);

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(10, 10);
  tft.print("I2C scan for touch controller");
}

void loop() {
  int y = 45;
  for (int i = 0; i < np; i++) {
    Wire.end();
    delay(10);
    Wire.begin(pairs[i].sda, pairs[i].scl);
    Wire.setClock(100000);
    delay(50);
    String found = "";
    for (uint8_t addr = 0x03; addr < 0x78; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        found += "0x";
        found += String(addr, HEX);
        found += " ";
      }
    }
    String line = "SDA" + String(pairs[i].sda) + " SCL" + String(pairs[i].scl) + ": " + (found.length() ? found : "-");
    Serial.println(line);
    tft.fillRect(10, y, 460, 20, TFT_BLACK);
    tft.setCursor(10, y);
    tft.print(line);
    y += 24;
  }
  delay(800);
}
