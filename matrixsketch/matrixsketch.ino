#include <TFT_eSPI.h>
#include <SPI.h>

TFT_eSPI tft = TFT_eSPI();

static const char DIGITS[] = "0123456789";

struct Drop {
  int x;        // column x in pixels
  int y;        // current y in pixels
  int speed;    // pixels per frame
  int len;      // trail length in characters
};

const int FONT_W = 12;   // approx width for textSize=2 in default font
const int FONT_H = 16;   // approx height for textSize=2 in default font

// Tune this if performance is slow
const int MAX_DROPS = 30;

Drop drops[MAX_DROPS];

int randDigit() { return DIGITS[random(0, 10)]; }

void resetDrop(int i, int w, int h) {
  int cols = max(1, w / FONT_W);
  int col = random(0, cols);
  drops[i].x = col * FONT_W;
  drops[i].y = random(-h, 0);
  drops[i].speed = random(4, 12);
  drops[i].len = random(6, 18);
}

void setup() {
  randomSeed(esp_random());

  tft.init();
tft.init();
tft.invertDisplay(true);  // or try false if true doesn't help
// Optional: force color order swap if still off
// tft.writecommand(TFT_MADCTL);
// tft.writedata(0x08);  // or 0x48, 0x68, etc. — see below for details
tft.setRotation(0);  // or whatever rotation you're using

  // Use dynamic width/height so we never draw out of bounds
  int w = tft.width();
  int h = tft.height();

  tft.fillScreen(TFT_BLACK);
  tft.setTextSize(2);
  tft.setTextFont(1);
  tft.setTextWrap(false);

  // Initialize drops
  for (int i = 0; i < MAX_DROPS; i++) {
    resetDrop(i, w, h);
  }
}

void loop() {
  int w = tft.width();
  int h = tft.height();

  // Slight fade effect: draw a translucent-ish black by wiping a few rows
  // (TFTs don't support alpha; we approximate by periodically clearing bands)
  // You can comment this out if you want crisp trails.
  static int wipeY = 0;
  tft.fillRect(0, wipeY, w, 6, TFT_BLACK);
  wipeY += 6;
  if (wipeY >= h) wipeY = 0;

  for (int i = 0; i < MAX_DROPS; i++) {
    // Advance drop
    drops[i].y += drops[i].speed;

    // Draw head (bright)
    int headY = drops[i].y;
    if (headY >= 0 && headY < h - FONT_H) {
      tft.setTextColor(TFT_WHITE, TFT_BLACK); // "glow" head
      tft.setCursor(drops[i].x, headY);
      tft.write((char)randDigit());
    }

    // Draw trail (dimmer)
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    for (int k = 1; k < drops[i].len; k++) {
      int ty = headY - k * FONT_H;
      if (ty >= 0 && ty < h - FONT_H) {
        tft.setCursor(drops[i].x, ty);
        tft.write((char)randDigit());
      }
    }

    // Erase tail end (clean cut)
    int tailY = headY - drops[i].len * FONT_H;
    if (tailY >= 0 && tailY < h - FONT_H) {
      tft.fillRect(drops[i].x, tailY, FONT_W, FONT_H, TFT_BLACK);
    }

    // If off screen, reset
    if (drops[i].y - drops[i].len * FONT_H > h) {
      resetDrop(i, w, h);
    }
  }

  delay(35); // frame pacing
}
