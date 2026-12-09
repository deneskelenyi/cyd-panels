// Quadrant map: paints each logical quarter a distinct color + white frame.
// Logical layout (rotation 1, USB port on the left):
//   top-left RED | top-right GREEN
//   bottom-left BLUE | bottom-right YELLOW
// Report which color appears in which physical corner.

#include <TFT_eSPI.h>
TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  pinMode(33, OUTPUT); digitalWrite(33, HIGH);  // touch CS parked
  pinMode(5,  OUTPUT); digitalWrite(5,  HIGH);  // SD CS parked
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.init();
  tft.setRotation(5); // landscape, Y-mirrored for this panel
  tft.fillScreen(TFT_BLACK);

  tft.fillRect(0,   0,   160, 120, TFT_RED);
  tft.fillRect(160, 0,   160, 120, TFT_GREEN);
  tft.fillRect(0,   120, 160, 120, TFT_BLUE);
  tft.fillRect(160, 120, 160, 120, TFT_YELLOW);

  tft.drawRect(0, 0, 319, 239, TFT_WHITE);
}

void loop() {}
