// Touch probe: no IRQ, raw x/y/z polled directly from the XPT2046.
// Watch the z value while pressing the screen - it should spike hard.
// Red dot = pressure detected. Report the numbers you see.

#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

TFT_eSPI tft = TFT_eSPI();
SPIClass touchSPI(VSPI);
XPT2046_Touchscreen ts(33);  // no IRQ pin: poll Z instead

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
  tft.print("Touch probe: watch Z while pressing");
  touchSPI.begin(25, 39, 32, 33);
  ts.begin(touchSPI);
}

void loop() {
  TS_Point p = ts.getPoint();
  Serial.printf("raw x=%d y=%d z=%d\n", p.x, p.y, p.z);
  tft.fillRect(10, 70, 420, 30, TFT_BLACK);
  tft.setCursor(10, 70);
  tft.printf("x=%4d  y=%4d  z=%4d", p.x, p.y, p.z);
  tft.fillCircle(440, 80, 14, (p.z > 300) ? TFT_RED : TFT_DARKGREY);
  delay(200);
}
