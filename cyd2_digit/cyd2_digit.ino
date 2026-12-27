// cyd2_digit — LOLIN ESP8266 (d1_mini) + EC Buying 0.54" 4-digit I2C 7-segment
// Step 1: I2C scan to identify the driver chip, then a segments test:
// all-on -> digit walk -> brightness sweep (TM1650) or blink (HT16K33).
//
// Wiring (LOLIN -> module):
//   5V  -> VCC      (powers the LEDs)
//   3V3 -> VI2C     (pull-up rail, keeps the I2C lines at 3.3V, ESP-safe)
//   GND -> GND
//   D1 (GPIO5) -> SCL
//   D2 (GPIO4) -> SDA

#include <Wire.h>

#define SDA_PIN 4  // D2
#define SCL_PIN 5  // D1

bool haveTM1650 = false;
bool haveHT16K33 = false;
uint8_t htAddr = 0;

void wr(uint8_t addr, uint8_t data) {
  Wire.beginTransmission(addr);
  Wire.write(data);
  Wire.endTransmission();
}

void scan() {
  Serial.println(F("--- I2C scan ---"));
  bool any = false;
  for (uint8_t a = 0x03; a < 0x78; a++) {
    Serial.printf("P%02X ", a);
    if ((a & 0x0F) == 0x0F) { Serial.println(); Serial.flush(); }
    Wire.beginTransmission(a);
    uint8_t err = Wire.endTransmission();
    if (err == 0) {
      any = true;
      Serial.printf("=> FOUND 0x%02X", a);
      if (a >= 0x24 && a <= 0x27) { Serial.print(F("  <- TM1650 digit")); haveTM1650 = true; }
      else if (a >= 0x48 && a <= 0x4B) Serial.print(F("  <- TM1650 sys/brightness"));
      else if (a >= 0x70 && a <= 0x77) { Serial.print(F("  <- HT16K33")); haveHT16K33 = true; htAddr = a; }
      Serial.println();
    }
  }
  Serial.println();
  if (!any) Serial.println(F("  (nothing found)"));
  Serial.println(F("--- scan done ---"));
}

void tm1650All(uint8_t v) {
  for (uint8_t i = 0; i < 4; i++) wr(0x24 + i, v);
}

void tm1650Test() {
  static uint8_t phase = 0, lvl = 0;
  switch (phase) {
    case 0:
      wr(0x48, 0x31 | 3);   // display on, mid brightness
      tm1650All(0xFF);      // every segment of every digit
      Serial.println(F("TM1650: all segments ON"));
      break;
    case 1:
      Serial.println(F("TM1650: digit walk 1..4"));
      for (uint8_t i = 0; i < 4; i++) {
        for (uint8_t d = 0; d < 4; d++) wr(0x24 + d, d == i ? 0xFF : 0x00);
        delay(250);
      }
      tm1650All(0x00);
      break;
    case 2:
      wr(0x48, 0x31 | (lvl & 7));
      tm1650All(0x77);      // "8." on all digits
      Serial.printf("TM1650: brightness level %d\n", lvl & 7);
      lvl++;
      break;
  }
  phase = (phase + 1) % 3;
}

void htAll(uint8_t v) {
  Wire.beginTransmission(htAddr);
  Wire.write(0x00);
  for (uint8_t j = 0; j < 16; j++) Wire.write(v);
  Wire.endTransmission();
}

void ht16k33Test() {
  static bool inited = false;
  static uint8_t phase = 0;
  if (!inited) {
    wr(htAddr, 0x21);  // oscillator on
    wr(htAddr, 0x81);  // display on
    inited = true;
    Serial.println(F("HT16K33: osc + display on"));
  }
  if (phase == 0) { htAll(0xFF); Serial.println(F("HT16K33: all segments ON")); }
  else            { htAll(0x00); Serial.println(F("HT16K33: off")); }
  phase ^= 1;
}

// Bit-bang 9 clocks on SCL to release a slave that is holding SDA mid-byte,
// then issue a STOP. Returns true if SDA floated back high.
bool busRecover() {
  pinMode(SDA_PIN, INPUT_PULLUP);
  pinMode(SCL_PIN, OUTPUT);
  for (uint8_t i = 0; i < 9; i++) {
    digitalWrite(SCL_PIN, LOW);  delayMicroseconds(5);
    digitalWrite(SCL_PIN, HIGH); delayMicroseconds(5);
  }
  pinMode(SDA_PIN, OUTPUT);
  digitalWrite(SDA_PIN, LOW);    // STOP: SDA low->high while SCL high
  digitalWrite(SCL_PIN, HIGH);   delayMicroseconds(5);
  digitalWrite(SDA_PIN, HIGH);   delayMicroseconds(5);
  pinMode(SDA_PIN, INPUT_PULLUP);
  delayMicroseconds(50);
  return digitalRead(SDA_PIN) == HIGH;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println(F("cyd2_digit: LOLIN + 0.54\" I2C 7-seg"));

  pinMode(SDA_PIN, INPUT_PULLUP);
  pinMode(SCL_PIN, INPUT_PULLUP);
  delay(10);
  bool sda = digitalRead(SDA_PIN), scl = digitalRead(SCL_PIN);
  Serial.printf("idle bus: SDA=%d SCL=%d (%s)\n", sda, scl,
                (sda && scl) ? "OK" : "STUCK - check VI2C->3V3, GND, SDA/SCL");

  if (!sda) {
    Serial.println(F("attempting bus recovery (9 clocks + STOP)..."));
    bool ok = busRecover();
    Serial.println(ok ? F("SDA released, bus looks healthy") : F("SDA still low - wiring problem"));
  }

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);
  scan();
}

void loop() {
  if (haveTM1650) { tm1650Test(); delay(1500); }
  else if (haveHT16K33) { ht16k33Test(); delay(1500); }
  else {
    Serial.println(F("no known display found, rescanning..."));
    scan();
    delay(2000);
  }
}
