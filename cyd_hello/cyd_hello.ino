// Simple CYD display demo - TFT_eSPI
// Board: Sunton-style clone, 320x480 ST7796 panel, backlight on GPIO 27

#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  Serial.println("CYD display demo starting...");

  pinMode(33, OUTPUT); digitalWrite(33, HIGH);  // touch CS parked
  pinMode(5,  OUTPUT); digitalWrite(5,  HIGH);  // SD CS parked
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);   // backlight on

  tft.init();
  tft.setRotation(1);           // landscape 480x320, USB port on the left
  tft.fillScreen(TFT_BLACK);

  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextSize(4);
  tft.setCursor(30, 40);
  tft.println("Hello CYD!");

  tft.setTextSize(2);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(30, 110);
  tft.println("Display is alive. 320x480 ST7796.");

  tft.setTextSize(3);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(30, 170);
  tft.print("Counter: ");

  tft.drawRect(15, 15, 450, 70, TFT_CYAN);
  tft.fillCircle(420, 250, 40, TFT_MAGENTA);
  tft.drawLine(30, 250, 330, 250, TFT_WHITE);
}

void loop() {
  static unsigned long n = 0;
  tft.fillRect(200, 170, 140, 30, TFT_BLACK);
  tft.setCursor(200, 170);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.print(n);
  if (n % 10 == 0) Serial.println("heartbeat: " + String(n));
  n++;
  delay(500);
}
