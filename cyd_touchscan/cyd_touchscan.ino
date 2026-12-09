// Touch liveness scan: try the XPT2046 on every plausible CS pin while
// showing the IRQ line state. Press and HOLD - watch which column moves,
// or whether IRQ flips. That tells us if/where the controller lives.

#include <SPI.h>
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();
SPIClass touchSPI(VSPI);

const uint8_t css[] = {33, 21, 22, 26, 27};
const int ncs = sizeof(css) / sizeof(css[0]);

uint16_t adcRead(uint8_t cs, uint8_t cmd) {
  touchSPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(cs, LOW);
  touchSPI.transfer(cmd);
  uint16_t r = touchSPI.transfer16(0);
  digitalWrite(cs, HIGH);
  touchSPI.endTransaction();
  return r >> 4;  // 12-bit result
}

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);   // SD CS parked
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(10, 15);
  tft.print("Press & HOLD. Which column moves?");
  for (int i = 0; i < ncs; i++) {
    pinMode(css[i], OUTPUT);
    digitalWrite(css[i], HIGH);
  }
  pinMode(36, INPUT);
  touchSPI.begin(25, 39, 32);  // CLK, MISO, MOSI - CS handled manually
}

void loop() {
  String line = "";
  for (int i = 0; i < ncs; i++) {
    line += "CS" + String(css[i]) + "=" + String(adcRead(css[i], 0x90)) + " ";
  }
  line += "IRQ=" + String(digitalRead(36));
  Serial.println(line);
  tft.fillRect(10, 60, 460, 60, TFT_BLACK);
  tft.setCursor(10, 60);
  tft.print(line.substring(0, 45));
  tft.setCursor(10, 85);
  tft.print(line.substring(45, 90));
  delay(150);
}
