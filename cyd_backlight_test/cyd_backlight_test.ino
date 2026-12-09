// CYD backlight diagnostic - no display library involved.
// Cycles the backlight candidate pins so you can watch the screen:
//   Phase 1: GPIO21 HIGH for 5s  (backlight pin on standard CYD)
//   Phase 2: GPIO27 HIGH for 5s  (backlight pin on some clones)
// Repeat. If the screen lights up in a phase, that pin works.

#define BL_PIN_21 21
#define BL_PIN_27 27

void setup() {
  Serial.begin(115200);
  pinMode(BL_PIN_21, OUTPUT);
  pinMode(BL_PIN_27, OUTPUT);
  digitalWrite(BL_PIN_21, LOW);
  digitalWrite(BL_PIN_27, LOW);
}

void loop() {
  Serial.println("Phase 1: GPIO21 HIGH for 5 seconds");
  digitalWrite(BL_PIN_21, HIGH);
  delay(5000);
  digitalWrite(BL_PIN_21, LOW);

  Serial.println("pause 1 second");
  delay(1000);

  Serial.println("Phase 2: GPIO27 HIGH for 5 seconds");
  digitalWrite(BL_PIN_27, HIGH);
  delay(5000);
  digitalWrite(BL_PIN_27, LOW);

  Serial.println("pause 1 second - cycle restarting");
  delay(1000);
}
