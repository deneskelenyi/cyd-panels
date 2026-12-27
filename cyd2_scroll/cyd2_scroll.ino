// cyd2_scroll — LOLIN ESP8266 + EC Buying 0.54" 4-digit HT16K33 7-seg
// Scrolls every renderable character across the display, forever.
//
// Wiring (LOLIN -> module):
//   5V -> VCC, 3V3 -> VI2C, GND -> GND, D1 (GPIO5) -> SCL, D2 (GPIO4) -> SDA

#include <Wire.h>

#define SDA_PIN 4  // D2
#define SCL_PIN 5  // D1
#define HT_ADDR 0x70

uint8_t ram[16];

void htCmd(uint8_t c) {
  Wire.beginTransmission(HT_ADDR);
  Wire.write(c);
  Wire.endTransmission();
}

void htFlush() {
  Wire.beginTransmission(HT_ADDR);
  Wire.write(0x00);      // RAM address 0
  Wire.write(ram, 16);   // all 16 bytes (digits live at 0,2,4,6)
  Wire.endTransmission();
}

// Segment bits: 0=A 1=B 2=C 3=D 4=E 5=F 6=G 7=DP
uint8_t font(char ch) {
  switch (ch) {
    case '0': return 0x3F; case '1': return 0x06; case '2': return 0x5B;
    case '3': return 0x4F; case '4': return 0x66; case '5': return 0x6D;
    case '6': return 0x7D; case '7': return 0x07; case '8': return 0x7F;
    case '9': return 0x6F;
    case 'A': case 'a': return 0x77;
    case 'B': case 'b': return 0x7C;
    case 'C': return 0x39; case 'c': return 0x58;
    case 'D': case 'd': return 0x5E;
    case 'E': return 0x79; case 'e': return 0x7B;
    case 'F': case 'f': return 0x71;
    case 'G': return 0x3D; case 'g': return 0x6F;
    case 'H': return 0x76; case 'h': return 0x74;
    case 'I': case 'i': return 0x30;
    case 'J': case 'j': return 0x1E;
    case 'L': case 'l': return 0x38;
    case 'N': case 'n': return 0x54;
    case 'O': return 0x3F; case 'o': return 0x5C;
    case 'P': case 'p': return 0x73;
    case 'Q': case 'q': return 0x67;
    case 'R': case 'r': return 0x50;
    case 'S': case 's': return 0x6D;
    case 'T': case 't': return 0x78;
    case 'U': case 'u': return 0x3E;
    case 'Y': case 'y': return 0x6E;
    case 'Z': case 'z': return 0x5B;
    case '-': return 0x40;
    case '_': return 0x08;
    case '=': return 0x48;
    case '"': return 0x22;
    case '\'': return 0x20;
    case '?': return 0x53;
    case '.': return 0x80;
    case 0xB0: return 0x63;   // ° (latin-1 byte in message string)
    default: return 0x00;
  }
}

// Every distinct glyph the font can show, space-separated, then padding.
const char MSG[] =
  "    0 1 2 3 4 5 6 7 8 9 "
  "A B b C c D d E e F G g H h I J L n O o P Q q R r S T t U u Y Z "
  "- _ = \" ' ? . \xB0 "
  "    ";
const uint16_t MSG_LEN = sizeof(MSG) - 1;

uint16_t pos = 0;

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println(F("cyd2_scroll: HT16K33 charset scroll"));
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);
  htCmd(0x21);          // oscillator on
  htCmd(0xE0 | 5);      // brightness (0-15)
  htCmd(0x81);          // display on, no blink
  memset(ram, 0, sizeof(ram));
}

void loop() {
  for (uint8_t d = 0; d < 4; d++) {
    char ch = MSG[pos + d];
    ram[d * 2] = font(ch);
    Serial.print(ch);
  }
  Serial.println();
  htFlush();
  delay(180);
  pos++;
  if (pos >= MSG_LEN - 4) pos = 0;
}
