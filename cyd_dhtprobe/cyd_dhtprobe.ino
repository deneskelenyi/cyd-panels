// DHT22 pin probe for the CN1 temp/humidity connector.
// Wire: sensor GND->GND, VCC->3.3V, DATA-> one of the two middle CN1 pins.
// This sketch tries each candidate GPIO and shows which one gets an answer.
// If all three say "no response", move DATA to the OTHER middle pin.
#include <TFT_eSPI.h>
#include <DHTesp.h>

TFT_eSPI tft = TFT_eSPI();
DHTesp dht;

// CN1 data: user wired a middle pin -> IO23. 21 = reference docs' guess,
// 22 = P3 header, 26 = speaker pin (may click briefly). 35/36/39 can't
// output the DHT start pulse, so they're not candidates.
const int candidates[] = {23, 21, 22, 26};
const int n = sizeof(candidates) / sizeof(candidates[0]);

void setup() {
  Serial.begin(115200);
  pinMode(5, OUTPUT); digitalWrite(5, HIGH);   // SD CS parked
  pinMode(TFT_BL, OUTPUT); digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(10, 8);
  tft.println("DHT22 probe");
  tft.setTextSize(1);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.setCursor(10, 28);
  tft.println("GND->GND  VCC->3.3V  DATA->a middle CN1 pin");
}

void loop() {
  int y = 60;
  for (int i = 0; i < n; i++) {
    int pin = candidates[i];
    dht.setup(pin, DHTesp::DHT11);
    delay(300);
    TempAndHumidity th = dht.getTempAndHumidity();
    bool ok = (dht.getStatus() == DHTesp::ERROR_NONE);
    tft.fillRect(10, y, 460, 40, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(10, y);
    if (ok) {
      tft.setTextColor(TFT_GREEN, TFT_BLACK);
      tft.printf("GPIO%d: OK  %.1f C  %.1f %%", pin, th.temperature, th.humidity);
    } else {
      tft.setTextColor(TFT_RED, TFT_BLACK);
      tft.printf("GPIO%d: no response (code %d)", pin, dht.getStatus());
    }
    y += 50;
  }
  delay(2000);
}
