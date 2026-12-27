// cyd2_scroll — LOLIN ESP8266 + EC Buying 0.54" 4-digit HT16K33 14-segment display
// Bit map (Adafruit alphanumeric layout, confirmed on this module by bit-walk):
//   bit 0-5: A B C D E F     bit 6/7: G1 G2 (middle left/right halves)
//   bit 8-13: H J K L M N (diagonals)      bit 14: DP     bit 15: unused
//
// Current test: alternate M W K X / V Y R Z, 1s each.
// Wiring (LOLIN -> module):
//   5V -> VCC, 3V3 -> VI2C, GND -> GND, D1 (GPIO5) -> SCL, D2 (GPIO4) -> SDA

#include <Wire.h>

#define SDA_PIN 4  // D2
#define SCL_PIN 5  // D1

uint8_t ram[16];
uint8_t htAddr = 0;

void htCmd(uint8_t c) {
  Wire.beginTransmission(htAddr);
  Wire.write(c);
  Wire.endTransmission();
}

void htFlush() {
  Wire.beginTransmission(htAddr);
  Wire.write(0x00);      // RAM address 0
  Wire.write(ram, 16);   // all 16 bytes (one 16-bit word per digit)
  Wire.endTransmission();
}

// ASCII 0x20..0x7E font (Adafruit alphafonttable, MIT/BSD-licensed project)
static const uint16_t FONT[96] PROGMEM = {
  0x0000, // space
  0x0006, // !
  0x0220, // "
  0x12CE, // #
  0x12ED, // $
  0x0C24, // %
  0x235D, // &
  0x0400, // '
  0x2400, // (
  0x0900, // )
  0x3FC0, // *
  0x12C0, // +
  0x0800, // ,
  0x00C0, // -
  0x4000, // .
  0x0C00, // /
  0x0C3F, // 0
  0x0006, // 1
  0x00DB, // 2
  0x008F, // 3
  0x00E6, // 4
  0x2069, // 5
  0x00FD, // 6
  0x0007, // 7
  0x00FF, // 8
  0x00EF, // 9
  0x1200, // :
  0x0A00, // ;
  0x2400, // <
  0x00C8, // =
  0x0900, // >
  0x1083, // ?
  0x02BB, // @
  0x00F7, // A
  0x128F, // B
  0x0039, // C
  0x120F, // D
  0x00F9, // E
  0x00F1, // F
  0x00BD, // G
  0x00F6, // H
  0x1209, // I
  0x001E, // J
  0x2470, // K
  0x0038, // L
  0x0536, // M
  0x2136, // N
  0x003F, // O
  0x00F3, // P
  0x203F, // Q
  0x20F3, // R
  0x00ED, // S
  0x1201, // T
  0x003E, // U
  0x0C30, // V
  0x2836, // W
  0x2D00, // X
  0x1500, // Y
  0x0C09, // Z
  0x0039, // [
  0x2100, // backslash
  0x000F, // ]
  0x0C03, // ^
  0x0008, // _
  0x0100, // `
  0x1058, // a
  0x2078, // b
  0x00D8, // c
  0x088E, // d
  0x0858, // e
  0x00F1, // f
  0x049E, // g
  0x1070, // h
  0x1000, // i
  0x000E, // j
  0x3600, // k
  0x0030, // l
  0x10D4, // m
  0x1050, // n
  0x00DC, // o
  0x0170, // p
  0x0486, // q
  0x0050, // r
  0x2088, // s
  0x0078, // t
  0x001C, // u
  0x2004, // v
  0x2804, // w
  0x28C0, // x
  0x200C, // y
  0x0848, // z
  0x0949, // {
  0x1200, // |
  0x2489, // }
  0x0520, // ~
  0x3FFF, // DEL (all on)
};

uint16_t glyph(char ch) {
  if (ch < 0x20 || ch > 0x7F) return 0;
  return pgm_read_word(&FONT[ch - 0x20]);
}

void show(const char* s) {
  for (uint8_t d = 0; d < 4; d++) {
    uint16_t g = glyph(s[d]);
    ram[d * 2]     = g & 0xFF;   // low byte  = A..G2
    ram[d * 2 + 1] = g >> 8;     // high byte = diagonals + DP
  }
  htFlush();
  Serial.println(s);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println(F("cyd2_scroll: 14-seg two-screen test MWKX / VYRZ"));
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);

  // Auto-detect: 0x70 = unbridged module, 0x71 = A0 bridged
  for (uint8_t a = 0x70; a <= 0x71; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { htAddr = a; break; }
  }
  if (!htAddr) {
    Serial.println(F("no display found at 0x70/0x71 - check wiring"));
    while (true) delay(1000);
  }
  Serial.printf("display found at 0x%02X\n", htAddr);

  htCmd(0x21);          // oscillator on
  htCmd(0xE0 | 5);      // brightness (0-15)
  htCmd(0x81);          // display on, no blink
  memset(ram, 0, sizeof(ram));
  show("MWKX");
}

void loop() {
  delay(1000);
  show("VYRZ");
  delay(1000);
  show("MWKX");
}
