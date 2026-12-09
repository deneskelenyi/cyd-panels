// WiFi connect test: join network, show IP, probe HA /api/ (401 = reachable).
#include <WiFi.h>
#include <HTTPClient.h>
#include <TFT_eSPI.h>

// Fill in locally - do not commit real credentials (see .env + gen_secrets.sh)
const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";
const char* HA_URL = "http://homeassistant.local:8123/api/";

TFT_eSPI tft = TFT_eSPI();

void drawStatus(const char* line1, const char* line2, uint16_t color) {
  tft.fillRect(0, 60, 480, 220, TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(color, TFT_BLACK);
  tft.setCursor(15, 80);
  tft.print(line1);
  tft.setCursor(15, 110);
  tft.print(line2);
}

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(3);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(15, 15);
  tft.println("WiFi test");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  drawStatus((String("Connecting to ") + WIFI_SSID + "...").c_str(), "", TFT_ORANGE);

  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 40) {
    delay(500);
    tries++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    String ip = WiFi.localIP().toString();
    Serial.println("IP: " + ip);
    drawStatus(("IP: " + ip).c_str(), "Probing HA...", TFT_GREEN);
    delay(1000);

    HTTPClient http;
    http.begin(HA_URL);
    int code = http.GET();
    http.end();
    Serial.printf("HA probe: HTTP %d\n", code);
    char buf[48];
    snprintf(buf, sizeof(buf), "HA /api/ -> HTTP %d", code);
    drawStatus(("IP: " + ip).c_str(), buf, code > 0 ? TFT_CYAN : TFT_RED);
  } else {
    drawStatus("WiFi FAILED", "check SSID/password", TFT_RED);
  }
}

void loop() {}
