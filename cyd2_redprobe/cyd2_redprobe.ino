// CYD 2.8" red-channel finder, round 2. Round 1 confirmed red lights (active-low)
// but the GPIO couldn't be captured. This version sweeps ONE pin at a time,
// active-low, 6s per pin, with a 0.7s all-off gap as a visible separator,
// looping forever. G/B held off. Just read the big GPIO number off the screen
// while red is glowing.

#include <TFT_eSPI28.h>

TFT_eSPI tft = TFT_eSPI();

#define G_PIN 16
#define B_PIN 17

int cands[] = {4, 0, 5, 18, 19, 23, 22, 26, 27};
const int NC = 9;

void show(int pin) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(10, 50);
  tft.print("RED PROBE 2 - GPIO");
  tft.setTextSize(6);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setCursor(10, 110);
  tft.print(pin);
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.setCursor(10, 190);
  tft.print("red on? read this number. loops forever.");
  Serial.printf("now: GPIO %d LOW\n", pin);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  pinMode(G_PIN, OUTPUT); digitalWrite(G_PIN, HIGH);   // G/B off (active-low)
  pinMode(B_PIN, OUTPUT); digitalWrite(B_PIN, HIGH);
  for (int i = 0; i < NC; i++) { pinMode(cands[i], OUTPUT); digitalWrite(cands[i], HIGH); }
  delay(1500);
}

void loop() {
  for (int i = 0; i < NC; i++) {
    digitalWrite(cands[i], LOW);
    show(cands[i]);
    delay(6000);
    digitalWrite(cands[i], HIGH);
    delay(700);                    // all-off beat = separator between pins
  }
}
