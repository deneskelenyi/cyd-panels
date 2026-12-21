// Companion test sketch for the CYD P1 serial link (see cyd_ha_buttons).
// Wires (3.3V logic, external ESP32 side):
//   slave GPIO17 (TX) -> CYD P1 RX   via ~1k series (protects against the CH340)
//   slave GPIO16 (RX) -> CYD P1 TX   (direct)
//   GND -> GND (either P1 or the shared ground)
// Power the slave from CYD P1 VIN (5V) if you like, or independently.
//
// Behavior:
//   - sends "ping" at boot and every 5s, prints the CYD's {"pong":...}
//   - cycles "led 1/2/3/0" every 6s so the CYD's RGB LED walks red/green/blue/off
//   - on {"tap":"..."} from the CYD: blinks the onboard LED and prints the event
//
// On a bare dev board the onboard LED is usually GPIO2 (adjust below).
// Watch this side on the slave's own USB serial.

#include <HardwareSerial.h>

#define SLAVE_RX 16        // to CYD P1 TX
#define SLAVE_TX 17        // to CYD P1 RX (through the 1k)
#define LED_PIN  2

HardwareSerial cydLink(1);    // UART1: USB/UART0 stays free for programming/logs

unsigned long lastPing = 0, lastCycle = 0;
uint8_t cycle = 0;
char buf[128];
uint8_t len = 0;

void blinkLed() {
  digitalWrite(LED_PIN, LOW);   // most dev boards: LED active-low
  delay(80);
  digitalWrite(LED_PIN, HIGH);
}

void setup() {
  Serial.begin(115200);          // USB console (visible on the Mac)
  cydLink.begin(115200, SERIAL_8N1, SLAVE_RX, SLAVE_TX);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  Serial.println("slave: link up, sending ping");
  cydLink.println("ping");
  lastPing = lastCycle = millis();
}

void loop() {
  while (cydLink.available()) {
    char c = (char)cydLink.read();
    if (c == '\r') continue;
    if (c != '\n') {
      if (len < sizeof(buf) - 1) buf[len++] = c;
      continue;
    }
    buf[len] = 0;
    len = 0;
    Serial.print("cyd -> ");
    Serial.println(buf);
    if (strstr(buf, "\"tap\"")) blinkLed();
    if (strstr(buf, "\"pong\"")) blinkLed();
  }
  if (millis() - lastPing > 5000) {
    lastPing = millis();
    cydLink.println("ping");
  }
  if (millis() - lastCycle > 6000) {
    lastCycle = millis();
    cycle = (cycle + 1) % 4;
    cydLink.printf("led %d\n", cycle);
  }
}
