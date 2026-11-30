// Bob, the desk cat: first firmware (untested until the board arrives)
// Face = Gokul's own Bob drawings (face/art), turned into screen images by face/make_faces_h.py
//
// Board: "ESP32S3 Dev Module", USB CDC On Boot = Enabled, PSRAM = OPI PSRAM, Flash = 8MB
// Libraries: Arduino_GFX (moononournation). Servos run on the ESP32's own PWM, no servo library.
// Known-good versions (compiled in CI): ESP32 core "esp32 by Espressif" 3.3.0 + "GFX Library for Arduino" 1.6.0.
//
// What it does:
//   - shows Bob's face (from the drawing) and blinks every few seconds
//   - pat his head -> he rubs into your hand like a real cat: eyes half-shut,
//     face leans side to side, ears tilt with the rub, tail sways, purr
//   - after the pat he licks his paw (lick face) like a cat grooming
//   - pat him 3 times in 10 s -> the 3rd pat annoys him: irritated face, ears flat,
//     tail lashes, then he calms down and the next pat is happy again
//   - loud clap -> he looks up, flicks his tail, and sometimes meows
//   - clap while he's asleep -> he wakes up irritated (no meow)
//   - he meows hello on power-up, and now and then on his own (talk face while he meows)
//   - nobody around for a while -> he falls asleep
//   - asleep, he dreams: now and then an ear twitches, sometimes the tip of his tail
//   - a pat wakes him gently: a big yawn (eyes shut, mouth opens wide, yawn sound),
//     ears lean back, tail stretches out, then he blinks awake (a clap still wakes him grumpy)
//   - he has a mood (0-100, starts at 60): happy pats raise it; too many pats, a clap
//     that wakes him, and being left alone lower it (1 point every 8 s awake, and
//     slowly while he naps: 1 point a minute, a lonely nap). Three bands:
//       HAPPY (70+)  : sparkly eyes, slow lazy blinks, a little purr on his own now and then
//       OK (30-69)   : his normal self
//       LONELY (<30) : half-shut eyes, no sparkles, ears droop, meows for attention a lot more
//     he wakes up showing whatever band he's in now, so a long-neglected Bob wakes up lonely
//   - asleep for a bit, he really dreams: the screen dives into his closed eye and opens one of three
//     pixel dreams (a rooftop walk with a ginger cat under the moon, dinner at home, paddling through the
//     stars), a different one each nap. A pat or a clap pulls him out of it, back through his eye
//   - time of day (demo clock until he has WiFi, see CLOCK_START_HOUR): late at night (23:00-06:00) he is
//     sleepy: half-shut eyes, droopy ears, slower and longer blinks, yawns on his own, naps twice as soon.
//     In the morning (06:00-10:00) he is perky: bright sparkly eyes whatever his mood, stays up twice as long
//   - bored: left alone until nap time, he looks left and right, sighs, taps the glass with a paw, then dozes
//   - keep your hand on his head after the rub and he melts: eyes shut, ears back, slow purr, until you lift it.
//     A pat only counts when your hand comes down, so a held hand is one pat, not a string of them that annoys him

#include <Arduino_GFX_Library.h>
#include "bob_faces.h"   // face_idle, face_blink, face_half, face_talk, face_lick, face_irritated (240x240)
#include "bob_meows.h"   // MEOWS[3], MEOW_LEN[3], MEOW_RATE, yawn_snd, YAWN_LEN: made by face/make_meows_h.py
#include "bob_dream.h"   // dream::frame(): the sim's dream.js drawn in C++ (checked against it in CI)

// ---------- pins (from the schematic) ----------
const int PIN_SCK = 12, PIN_MOSI = 11, PIN_CS = 10, PIN_DC = 13, PIN_RST = 14;
const int PIN_MIC = 4;        // analog, through the MCP6001 preamp
const int PIN_SPEAKER = 5;    // PWM into the PAM8302 amp
const int PIN_EAR_L = 15, PIN_EAR_R = 16, PIN_TAIL = 17;
const int PIN_TOUCH = 1;      // touch pad on the head

// ---------- CHANGE THESE: how Bob moves ----------
const int EAR_REST = 90;          // ears straight up
const int EAR_TILT = 25;          // how far an ear leans during the rub (degrees)
const int TAIL_REST = 90;
const int TAIL_SWAY = 45;         // how far the tail sways while purring
const int TAIL_FLICK = 40;        // how far the tail flicks on a clap
const int RUB_SHIFT = 8;          // how many pixels his face leans left/right during the rub
const int RUB_STEPS = 6;          // how many rubs per pat
const int RUB_STEP_MS = 280;      // speed of each rub (bigger = slower, lazier cat)
const int PURR_LOW = 85, PURR_HIGH = 100;   // purr sound (Hz)
const unsigned long SLEEP_AFTER_MS = 120000; // fall asleep after 2 min alone
const bool CUTE_SPARKLES = true;  // little shine in his eyes
const int LICK_MS = 700;          // how long he licks his paw after a pat
const int CLAP_MEOW_CHANCE = 3;   // 1 in 3 claps get a meow back
const bool CHATTY = true;         // meows on his own now and then while awake
const unsigned long CHAT_MIN_MS = 45000, CHAT_MAX_MS = 120000;  // gap between his own meows
const int IRRITATE_PATS = 3;      // this many pats...
const unsigned long IRRITATE_WINDOW_MS = 10000;  // ...inside this time and the last one annoys him
const int EAR_FLAT = 60;          // ears go flat to the side when he's irritated (degrees)
const int TAIL_LASH = 35;         // how far the tail lashes when he's irritated
const int LASH_MS = 120;          // speed of each lash (one side to the other)
const int IRRITATED_MS = 1500;    // how long he stays irritated
const int BLINK_MIN_MS = 2500, BLINK_MAX_MS = 6000;   // gap between blinks
// mood: 0 = very lonely, 100 = very happy
const int MOOD_START = 60;        // mood on power-up
const int MOOD_PAT = 12;          // a happy pat raises it this much
const int MOOD_ANNOYED = 15;      // too many pats lowers it this much
const int MOOD_WOKEN = 10;        // a clap that wakes him from a nap lowers it this much
const unsigned long MOOD_DECAY_MS = 8000;   // awake and alone: mood drops 1 every this long
const unsigned long MOOD_SLEEP_DECAY_MS = 60000;  // asleep: mood drops 1 every this long (a lonely nap)
const int MOOD_HAPPY = 70;        // this or more = HAPPY
const int MOOD_LONELY = 30;       // less than this = LONELY (in between = OK)
const int HAPPY_BLINK_MIN_MS = 4000, HAPPY_BLINK_MAX_MS = 8000;  // happy: slow, relaxed blinks
const unsigned long HAPPY_PURR_MIN_MS = 30000, HAPPY_PURR_MAX_MS = 60000;  // happy: gap between purrs on his own
const int HAPPY_PURR_TONE_MS = 150;  // each of the 3 purr tones
const unsigned long LONELY_CHAT_MIN_MS = 15000, LONELY_CHAT_MAX_MS = 30000;  // lonely: meows for attention
const int EAR_DROOP = 20;         // lonely: ears droop this much at rest (degrees)
// yawn + stretch when a pat wakes him: eyes stay shut, mouth opens wide, ears lean back, tail stretches out
const bool YAWN_ON_WAKE = true;
const int EAR_YAWN = 35;          // ears lean back this much during the yawn (degrees)
const int TAIL_STRETCH = 50;      // tail stretches out this far
const int YAWN_STEPS[] = {3, 6, 10, 14, 18};   // mouth height (px) per frame, the last = fully open
const int YAWN_STEP_MS = 90;      // speed of each mouth frame
// where the mouth goes on the 240x240 face (same numbers as face/make_yawn.py, which draws the previews)
const int MOUTH_X = 111, MOUTH_Y = 163, MOUTH_RX = 15, MOUTH_RY = 18;
const int SMILE_X = 92, SMILE_Y = 150, SMILE_W = 52, SMILE_H = 14;   // white box that rubs out his smile
// dreams: while he naps, one ear twitches now and then, and sometimes the tip of his tail
const unsigned long DREAM_MIN_MS = 20000, DREAM_MAX_MS = 60000;
const int EAR_TWITCH = 15;        // how far an ear twitches (degrees)
const int DREAM_TAIL_CHANCE = 3;  // 1 in 3 dreams also flick the tail
const int DREAM_TAIL = 15;        // how far the tail tip flicks in a dream
// dream world: asleep this long -> the screen zooms into his eye and a dream opens (same numbers as sim/index.html)
const unsigned long DREAM_WORLD_AFTER_MS = 10000;
const int DREAM_ZOOM_MS = 1100;   // diving into his eye
const int DREAM_IRIS_MS = 600;    // the dream opening out of it
const int EYE_X = 60, EYE_Y = 128;   // his closed left eye on the 240x240 face
// sparkle spots (x, y, radius) on the 240x240 face, nudge if they miss the pupils
const int SPARK[4][3] = { {77, 84, 4}, {70, 97, 2}, {157, 84, 4}, {150, 97, 2} };
// time of day: sleepy at night, perky in the morning
// TODO: Bob has no WiFi or clock battery yet, so this is a DEMO clock: it reads CLOCK_START_HOUR at power-up and
// counts on with millis(). Set the hour over USB serial by typing h23 (or h8) + Enter. Swap in NTP
// (configTime + getLocalTime) once he gets WiFi.
const int CLOCK_START_HOUR = 12;
const int NIGHT_FROM = 23, NIGHT_TO = 6;   // night = 23:00 to 05:59
const int MORNING_TO = 10;                 // morning = 06:00 to 09:59
const int NIGHT_BLINK_SLOW = 2;            // night: blinks come this many times further apart...
const int NIGHT_BLINK_SHUT_MS = 350;       // ...and his eyes stay shut this long each blink (day: 90)
const unsigned long NIGHT_YAWN_MIN_MS = 40000, NIGHT_YAWN_MAX_MS = 90000;   // night: yawns on his own
const int NIGHT_NAP_DIV = 2;               // night: naps this many times sooner
const int MORNING_NAP_MUL = 2;             // morning: stays up this many times longer
// bored: left alone until nap time, he looks around, sighs, taps the screen with a paw, then dozes off
const int LOOK_SHIFT = 14;                 // how far his face turns to look left/right (px)
const int LOOK_MS = 700;                   // how long he looks each way
const int SIGH_HI = 320, SIGH_LO = 140, SIGH_MS = 600;   // the sigh: a tone sliding down
const int PAW_X = 150, PAW_R = 26;         // the paw that taps the glass (centre x, size)
const int PAW_TAPS = 2, PAW_UP = 70;       // taps, and how high the paw comes up the screen (px)
const int DOZE_MS = 900;                   // half-shut eyes before he's out
// melt: hand still on his head after the rub
const int HOLD_EAR = 30;                   // ears lean back this much (degrees)
const int HOLD_TAIL = 12;                  // slow, small tail sway
const int HOLD_STEP_MS = 450;              // slower purr than the rub
const unsigned long HOLD_MAX_MS = 30000;   // gives up after this, so a stuck touch pad can't freeze him

// ---------- tune these on the real board ----------
int TOUCH_THRESHOLD = 0;      // set in setup() from a no-touch reading
const int CLAP_LEVEL = 1200;  // mic jump that counts as a clap

Arduino_DataBus *bus = new Arduino_ESP32SPI(PIN_DC, PIN_CS, PIN_SCK, PIN_MOSI, GFX_NOT_DEFINED);
Arduino_GFX *gfx = new Arduino_GC9A01(bus, PIN_RST, 0, true);

// SG90 servo on the ESP32's PWM: 50 Hz, pulse 0.5 ms (0 deg) to 2.5 ms (180 deg)
struct Servo {
  int pin = -1;
  void attach(int p) { pin = p; ledcAttach(pin, 50, 14); }   // 14-bit: 16383 = one 20 ms period
  void write(int deg) {
    deg = constrain(deg, 0, 180);
    uint32_t us = 500 + (uint32_t)deg * 2000 / 180;
    ledcWrite(pin, us * 16383 / 20000);
  }
};
Servo earL, earR, tail;
bool HOLD_wasTouching = false;     // pats count when the hand comes down, not every loop while it stays
unsigned long lastActivity = 0, nextBlink = 0, nextChat = 0, nextDream = 0;
unsigned long micQuietUntil = 0;   // ignore the mic right after Bob makes a sound, or he hears himself as a clap
bool asleep = false;
bool dreaming = false;
unsigned long sleptAt = 0, dreamT0 = 0;
int dreamScene = 0, naps = 0;         // naps picks the story: each nap dreams the next one
const int BAND_LONELY = 0, BAND_OK = 1, BAND_HAPPY = 2;   // plain ints: Arduino auto-prototypes trip on enum return types
int mood = MOOD_START;
int band = BAND_OK;                   // set from mood in setup()
unsigned long lastDecay = 0, nextPurr = 0;

const int TOD_NIGHT = 0, TOD_MORNING = 1, TOD_DAY = 2;   // plain ints, same reason
long clockShiftMin = 0;                                    // moved by the serial "h" command
unsigned long nextYawn = 0;
int hourNow() {
  long m = (long)CLOCK_START_HOUR * 60 + (long)(millis() / 60000) + clockShiftMin;
  return (int)(((m / 60) % 24 + 24) % 24);
}
void setHour(int h) { clockShiftMin += (long)(constrain(h, 0, 23) - hourNow()) * 60; }
int todOf(int h) { return (h >= NIGHT_FROM || h < NIGHT_TO) ? TOD_NIGHT : (h < MORNING_TO ? TOD_MORNING : TOD_DAY); }
int tod = TOD_DAY;

int bandOf(int m) { return m >= MOOD_HAPPY ? BAND_HAPPY : (m < MOOD_LONELY ? BAND_LONELY : BAND_OK); }
int earRest() { return (band == BAND_LONELY || tod == TOD_NIGHT) ? EAR_REST - EAR_DROOP : EAR_REST; }
unsigned long chatGap() {
  return band == BAND_LONELY ? random(LONELY_CHAT_MIN_MS, LONELY_CHAT_MAX_MS) : random(CHAT_MIN_MS, CHAT_MAX_MS);
}
unsigned long blinkGap() {
  unsigned long g = band == BAND_HAPPY ? random(HAPPY_BLINK_MIN_MS, HAPPY_BLINK_MAX_MS) : random(BLINK_MIN_MS, BLINK_MAX_MS);
  return tod == TOD_NIGHT ? g * NIGHT_BLINK_SLOW : g;
}
unsigned long sleepAfter() {
  return tod == TOD_NIGHT ? SLEEP_AFTER_MS / NIGHT_NAP_DIV : (tod == TOD_MORNING ? SLEEP_AFTER_MS * MORNING_NAP_MUL : SLEEP_AFTER_MS);
}

// draw one face picture, shifted dx pixels left/right (for the rub)
void showFace(const uint16_t *img, int dx = 0, bool sparkle = false) {
  if (dx != 0) gfx->fillScreen(0xFFFF);                       // white behind, so no ghost edge
  gfx->draw16bitRGBBitmap(dx, 0, (uint16_t *)img, FACE_W, FACE_H);
  if (sparkle && CUTE_SPARKLES)
    for (auto &s : SPARK) gfx->fillCircle(s[0] + dx, s[1], s[2], 0xFFFF);
  if (asleep) { gfx->setTextColor(0x8410); gfx->setTextSize(3); gfx->setCursor(185, 30); gfx->print("z"); }
}

// resting face for his mood and the hour: morning = bright and sparkly whatever his mood,
// night or lonely = half-shut, no sparkles
void open() {
  if (tod != TOD_MORNING && (band == BAND_LONELY || tod == TOD_NIGHT)) showFace(face_half);
  else showFace(face_idle, 0, true);
}
void restEars() { earL.write(earRest()); earR.write(earRest()); }

// change mood; if the band changes, show the new resting face and ears (not while asleep)
void changeMood(int delta) {
  mood = constrain(mood + delta, 0, 100);
  int nb = bandOf(mood);
  if (nb == band) return;
  band = nb;
  nextChat = millis() + chatGap();                          // lonely meows sooner, so reschedule
  if (!asleep) { open(); restEars(); }
}

void tone_ms(int freq, int ms) { ledcWriteTone(PIN_SPEAKER, freq); delay(ms); ledcWriteTone(PIN_SPEAKER, 0); }

// happy: a short purr on his own
void purrBurst() {
  for (int i = 0; i < 3; i++) tone_ms((i % 2) ? PURR_HIGH : PURR_LOW, HAPPY_PURR_TONE_MS);
  micQuietUntil = millis() + 600;
}

// play one sound clip: 8-bit samples as PWM duty on a fast carrier
void playClip(const uint8_t *s, uint32_t len) {
  ledcChangeFrequency(PIN_SPEAKER, 40000, 8);              // 40 kHz carrier, 0-255 duty = the waveform
  uint32_t period = 1000000UL / MEOW_RATE, t = micros();
  for (uint32_t i = 0; i < len; i++) {
    ledcWrite(PIN_SPEAKER, pgm_read_byte(s + i));
    t += period;
    while ((int32_t)(micros() - t) < 0) {}                  // wait for the next sample time
  }
  ledcWrite(PIN_SPEAKER, 0);
  micQuietUntil = millis() + 600;
}

// one recorded meow, with the talk face
void meow(int which) {
  which = constrain(which, 0, 2);
  showFace(face_talk);
  playClip(MEOWS[which], MEOW_LEN[which]);
  open();
}

// the yawn mouth, drawn live over the eyes-shut face (no stored picture: the flash is nearly full)
void drawYawn(int ry) {
  gfx->fillRect(SMILE_X, SMILE_Y, SMILE_W, SMILE_H, 0xFFFF);   // rub out his little smile
  if (ry <= 0) return;
  int rx = max(3, MOUTH_RX * ry / MOUTH_RY);
  gfx->fillEllipse(MOUTH_X, MOUTH_Y, rx, ry, 0x38E4);           // inside of the mouth
  if (ry >= 6) gfx->fillEllipse(MOUTH_X, MOUTH_Y + ry * 6 / 10, rx * 6 / 10, ry * 4 / 10, 0xEBD1);   // tongue
  for (int k = 0; k < 2; k++) gfx->drawEllipse(MOUTH_X, MOUTH_Y, rx - k, ry - k, 0x18C3);          // ink edge
}

// gentle wake-up: a big yawn with a stretch (ears back, tail out), then he blinks awake
void yawnAndStretch() {
  const int n = sizeof(YAWN_STEPS) / sizeof(YAWN_STEPS[0]);
  showFace(face_blink);
  for (int i = 0; i < n; i++) {                              // mouth opens, ears and tail stretch with it
    drawYawn(YAWN_STEPS[i]);
    int e = EAR_REST - EAR_YAWN * (i + 1) / n;
    earL.write(e); earR.write(e);
    tail.write(TAIL_REST + TAIL_STRETCH * (i + 1) / n);
    delay(YAWN_STEP_MS);
  }
  playClip(yawn_snd, YAWN_LEN);                              // the yawn itself, mouth wide open
  for (int i = n - 2; i >= -1; i--) {                        // mouth closes again
    showFace(face_blink);
    drawYawn(i >= 0 ? YAWN_STEPS[i] : 0);
    delay(YAWN_STEP_MS);
  }
  restEars(); tail.write(TAIL_REST);
}

// asleep and dreaming: one ear twitches twice, sometimes the tail tip flicks
void dreamTwitch() {
  Servo &ear = random(2) ? earL : earR;
  for (int k = 0; k < 2; k++) { ear.write(earRest() - EAR_TWITCH); delay(70); ear.write(earRest()); delay(90); }
  if (random(DREAM_TAIL_CHANCE) == 0) { tail.write(TAIL_REST + DREAM_TAIL); delay(150); tail.write(TAIL_REST); }
}

// ---- dream world ----
float ease3(float x) { return x < 0.5f ? 4 * x * x * x : 1 - powf(-2 * x + 2, 3) / 2; }

// one screen: his sleeping face zoomed s times into his eye, with the dream showing through a circle of radius r.
// Drawn 16 rows at a time from the flash face and the 80x80 dream, so no 240x240 buffer is needed.
uint16_t rows16[240 * 16];
void dreamScreen(float s, int r) {
  for (int y0 = 0; y0 < 240; y0 += 16) {
    for (int y = y0; y < y0 + 16; y++) {
      int sy = EYE_Y + (int)floorf((y - EYE_Y) / s), dy = y - EYE_Y;
      for (int x = 0; x < 240; x++) {
        int dx = x - EYE_X, sx = EYE_X + (int)floorf(dx / s);
        uint16_t c;
        if (dx * dx + dy * dy < r * r) c = dream::buf[(y / 3) * dream::N + x / 3];
        else c = (sx >= 0 && sx < 240 && sy >= 0 && sy < 240) ? face_blink[sy * 240 + sx] : 0xFFFF;
        rows16[(y - y0) * 240 + x] = c;
      }
    }
    gfx->draw16bitRGBBitmap(0, y0, rows16, 240, 16);
  }
}
float dreamSec() { return (millis() - dreamT0) / 1000.0f; }

// fall into a dream: zoom into his eye, then the dream opens out of it
void enterDream() {
  dreamScene = naps++ % dream::SCENES;
  dreamT0 = millis();
  for (unsigned long t0 = millis(), e; (e = millis() - t0) < DREAM_ZOOM_MS;) dreamScreen(1 + ease3((float)e / DREAM_ZOOM_MS) * 4, 0);
  for (unsigned long t0 = millis(), e; (e = millis() - t0) < DREAM_IRIS_MS;) {
    dream::frame(dreamScene, dreamSec());
    dreamScreen(5, ease3((float)e / DREAM_IRIS_MS) * 250);
  }
  dreaming = true;
}

// the next frame of the dream (called every loop while he dreams)
void drawDream() { dream::frame(dreamScene, dreamSec()); dreamScreen(1, 1000); }

// pulled out of the dream: it closes back into his eye, the camera backs out to his sleeping face
void exitDream() {
  dreaming = false;
  for (unsigned long t0 = millis(), e; (e = millis() - t0) < DREAM_IRIS_MS;) {
    dream::frame(dreamScene, dreamSec());
    dreamScreen(5, (1 - ease3((float)e / DREAM_IRIS_MS)) * 250);
  }
  const int back = DREAM_ZOOM_MS * 7 / 10;
  for (unsigned long t0 = millis(), e; (e = millis() - t0) < back;) dreamScreen(5 - ease3((float)e / back) * 4, 0);
  showFace(face_blink);
}

// a real cat pat: he leans into your hand, side to side, purring
void rubIntoHand() {
  for (int i = 0; i < RUB_STEPS; i++) {
    int side = (i % 2 == 0) ? 1 : -1;
    showFace(face_half, side * RUB_SHIFT);                    // eyes half-shut, face leans
    earL.write(EAR_REST + side * EAR_TILT);                   // both ears lean the same way
    earR.write(EAR_REST + side * EAR_TILT);
    tail.write(TAIL_REST + side * TAIL_SWAY);
    ledcWriteTone(PIN_SPEAKER, (i % 2) ? PURR_HIGH : PURR_LOW);   // purr runs during the rub
    delay(RUB_STEP_MS);
  }
  ledcWriteTone(PIN_SPEAKER, 0);
  restEars(); tail.write(TAIL_REST);
  showFace(face_lick); delay(LICK_MS);                      // happy cat: licks his paw after the pat
  micQuietUntil = millis() + 600;
  open();
}

void flickTail() {
  tail.write(TAIL_REST - TAIL_FLICK); delay(180);
  tail.write(TAIL_REST + TAIL_FLICK); delay(180);
  tail.write(TAIL_REST);
}

// too many pats: ears flat, tail lashes, grumpy face, then he calms down
void irritated() {
  showFace(face_irritated);
  earL.write(EAR_REST - EAR_FLAT); earR.write(EAR_REST - EAR_FLAT);
  for (int i = 0; i < 3; i++) {                            // three quick lashes
    tail.write(TAIL_REST - TAIL_LASH); delay(LASH_MS);
    tail.write(TAIL_REST + TAIL_LASH); delay(LASH_MS);
  }
  delay(IRRITATED_MS);
  restEars(); tail.write(TAIL_REST);
  micQuietUntil = millis() + 600;
  open();
}

// his paw pressed against the glass, pad side on: drawn from shapes, no stored picture (flash is nearly full)
void drawPaw(int y) {
  gfx->fillEllipse(PAW_X, y, PAW_R, PAW_R * 11 / 10, 0xFFFF);
  for (int k = 0; k < 2; k++) gfx->drawEllipse(PAW_X, y, PAW_R - k, PAW_R * 11 / 10 - k, 0x18C3);
  gfx->fillEllipse(PAW_X, y + PAW_R / 4, PAW_R * 4 / 10, PAW_R * 3 / 10, 0xF476);   // big pad (pink, like his ears)
  for (int t = -1; t <= 1; t++)                                                         // three toe beans
    gfx->fillCircle(PAW_X + t * PAW_R * 45 / 100, y - PAW_R * (t ? 35 : 55) / 100, PAW_R / 5, 0xF476);
}

// bored: nobody has been here for a while. He looks left, looks right, sighs,
// taps the glass with a paw like "anyone there?", then gives up and dozes off.
void bored() {
  for (int side = -1; side <= 1; side += 2) {
    showFace(face_idle, side * LOOK_SHIFT, true);
    earL.write(EAR_REST + side * EAR_TILT); earR.write(EAR_REST + side * EAR_TILT);
    delay(LOOK_MS);
  }
  showFace(face_half); earL.write(earRest() - EAR_DROOP); earR.write(earRest() - EAR_DROOP);   // the sigh
  for (int i = 0; i <= 10; i++) { ledcWriteTone(PIN_SPEAKER, SIGH_HI - (SIGH_HI - SIGH_LO) * i / 10); delay(SIGH_MS / 10); }
  ledcWriteTone(PIN_SPEAKER, 0);
  restEars();
  for (int k = 0; k < PAW_TAPS; k++) {                     // paw comes up, taps the glass, drops back
    for (int s = 0; s <= 4; s++) { showFace(face_idle); drawPaw(240 + PAW_R - PAW_UP * s / 4); delay(30); }
    tone_ms(900, 15);                                      // tap
    for (int s = 4; s >= 0; s--) { showFace(face_idle); drawPaw(240 + PAW_R - PAW_UP * s / 4); delay(30); }
  }
  micQuietUntil = millis() + 600;
  showFace(face_half); delay(DOZE_MS);                     // eyes getting heavy
}

// hand still on his head after the rub: he melts into it until the hand lifts (or HOLD_MAX_MS passes)
bool HOLD_down() { return touchRead(PIN_TOUCH) > TOUCH_THRESHOLD; }
void HOLD_melt() {
  showFace(face_blink);
  earL.write(EAR_REST - HOLD_EAR); earR.write(EAR_REST - HOLD_EAR);
  for (unsigned long t0 = millis(), i = 0; HOLD_down() && millis() - t0 < HOLD_MAX_MS; i++) {
    tail.write(TAIL_REST + ((i % 2) ? HOLD_TAIL : -HOLD_TAIL));
    ledcWriteTone(PIN_SPEAKER, (i % 2) ? PURR_HIGH : PURR_LOW);
    delay(HOLD_STEP_MS);
  }
  ledcWriteTone(PIN_SPEAKER, 0);
  restEars(); tail.write(TAIL_REST);
  micQuietUntil = millis() + 600;
  open();
  lastActivity = lastDecay = millis();
}

// remember this pat; true if it's the IRRITATE_PATS-th one inside IRRITATE_WINDOW_MS
unsigned long patTimes[IRRITATE_PATS];   // newest first
int patCount = 0;
bool tooManyPats() {
  for (int i = IRRITATE_PATS - 1; i > 0; i--) patTimes[i] = patTimes[i - 1];
  patTimes[0] = millis();
  if (patCount < IRRITATE_PATS) patCount++;
  if (patCount == IRRITATE_PATS && patTimes[0] - patTimes[IRRITATE_PATS - 1] <= IRRITATE_WINDOW_MS) {
    patCount = 0;                                           // start counting again, next pat is happy
    return true;
  }
  return false;
}

// face = what he shows while waking up (half-open for a pat, irritated for a clap)
// a pat wakes him gently, so he yawns and stretches first; a clap doesn't get a yawn
void wake(const uint16_t *face = face_half, int ms = 300) {
  if (asleep) {
    if (dreaming) exitDream();                              // leave the dream world first
    asleep = false;
    if (face == face_half && YAWN_ON_WAKE) yawnAndStretch();
    showFace(face); delay(ms); open(); restEars();
  }
  lastActivity = lastDecay = millis();                     // someone is here: loneliness clock restarts
}

void setup() {
  Serial.begin(115200);
  gfx->begin();
  ledcAttach(PIN_SPEAKER, 2000, 8);
  earL.attach(PIN_EAR_L); earR.attach(PIN_EAR_R); tail.attach(PIN_TAIL);
  band = bandOf(mood);
  tod = todOf(hourNow());
  naps = random(dream::SCENES);             // first nap's dream is random, then they take turns
  restEars(); tail.write(TAIL_REST);

  int base = touchRead(PIN_TOUCH);          // reading with no finger
  TOUCH_THRESHOLD = base + base / 5;        // ESP32-S3 value rises when touched; tune if needed
  Serial.printf("touch base %d, threshold %d\n", base, TOUCH_THRESHOLD);

  open();
  delay(400);
  meow(0);                                  // hello
  lastActivity = lastDecay = millis(); nextBlink = millis() + 3000;
  nextChat = millis() + chatGap();
  nextPurr = millis() + random(HAPPY_PURR_MIN_MS, HAPPY_PURR_MAX_MS);
  nextYawn = millis() + random(NIGHT_YAWN_MIN_MS, NIGHT_YAWN_MAX_MS);
}

void loop() {
  unsigned long now = millis();

  if (Serial.available() && Serial.read() == 'h') {         // demo clock: "h23" sets the hour
    setHour(Serial.parseInt());
    Serial.printf("clock now %02d:00\n", hourNow());
  }
  int t = todOf(hourNow());
  if (t != tod) { tod = t; if (!asleep) { open(); restEars(); } }   // night fell / morning came

  bool held = HOLD_down();
  if (held && !HOLD_wasTouching) {                         // a new pat on the head
    wake();
    if (tooManyPats()) { changeMood(-MOOD_ANNOYED); irritated(); }
    else { changeMood(MOOD_PAT); rubIntoHand(); if (HOLD_down()) HOLD_melt(); }
    held = HOLD_down();
  }
  HOLD_wasTouching = held;

  int a = analogRead(PIN_MIC), b = analogRead(PIN_MIC);    // crude clap check: big jump
  if (millis() > micQuietUntil && (abs(a - b) > CLAP_LEVEL || a > 3900)) {
    bool wasAsleep = asleep;
    if (wasAsleep) changeMood(-MOOD_WOKEN);                 // woken by a clap: grumpier
    wake(face_irritated, IRRITATED_MS);                      // clapped awake: grumpy, no meow
    if (!wasAsleep) {
      flickTail();
      if (random(CLAP_MEOW_CHANCE) == 0) meow(random(3));
    }
    micQuietUntil = millis() + 400;
  }

  if (CHATTY && !asleep && millis() > nextChat) {           // a little meow on his own
    meow(random(3));
    nextChat = millis() + chatGap();
  }

  if (!asleep && millis() > nextPurr) {                     // happy: a little purr on his own
    if (band == BAND_HAPPY) purrBurst();
    nextPurr = millis() + random(HAPPY_PURR_MIN_MS, HAPPY_PURR_MAX_MS);
  }

  if (millis() - lastDecay >= (asleep ? MOOD_SLEEP_DECAY_MS : MOOD_DECAY_MS)) {  // alone: a bit lonelier (slower while napping)
    lastDecay = millis();
    changeMood(-1);
  }

  if (!asleep && now > nextBlink) {                        // blink: half, shut, half, open
    showFace(face_half); delay(40); showFace(face_blink); delay(tod == TOD_NIGHT ? NIGHT_BLINK_SHUT_MS : 90);
    showFace(face_half); delay(40); open();
    nextBlink = now + blinkGap();
  }

  if (!asleep && millis() > nextYawn) {                    // night: a sleepy yawn on his own
    if (tod == TOD_NIGHT) { yawnAndStretch(); open(); }
    nextYawn = millis() + random(NIGHT_YAWN_MIN_MS, NIGHT_YAWN_MAX_MS);
  }

  if (!asleep && now - lastActivity > sleepAfter()) {      // nobody came: bored, then nap time
    bored();
    asleep = true; showFace(face_blink);
    sleptAt = millis();
    lastDecay = millis();                                  // first nap point comes a full minute in
    nextDream = millis() + random(DREAM_MIN_MS, DREAM_MAX_MS);
  }

  if (asleep && millis() > nextDream) {                    // dreaming
    dreamTwitch();
    nextDream = millis() + random(DREAM_MIN_MS, DREAM_MAX_MS);
  }

  if (asleep && !dreaming && millis() - sleptAt > DREAM_WORLD_AFTER_MS) enterDream();
  if (dreaming) drawDream();                               // a frame takes ~30 ms, so it is the loop's pause
  else delay(20);
}
