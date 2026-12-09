// WiFi scan: lists visible networks on screen + serial.
#include <WiFi.h>
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(3);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(15, 15);
  tft.println("WiFi scan...");
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  int n = WiFi.scanNetworks();
  tft.fillScreen(TFT_BLACK);
  if (n == 0) {
    tft.setCursor(15, 15);
    tft.println("No networks found");
  } else {
    int y = 10;
    for (int i = 0; i < n && i < 10; i++) {
      String line = String(i) + ": " + WiFi.SSID(i) + " (" + WiFi.RSSI(i) + "dBm)";
      Serial.println(line);
      tft.setTextSize(2);
      tft.setTextColor(WiFi.RSSI(i) > -70 ? TFT_GREEN : TFT_ORANGE, TFT_BLACK);
      tft.setCursor(10, y);
      tft.print(line.substring(0, 38));
      y += 28;
    }
  }
}

void loop() {}
