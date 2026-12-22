/*
 * engine.h — the game framework.
 *
 * A game is two functions and a table entry:
 *
 *   void reset()     set up a fresh round (the screen is already clear)
 *   uint8_t frame()  advance ONE fixed 20 ms step and draw the whole
 *                    picture; return GAME_ON, GAME_LOSE or GAME_WIN
 *
 * The engine owns everything around the round: the intro tune and fade-in,
 * the fixed 50 Hz timestep, flushing the display after every frame, the
 * exit (hold B + A: the game freezes, a ring fills round the edge, then it
 * closes like an iris and the menu is back;
 * let go first and it's paused, a press resumes), pausing and sleeping when
 * the board is put down (a tool only sleeps; on USB, back to the menu), the end-of-round tune, the score
 * and the record. Games keep their score in engine::score.
 *
 * Pacing idiom for games: keep a ms accumulator, add FRAME_MS each frame,
 * act when it passes the current period. Short blocking effects may still
 * use delay(); the engine resynchronizes afterwards.
 *
 * Each game lives in its own file under src/games/ with its icon, name,
 * tunes and effects, and exports one `const GameDef GAME_<NAME>`, listed
 * in registry.cpp. See GAMES.md.
 */
#ifndef KC_ENGINE_H
#define KC_ENGINE_H

#include "board.h"
#if KC_RADIO
#include "link.h"
#endif

/* frame() results */
#define GAME_ON 0
#define GAME_LOSE 1
#define GAME_WIN 2
#define GAME_LEAVE 3  // two players: the player chose to leave (the engine ends the session)

/* GameDef flags */
#define GF_SCORELESS 0x01  // tools (dice, life): no score or record at the end
#define GF_PATIENT 0x02    // may run a long time with no button (life): sleeps later
#define GF_TWO 0x04        // a two-player game over the radio (RADIO=1 builds): engine::runTwo
#define GF_TOOL 0x08       // in the TOOLS card's carousel, not the main one (menu.h; 2026-11-13)
#define GF_KC 0x10         // a game file of the library, on the KC API (kcapi.h; KC_API=1 builds)

#define FRAME_MS 20  // fixed timestep: 50 frames per second

struct GameDef {
  void (*reset)();
  uint8_t (*frame)();
  const char* name;        // PROGMEM, scrolled in the menu
  const char* scoreLabel;  // PROGMEM, e.g. "SCORE " (ignored if scoreless)
  const uint16_t* icon;    // PROGMEM packed 12-row bitmap, row 11 empty
  const uint8_t* intro;    // PROGMEM tune at the start, or NULL (the launch cue)
  const uint8_t* lose;     // PROGMEM tune when the round is lost, or NULL
  const uint8_t* win;      // PROGMEM tune when it's won, or NULL
  uint8_t flags;
  uint8_t twoId;           // GF_TWO: the link's game id is TWO_GAME_BASE + this, fixed for the game (not its menu slot)
};

/* ---- The game pool ----

   Only one game runs at a time, so the games share one RAM area instead of
   each keeping its own statics: a game's file declares its variables in a
   `struct Pool { ... };`, then GAME_POOL(Pool), and reaches them as P.name
   (P is a reference the compiler folds away: P.lives costs what a static
   did). The engine zeroes the pool when a card starts that isn't the one
   whose variables it holds (claimPool), so a game always starts from zeros,
   as at power-on; played again with no other card in between, it finds
   what it left, as before. No initialisers in a Pool (it starts zeroed:
   set values in reset(); GAME_POOL refuses a struct with any). What must
   outlive another card (a choice, a recording) stays a plain static
   outside the Pool. Effects read from the pool are stopped before it is
   zeroed (sound::forget), so a RAM effect list may live in it.
   POOL_BYTES is the KC API's pool (kcabi.h KC_POOL_BYTES: a game file's
   1,152 bytes plus the system's 96 for it); every stock game's Pool fits
   it (test_pool.cpp). */
#define POOL_BYTES 1248

namespace engine {
extern uint8_t pool[POOL_BYTES];
/* The card g is about to run: zero the pool unless g's variables are in it. */
void claimPool(const GameDef& g);
/* Forget whose variables the pool holds (the next claim zeroes it). */
void dropPool();
/* The pool zeroed for a user that isn't a card (the USB link's session,
   usblink.h): effects playing from it stopped, and nobody's variables in it,
   so the next card starts from zeros. */
void borrowPool();
}  // namespace engine

#ifdef KC_HOST
namespace engine {
struct PoolUse {  // the host builds: each layout's size, to check POOL_BYTES against (test_pool.cpp)
  struct Entry {
    const char* file;
    const char* type;
    unsigned bytes;
  };
  static Entry* entries() {
    static Entry e[64];
    return e;
  }
  static int& count() {
    static int n;
    return n;
  }
  PoolUse(const char* file, const char* type, unsigned bytes) {
    if (count() < 64) entries()[count()++] = {file, type, bytes};
  }
};
}  // namespace engine
#define GAME_POOL_HOST(T, name) static engine::PoolUse poolUse_##name(__FILE__, #T, sizeof(T));
#else
#define GAME_POOL_HOST(T, name)
#endif
#define GAME_POOL_AS(T, name)                                                            \
  static_assert(sizeof(T) <= POOL_BYTES, #T " is larger than the game pool (POOL_BYTES)"); \
  static_assert(__is_trivial(T), #T " has initialisers: the pool starts zeroed, set them in reset()"); \
  static_assert(alignof(T) <= 8, #T " needs more alignment than the pool has");          \
  GAME_POOL_HOST(T, name)                                                                \
  static T& name = *reinterpret_cast<T*>(engine::pool)
#define GAME_POOL(T) GAME_POOL_AS(T, P)

namespace engine {

extern uint16_t score;  // written by the running game

uint8_t numGames();
const GameDef& game(uint8_t idx);
#if KC_API
/* What the menu shows for a game (KC_API=1 builds): its name (PROGMEM), and its icon as packed rows
   (gfx::drawIconP): the GameDef's, or for the owner's slot (GF_KC) drawn into rows. Without the KC
   API the menu reads the GameDef as before (so the stock image stays the same bytes). */
const char* gameName(uint8_t idx);
const uint16_t* gameIcon(uint8_t idx, uint16_t rows[MATRIX_H]);
/* A game file of the library (GF_KC) shares its GameDef with the others of its kind: runGame() names
   the one to run first (kc::select). */
void selectGame(uint8_t idx);
#endif
/* The game's record slot in the saves (save::hiScore, submitScore, lastGame), fixed for the game whatever
   its menu place (registry.cpp); gameOfSlot() is its menu index again (0 if no game has that slot). */
uint8_t saveSlot(uint8_t idx);
uint16_t recordOf(uint8_t idx);  // the best score of a table entry, wherever it is kept
uint8_t gameOfSlot(uint8_t slot);
/* The TOOLS card's carousel (registry.cpp): how many, and the i-th one's
   index in the games' table. */
uint8_t numTools();
uint8_t toolGame(uint8_t i);

/* Run one round of game idx; returns when it ends or the player exits. */
void runGame(uint8_t idx);
/* The same for any table entry, its record kept in slot. The sound setting changed meanwhile (the pause's
   Up / Down) is written to the saves when the round ends. */
void runRound(const GameDef& g, uint8_t slot);

/* A game with something to keep (an adventure's progress) sets onLeave in
   its reset(): the engine calls it when the round is left with B + A (also
   from the pause), when it goes back to the menu on USB, and before the
   board sleeps (also from a pause left alone, after which the round
   carries on when woken: onLeave must only save). The state itself goes through these (save.h),
   which a game may also call at its own save points: the picture stays on, but
   the write holds the game up for a few ms. */
extern void (*onLeave)();
bool loadState(uint16_t tag, void* buf, uint8_t len);
void storeState(uint16_t tag, const void* buf, uint8_t len);
void clearState(uint16_t tag);

/* The owner's things, kept in DataFlash slots (save.h, "Items": the slots
   and each one's format): DRAW's pictures, BADGE's text. loadItem() copies
   up to max bytes and returns the stored length (0 = empty); storeItem()
   writes only if the bytes changed (len 0 empties the slot) and holds the
   game up for a few ms: at a moment that suits (a picture finished, the
   card left: onLeave), never every frame. */
uint8_t loadItem(uint8_t id, void* buf, uint8_t max);
void storeItem(uint8_t id, const void* buf, uint8_t len);
/* A mark (save.h: MARK_*): how far a game got, one number. storeMark() only ever raises it; 0 forgets it. */
uint16_t loadMark(uint8_t slot);
void storeMark(uint8_t slot, uint16_t v);

/* Set by a game while it shows something meant to be watched for as long
   as it is up (BADGE's scrolling name, DRAW's slideshow): the round then
   never sleeps or leaves for want of a press (a
   badge scrolls until a press). Cleared at the start of every round; the
   pause still sleeps when left alone. */
extern bool keepAwake;

/* How long the board may sit untouched before it sleeps, from the
   setting (menu), in ms. */
uint32_t idleSleepMs();
/* Write the sound's current volume to the settings record (nothing if it is the one stored): at each change,
   the pause's Up / Down and the menu's B tap. */
void keepVolume();

#if KC_RADIO
/* ---- Two players (GF_TWO; RADIO=1 builds; GAMES.md, "Two players") ----

   runGame() of a GF_TWO entry runs runTwo(): the pairing screen (searching,
   the pair's 2-digit code on both screens, A on both, B back to the menu,
   given up after a minute), then the session, then "link lost" and the
   pairing screen again (a rematch) or the menu. In the session reset() and
   frame() run on both boards, frame() once per link frame (link::tick(),
   50 a second), in step. The board with the larger id is the host: its
   frame() runs the whole game with both players' buttons and puts a
   snapshot of what the other board must show in twoOut(); the guest's
   frame() takes that snapshot from twoIn(). Neither draws: the game sets
   twoDraw in reset(), and the engine calls it before each redraw, in a gap
   the link can spare (the host's frame() runs 3 ms before its send, and a
   picture plus the redraw take more than that on the chip). The guest's
   buttons go to the host by themselves (the engine's part of the packet);
   they reach the host's frame() two frames late (more with a lost frame),
   and the host's own are held back TWO_HOST_DELAY frames to match, so
   neither player is quicker. Both frames end
   with twoShared(): the fingerprint of the state both boards should agree
   on, which the engine checks across the link (desyncs are counted).
   No sleep, no pause and no flash writes in a session: the radio is on
   (link::end() comes first, always). A game with something to keep sets
   onLeave in reset(): the engine calls it after each session, the radio
   off (lost, left or ended), where it may write (storeVersus()).
   The guest's game may also send a few bytes of its own (twoGuestOut():
   what the host can't know, such as its stored record against the host),
   repeated in every answer until changed. */

#define TWO_SNAP_MAX 13      // bytes of a host's snapshot (16 a frame, 3 the engine's)
#define TWO_GUEST_GAME_MAX 4 // bytes of the guest's game (16 a frame, 8 the engine's)
#define TWO_HOST_DELAY 2     // frames the host's own buttons wait: as late as the guest's

struct Pad {
  uint8_t held;     // BTN_* down now
  uint8_t pressed;  // BTN_* pressed since the last frame (none lost with a lost frame)
};

bool twoHost();                // this board runs the game
const Pad& twoPad(uint8_t p);  // 0: this board's player (the host's TWO_HOST_DELAY frames late); 1 (the host): the other's
bool twoIn(const uint8_t*& data, uint8_t& len);  // the guest: the host's newest snapshot; true if new this frame
void twoOut(const uint8_t* data, uint8_t len);   // the host: this frame's snapshot (up to TWO_SNAP_MAX)
void twoShared(uint16_t fp);                     // both: the shared state's fingerprint after this frame
extern void (*twoDraw)();                        // set in reset(): draws this board's picture of the game
uint16_t twoHash(const uint8_t* p, uint8_t len); // a 16-bit fingerprint of some bytes (FNV-1a, folded)
void twoGuestOut(const uint8_t* data, uint8_t len);  // the guest: its game's bytes (up to TWO_GUEST_GAME_MAX), kept
bool twoGuestIn(const uint8_t*& data, uint8_t& len); // the host: the guest's newest game bytes; false until heard
/* The record between this pair of boards in this game (save.h, "versus"):
   twoVersusTag() names the pair (the other board's id and the game), in a
   session; loadVersus() reads it any time, storeVersus() writes flash, so
   only from onLeave (after the session). */
uint16_t twoVersusTag();
bool loadVersus(uint16_t tag, uint8_t& mine, uint8_t& theirs);
void storeVersus(uint16_t tag, uint8_t mine, uint8_t theirs);

/* What runTwo() is showing, for the test firmware (twotest/) and the tests. */
enum TwoUi : uint8_t { TWO_UI_NONE, TWO_UI_PAIR, TWO_UI_PLAY, TWO_UI_END };
TwoUi twoUi();
void runTwo(const GameDef& g);

/* The engine's side of a session, one per board (the host tests run two). */
struct TwoStats {
  uint32_t ticks;      // frames run
  uint32_t fresh;      // frames with new bytes from the other board
  uint32_t checked;    // the guest: snapshots whose fingerprint it compared
  uint32_t desyncs;    // the guest: ... and found different from the host's
  uint32_t echoOk;     // the host: the guest's fingerprint matched its own for that frame
  uint32_t echoBad;    // ... and didn't
  uint32_t lagSum, lagMax;  // the host: frames between its frame and the guest's echo of it
  uint32_t stepUs, stepMaxUs;    // the last / longest frame() (with the engine's part), us
  uint32_t drawUs, drawMaxUs;    // the last / longest twoDraw(), us
  uint32_t flushUs, flushMaxUs;  // the last / longest display::flush() in a session, us
};

class TwoSession {
 public:
  void begin(bool host, uint32_t peer = 0);  // peer: the other board's id (link::Core::peer())
  /* One link tick: what the other sent, the game's frame(), what goes back.
     mine: this board's player's buttons. Returns frame()'s result. */
  uint8_t tick(link::Core& l, const GameDef& g, const Pad& mine);
  bool host() const { return isHost; }
  TwoStats stats = {};
  uint8_t corrupt = 0;  // the tests: >0 spoils that many of the next snapshots this board takes in (a desync)

  /* The game's view (twoPad, twoIn, twoOut, twoShared act on the current one). */
  bool isHost = false;
  uint32_t peer = 0;
  uint8_t game = 0;          // the link's game id (twoVersusTag)
  Pad pads[2] = {};
  uint8_t guestOut[TWO_GUEST_GAME_MAX] = {}, guestOutLen = 0;  // the guest: its game's bytes
  uint8_t guestIn[TWO_GUEST_GAME_MAX] = {}, guestInLen = 0;    // the host: the guest's, as last heard
  bool guestInAny = false;
  Pad hostLag[TWO_HOST_DELAY] = {};  // the host: its own buttons of the last frames, oldest first
  uint8_t theirCounts[3] = {}, theirAge = 0;
  bool anyIn = false, inNew = false;
  uint8_t in[link::PAYLOAD_MAX] = {}, inLen = 0;
  uint16_t inFrame = 0, inFp = 0;
  uint8_t out[TWO_SNAP_MAX] = {}, outLen = 0;
  uint16_t fp = 0;
  bool fpSet = false;
  uint8_t myCounts[6] = {};
  uint8_t ringFrame[16] = {};
  uint16_t ringFp[16] = {};
  bool ringUsed[16] = {};
  uint8_t echoFrame = 0;
  uint16_t echoFp = 0;
  bool echoValid = false;
  uint8_t lastEcho = 0;      // the host: the last echo checked (a guest that missed a frame repeats it)
  bool anyEcho = false;
};
extern TwoSession* twoCur;  // the session frame() is running in
TwoSession& twoBoard();     // this board's
/* The link settings runTwo() pairs with (the test firmware changes
   nearDbm); game is set from the entry. */
extern link::Config twoLink;
/* Set by the test firmware: leave the session (or the pairing) now. */
extern bool twoLeaveAsked;
#endif

/* Shared helpers (games and menu may use them too) */
void showFaceP(const uint16_t* iconP, uint16_t holdMs);
void scrollP(const char* msgP);                   // blocking, any button skips
void scrollNumP(const char* labelP, uint16_t n);  // "<label><n>", same
void fadeTo(uint16_t f, uint16_t ms);             // blocking fade of the whole picture
/* The exit's pictures (engine.cpp): the ring round the edge, full at progress
   255 (track: the edge blanked first, so the way to go shows dark), drawn into
   the framebuffer; and the iris closing on the picture on screen (blocking,
   about 0.2 s, ends dark). */
void drawExitRing(uint8_t progress, bool track);
void exitIris();
void wait(uint16_t ms);                           // blocking, keeps polling input

/* Something a game slides along a row with Left / Right (a paddle, a
   cannon): a press steps it one pixel at once; held, it carries on after
   firstMs, then a pixel every everyMs. So a tap is always exactly one
   pixel, however quick or slow the finger. (With a plain "a pixel every
   40 ms held" a tap of 60-120 ms moved BRICKS's paddle two or three, and a
   one-pixel move couldn't be made: found playing it on the simulator as a
   newcomer would, 2026-11-22.) Rolling from one to the other, the newer
   press goes on. Call it once a frame (it keeps time in frames, so a pause
   stops it); it consumes Left's and Right's presses. Returns -1, 0 or +1:
   the step to take now. Keep the Slide in the game's pool (zeroed is right). */
struct Slide {
  int8_t dir;    // the way being held, 0 none
  bool going;    // past the first wait
  uint16_t ms;   // since the last step
};
int8_t slide(Slide& s, uint16_t firstMs, uint16_t everyMs);
/* The same from given buttons (TENNIS FOR TWO's pads): Left / Right pressed this frame, and held. */
int8_t slideFrom(Slide& s, bool pressL, bool pressR, bool heldL, bool heldR, uint16_t firstMs, uint16_t everyMs);

}  // namespace engine

#endif
