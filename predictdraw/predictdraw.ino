/*
  ESP32-2432S028R (CYD / AITRIP) Touch Gesture Recognition Demo
  - Draw with finger
  - Clear / Classify
  - Classifies: LINE, CIRCLE, ZIGZAG (heuristics, no ML)

  Libraries:
  - TFT_eSPI (Bodmer)
  - XPT2046_Touchscreen (Paul Stoffregen)

  Touch pins (common Sunton/CYD variant):
    TOUCH_MOSI 32
    TOUCH_MISO 39
    TOUCH_SCK  25
    TOUCH_CS   33
    TOUCH_IRQ  36  (optional)

  If your board differs, adjust pins and calibration below.
*/

#include <TFT_eSPI.h>
#include <SPI.h>
#include <XPT2046_Touchscreen.h>

// Use the touch pin macros coming from Setup303_CYD_ESP32-2432S028R.h
// TOUCH_CS, TOUCH_MOSI, TOUCH_MISO, TOUCH_CLK

TFT_eSPI tft = TFT_eSPI();

// Use a separate SPIClass for touch (VSPI) but *with your defined pins*
SPIClass touchSPI(VSPI);

// NOTE: No IRQ pin defined in your setup; pass 255
XPT2046_Touchscreen ts(TOUCH_CS, 255);


// ----- Screen / UI constants -----
static const int W = 240;
static const int H = 320;

static const int TOP_BAR_H = 36;
static const int BTN_BAR_H = 64;

static const int CANVAS_X0 = 0;
static const int CANVAS_Y0 = TOP_BAR_H;
static const int CANVAS_X1 = W - 1;
static const int CANVAS_Y1 = H - BTN_BAR_H - 1;

static const int BTN_Y0 = H - BTN_BAR_H;
static const int BTN_H  = BTN_BAR_H;

static const int CLEAR_X0 = 0;
static const int CLEAR_X1 = 119;
static const int CLASS_X0 = 120;
static const int CLASS_X1 = 239;

// ----- Touch calibration (YOU MAY NEED TO TWEAK) -----
// Raw ranges vary by panel & wiring. These values are common-ish starting points.
// If touch feels flipped or offset, adjust these or swap min/max.
static int TS_MINX = 250;
static int TS_MAXX = 3800;
static int TS_MINY = 280;
static int TS_MAXY = 3900;

// If display rotation changes, touch mapping must match.
// We’ll use rotation = 1 (landscape 320x240 vs portrait?)
// For CYD, many people run rotation=1 giving 320 wide; BUT our W/H are 240x320 portrait.
// We'll set rotation=0 (portrait) by default.
static const uint8_t TFT_ROTATION = 0;

// ----- Stroke storage -----
struct Pt { int16_t x, y; };
static const int MAX_PTS = 600;
Pt stroke[MAX_PTS];
int strokeLen = 0;

bool isDrawing = false;
uint32_t lastTouchMs = 0;

// ----- Helpers -----
static inline float distf(int x0,int y0,int x1,int y1){
  float dx = float(x1 - x0);
  float dy = float(y1 - y0);
  return sqrtf(dx*dx + dy*dy);
}

static inline int clampi(int v,int lo,int hi){
  if(v<lo) return lo;
  if(v>hi) return hi;
  return v;
}

bool inRect(int x,int y,int x0,int y0,int x1,int y1){
  return (x>=x0 && x<=x1 && y>=y0 && y<=y1);
}

void drawTopBar(const char* msg){
  tft.fillRect(0, 0, W, TOP_BAR_H, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE, TFT_DARKGREY);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(msg, W/2, TOP_BAR_H/2, 2);
}

void drawButtons(){
  tft.fillRect(0, BTN_Y0, W, BTN_H, TFT_DARKGREY);

  // CLEAR
  tft.fillRoundRect(CLEAR_X0+8, BTN_Y0+10, 104, 44, 8, TFT_RED);
  tft.setTextColor(TFT_WHITE, TFT_RED);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("CLEAR", (CLEAR_X0+CLEAR_X1)/2, BTN_Y0+32, 2);

  // CLASSIFY
  tft.fillRoundRect(CLASS_X0+8, BTN_Y0+10, 104, 44, 8, TFT_BLUE);
  tft.setTextColor(TFT_WHITE, TFT_BLUE);
  tft.drawString("CLASSIFY", (CLASS_X0+CLASS_X1)/2, BTN_Y0+32, 2);
}

void clearCanvas(){
  tft.fillRect(CANVAS_X0, CANVAS_Y0, W, (CANVAS_Y1 - CANVAS_Y0 + 1), TFT_WHITE);
  strokeLen = 0;
  isDrawing = false;
  drawTopBar("Draw: line / circle / zigzag");
}

bool getTouchXY(int &sx, int &sy){
  if(!ts.touched()) return false;

  TS_Point p = ts.getPoint(); // raw
  // Map raw to screen coords
  int x = map(p.x, TS_MINX, TS_MAXX, 0, W-1);
  int y = map(p.y, TS_MINY, TS_MAXY, 0, H-1);

  x = clampi(x, 0, W-1);
  y = clampi(y, 0, H-1);

  // If rotation != 0, you may need to transform x/y here.
  // For now, this assumes TFT_ROTATION = 0 (portrait) and touch wired accordingly.
  sx = x; sy = y;
  return true;
}

// Count “turns” by watching angle changes between successive segments
int countDirectionChanges(){
  if(strokeLen < 6) return 0;

  int turns = 0;
  float prevAng = 9999.0f;

  for(int i=2;i<strokeLen;i++){
    int x0 = stroke[i-2].x, y0 = stroke[i-2].y;
    int x1 = stroke[i-1].x, y1 = stroke[i-1].y;
    int x2 = stroke[i].x,   y2 = stroke[i].y;

    float vx1 = float(x1 - x0), vy1 = float(y1 - y0);
    float vx2 = float(x2 - x1), vy2 = float(y2 - y1);

    float mag1 = sqrtf(vx1*vx1 + vy1*vy1);
    float mag2 = sqrtf(vx2*vx2 + vy2*vy2);
    if(mag1 < 3 || mag2 < 3) continue;

    float ang1 = atan2f(vy1, vx1);
    float ang2 = atan2f(vy2, vx2);
    float d = fabsf(ang2 - ang1);
    if(d > 3.14159f) d = 6.28318f - d;

    // “Sharp-ish” change threshold
    if(d > 0.6f) turns++;
    prevAng = ang2;
  }
  return turns;
}

void classifyStroke(){
  if(strokeLen < 10){
    drawTopBar("Too short. Draw bigger.");
    return;
  }

  int minX=9999, minY=9999, maxX=-1, maxY=-1;
  float totalLen = 0;

  for(int i=0;i<strokeLen;i++){
    minX = min(minX, (int)stroke[i].x);
    minY = min(minY, (int)stroke[i].y);
    maxX = max(maxX, (int)stroke[i].x);
    maxY = max(maxY, (int)stroke[i].y);
    if(i>0) totalLen += distf(stroke[i-1].x, stroke[i-1].y, stroke[i].x, stroke[i].y);
  }

  int boxW = maxX - minX + 1;
  int boxH = maxY - minY + 1;
  float boxRatio = (boxH == 0) ? 999.0f : (float)boxW / (float)boxH;

  float startEnd = distf(stroke[0].x, stroke[0].y, stroke[strokeLen-1].x, stroke[strokeLen-1].y);
  int turns = countDirectionChanges();

  // Heuristic thresholds (tweakable)
  bool closed = (startEnd < 35);
  bool roughlySquare = (fabsf(boxRatio - 1.0f) < 0.35f);
  bool longStroke = (totalLen > 260);

  const char* label = "UNKNOWN";
  int confidence = 55;

  // LINE
  if(turns <= 2 && startEnd > 90 && (boxW > 130 || boxH > 130)){
    label = "LINE";
    confidence = 70 + (int)min(25.0f, startEnd / 6.0f);
  }
  // CIRCLE
  else if(closed && roughlySquare && turns >= 6 && boxW > 60 && boxH > 60){
    label = "CIRCLE";
    confidence = 70 + min(25, turns * 2);
  }
  // ZIGZAG
  else if(!closed && turns >= 6 && longStroke && startEnd > 80){
    label = "ZIGZAG";
    confidence = 70 + min(25, turns * 2);
  }
  else{
    // Best-effort guess:
    if(closed) { label = "CIRCLE?"; confidence = 60; }
    else if(turns > 4) { label = "ZIGZAG?"; confidence = 60; }
    else { label = "LINE?"; confidence = 60; }
  }

  // Show result overlay
  tft.fillRect(0, 0, W, TOP_BAR_H, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE, TFT_DARKGREY);
  tft.setTextDatum(MC_DATUM);

  String msg = String(label) + "  (" + String(confidence) + "%)";
  tft.drawString(msg, W/2, TOP_BAR_H/2, 2);
}

void setup(){
  Serial.begin(115200);

  tft.init();
  tft.setRotation(TFT_ROTATION);

  // Touch SPI init
touchSPI.begin(TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI, TOUCH_CS);
ts.begin(touchSPI);
ts.setRotation(0);

  // Basic UI
  tft.fillScreen(TFT_BLACK);
  clearCanvas();
  drawButtons();
}

bool getTouchXYStable(int &sx, int &sy) {
  if (!ts.touched()) return false;

  TS_Point p1 = ts.getPoint();
  delay(2);
  if (!ts.touched()) return false;
  TS_Point p2 = ts.getPoint();

  // If the two reads are too far apart, ignore (noise)
  if (abs(p1.x - p2.x) > 120 || abs(p1.y - p2.y) > 120) return false;

  // Average them
  int rx = (p1.x + p2.x) / 2;
  int ry = (p1.y + p2.y) / 2;

  int x = map(rx, TS_MINX, TS_MAXX, 0, W-1);
  int y = map(ry, TS_MINY, TS_MAXY, 0, H-1);

  sx = clampi(x, 0, W-1);
  sy = clampi(y, 0, H-1);
  return true;
}

void loop(){
  int x, y;
bool touched = getTouchXYStable(x, y);

  uint32_t now = millis();

  if(touched){
    lastTouchMs = now;

    // Buttons?
    if(inRect(x,y, 0, BTN_Y0, W-1, H-1)){
      // Debounce-ish
      delay(120);

      int bx, by;
      if(getTouchXY(bx, by)){
        if(inRect(bx,by, CLEAR_X0, BTN_Y0, CLEAR_X1, H-1)){
          clearCanvas();
          drawButtons();
        } else if(inRect(bx,by, CLASS_X0, BTN_Y0, CLASS_X1, H-1)){
          classifyStroke();
        }
      }
      // Wait for release to avoid drawing on button press
      while(ts.touched()) delay(10);
      return;
    }

    // Canvas drawing
    if(inRect(x,y, CANVAS_X0, CANVAS_Y0, CANVAS_X1, CANVAS_Y1)){
      if(!isDrawing){
        isDrawing = true;
        strokeLen = 0;
      }

      // Record point
      if(strokeLen < MAX_PTS){
        stroke[strokeLen++] = {(int16_t)x, (int16_t)y};
      }

      // Draw line segment for smoother look
      if(strokeLen >= 2){
        Pt &a = stroke[strokeLen-2];
        Pt &b = stroke[strokeLen-1];
        tft.drawLine(a.x, a.y, b.x, b.y, TFT_BLACK);
      } else {
        tft.drawPixel(x, y, TFT_BLACK);
      }
    }
  }

  // End stroke if no touch for a short time
if(isDrawing && (now - lastTouchMs) > 600){
    isDrawing = false;
    // (Optional) auto-classify on release:
    // classifyStroke();
  }
}
