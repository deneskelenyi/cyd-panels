// GT911 capacitive touch demo for ESP32-3248S035C
// Display: ST7796 @ HSPI (13/12/14/15/2), BL 27
// Touch: GT911 @ I2C SDA 33, SCL 32, INT 21, RST 25

#include <TFT_eSPI.h>
#include <TAMC_GT911.h>

#define TOUCH_SDA 33
#define TOUCH_SCL 32
#define TOUCH_INT 21
#define TOUCH_RST 25

TFT_eSPI tft = TFT_eSPI();
TAMC_GT911 tp(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, 480, 320);

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);   // SD CS parked
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(3);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(20, 20);
  tft.println("GT911 touch demo");
  tft.setTextSize(2);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(20, 70);
  tft.println("Touch and drag - dots follow.");
  tp.begin();
  tp.setRotation(ROTATION_RIGHT);
  Serial.println("gt911 ready");
}

void loop() {
  tp.read();
  if (tp.isTouched) {
    for (int i = 0; i < tp.touches; i++) {
      int x = tp.points[i].x;
      int y = tp.points[i].y;
      Serial.printf("touch %d: x=%d y=%d\n", i, x, y);
      if (x >= 0 && x < 480 && y >= 0 && y < 320) {
        tft.fillCircle(x, y, 6, TFT_CYAN);
      }
      tft.fillRect(20, 285, 440, 25, TFT_BLACK);
      tft.setCursor(20, 285);
      tft.printf("x=%d y=%d touches=%d", x, y, tp.touches);
    }
    delay(30);
  }
}
