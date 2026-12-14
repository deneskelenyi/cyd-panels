// CYD 2.8" (ESP32-2432S028R) + MAX7219 LED matrix bring-up.
// Scrolls a test message; nothing else needed (no display/touch/WiFi).
//
// Wiring (all of it lands on the CN1 header except CS):
//   matrix VCC  -> CN1 3V3        (works, slightly dim - use 5V for full brightness)
//   matrix GND  -> CN1 GND
//   matrix DIN  -> GPIO 22 (CN1)
//   matrix CLK  -> GPIO 27 (CN1)
//   matrix CS   -> GPIO 0  (BOOT button pad - see note)
//
// CS note: GPIO 0 is the BOOT button. After boot it is a plain output; only
// avoid holding BOOT during operation (the button shorts the pin to GND).
// Alternatives if you can solder: GPIO 26 at the amp input (speaker unused),
// or the SD-slot pads GPIO 5/18/23 (no SD card in use).
//
// If the text is garbled or mirrored, try ICSTATION_HW / PAROLA_HW below.
// If the module is the 4-in-1 32x8 block, set MAX_DEVICES to 4.

#include <MD_Parola.h>

#define MX_DIN   22
#define MX_CLK   27
#define MX_CS     0

#define HARDWARE_TYPE MD_MAX72XX::GENERIC_HW
#define MAX_DEVICES   1

MD_Parola mx(HARDWARE_TYPE, MX_DIN, MX_CLK, MX_CS, MAX_DEVICES);

void setup() {
  Serial.begin(115200);
  delay(300);
  mx.begin();
  mx.setIntensity(5);          // 0-15, kept modest
  mx.setTextAlignment(PA_CENTER);
  mx.displayClear();
  Serial.println("matrix: init ok, scrolling");
}

void loop() {
  mx.displayText("MAX7219 OK", PA_CENTER, 40, 1500, PA_SCROLL_LEFT, PA_SCROLL_LEFT);
  while (!mx.displayAnimate()) delay(5);
  mx.displayReset();
  mx.displayText("CYD 2.8 + MATRIX", PA_CENTER, 40, 1200, PA_SCROLL_LEFT, PA_SCROLL_LEFT);
  while (!mx.displayAnimate()) delay(5);
  mx.displayReset();
}
