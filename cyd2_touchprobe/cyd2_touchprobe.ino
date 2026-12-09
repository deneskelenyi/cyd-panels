// Minimal XPT2046 vs WiFi test: raw reads before WiFi, after WiFi connect,
// and after WiFi off. 'W' in serial toggles WiFi and logs 5 reads per state.

#include <WiFi.h>
#include "secrets.h"

#define TCLK 25
#define TDIN 32
#define TOUT 39
#define TCS  33

uint8_t bb8(uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(TDIN, (out >> i) & 1);
    digitalWrite(TCLK, HIGH);
    in = (in << 1) | digitalRead(TOUT);
    digitalWrite(TCLK, LOW);
  }
  return in;
}
uint16_t bb12(uint8_t ctrl) {
  bb8(ctrl);
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) {
    digitalWrite(TCLK, HIGH);
    v = (v << 1) | digitalRead(TOUT);
    digitalWrite(TCLK, LOW);
  }
  return v >> 3;
}
void log5(const char* tag) {
  for (int k = 0; k < 5; k++) {
    digitalWrite(TCS, LOW);
    uint16_t z1 = bb12(0xB1);
    uint16_t z2 = bb12(0xC1);
    uint16_t x = bb12(0x91);
    uint16_t y = bb12(0xD1);
    bb12(0xD0);
    digitalWrite(TCS, HIGH);
    Serial.printf("%s: z1=%u z2=%u x=%u y=%u\n", tag, z1, z2, x, y);
    delay(150);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  pinMode(TCLK, OUTPUT); digitalWrite(TCLK, LOW);
  pinMode(TDIN, OUTPUT);
  pinMode(TOUT, INPUT);
  pinMode(TCS, OUTPUT); digitalWrite(TCS, HIGH);
  Serial.println("xpt-wifi test: 'W' toggles wifi");
  log5("pre-wifi ");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int t = 0;
  while (WiFi.status() != WL_CONNECTED && t++ < 40) delay(500);
  Serial.printf("wifi: %s\n", WiFi.status() == WL_CONNECTED ? "connected" : "FAILED");
  log5("wifi-on  ");
}

void loop() {
  if (Serial.available() && Serial.read() == 'W') {
    if (WiFi.status() == WL_CONNECTED) {
      WiFi.disconnect(true); WiFi.mode(WIFI_OFF);
      Serial.println("wifi -> OFF");
      log5("wifi-off ");
    } else {
      WiFi.mode(WIFI_STA); WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      int t = 0;
      while (WiFi.status() != WL_CONNECTED && t++ < 40) delay(500);
      Serial.println("wifi -> ON");
      log5("wifi-on  ");
    }
  }
  delay(50);
}
