/*************************************************************************
  KC-USB FIRMWARE (WCH CH592X) — the KeyChainino games on the USB board.

  The engine: an 8-level greyscale scan with even brightness (TMR0), a
  piezo with tunes and effects (TMR1), six buttons (a D-pad, B and A),
  sleep with the chip's RAM kept, records and settings in DataFlash, and
  the core idling between interrupts.

  Menu (menu.h): Left/Right pick a game (hold to run through them, faster
  after three cards), A plays, its name and record scroll over the
  position bar; Up/Down do nothing; B tapped mutes / unmutes, held 1.5 s
  switches the board off. After the games, the TOOLS card (A opens its
  own carousel of CLOCK, TIMER, ALARM, MUSIC, DRAW, BADGE, DICE and LIFE;
  B goes back) and the gear (A: the settings SOUND, SLEEP, SCORES,
  VERSION). On USB the board never sleeps: left alone the menu turns
  into a demo of the cards (any press ends it).
  The clock, the alarm and the timer run whatever the board
  does, asleep too (wall.h, timers.h): due, they ring (any press snoozes
  or answers, A held 1 s stops), and a board woken for a ring goes back to
  sleep after it.
  In a game: hold B + A: it freezes, and a ring fills round the edge to the
  exit (then it closes like an iris); let go
  before that and the game is paused (dimmed, a pause mark), any press
  resumes; left alone, a pause sleeps and Left + A wakes it back into
  it, and a game left alone pauses by itself first. On USB an untouched game goes back to the menu, not to sleep (a
  paused one waits). The sleep time runs from the last touch.
  On the cell the menu sleeps 15 s after the last touch (SLEEP changes it;
  a round waits 60 s), dims to half after 5 s, and a wake with no press
  after it sleeps again after 5 s (power.h).
  Power on: hold Left + A together for 0.3 s while asleep. The cell's
  voltage never switches the board off or keeps it from starting: a low
  cell only blinks an empty battery at the goodbye (battery.h).
  On USB the board is also a serial port: a web page (Web Serial) that
  sends it a command gets the board's info, its saves (a backup and a
  restore), the DRAW pictures and the BADGE text, the clock, and can open
  the drive; the board shows a screen meanwhile, and B gives it back
  (usblink.h). In a game it answers "busy".
  Upload: plug in USB while holding B -> WCH ROM bootloader (make flash).
  If the firmware hangs, the watchdog restarts it within ~2 s, straight
  to the menu; the settings' VERSION card counts these resets. Last
  resort: slide the cell out, wait 30 s, hold B and plug in USB.
  Factory self-test: hold Up while the chip starts (slide the cell
  in, or plug in USB with no cell): then every LED is on while any button
  is down, off when none is (selftest.h). Nothing is stored, a watchdog
  reset never starts it, and a minute with no button down ends it.

  created by Alessandro Matera
* ************************************************************************/

#include "board.h"
#include "brand.h"
#include "display.h"
#include "engine.h"
#if KC_PICTURES
#include "pictures.h"
#endif
#include "gfx.h"
#include "hw.h"
#include "icons.h"
#include "input.h"
#include "keep.h"
#include "kcapi.h"
#include "menu.h"
#include "power.h"
#include "save.h"
#include "selftest.h"
#include "sound.h"
#include "stack.h"
#include "timers.h"
#include "usblink.h"
#include "wall.h"

int main() {
#if KC_STOCK_LIB && !defined(KC_HOST)
  /* The stock games' variables the system shares (the framebuffer, score, onLeave, keepAwake) and the keep area (MUSIC's
     recording, ...) lie at fixed addresses outside .bss (kcabi.h): zero as .bss is at every start. */
  memset((void*)KC_SHARED_BASE, 0, KC_SHARED_BYTES + KC_KEEP_BYTES);
  static_assert(KC_SHARED_BASE + KC_SHARED_BYTES == KC_KEEP_BASE, "the two blocks are one run of RAM");
#endif
  bool wdogReset = hw::watchdogReset();  // before anything can reset again
  uint32_t why = keep::takeWhy();        // where it hung or what faulted, before the scan notes anew (keep.h)
  stack::paint();  // the stack's high-water mark (stack.h)
  hw::init();
#if KC_PICTURES
  /* The Pictures firmware (make PICTURES=1, pictures/pictures.h): the engine without the menu, the games, the
     clock's timers or the self-test; never returns. A watchdog reset isn't counted: the stock firmware's record
     is the games' and stays as they left it. */
  (void)why;
  power::begin();  // USB + B at power-on: straight to the ROM bootloader (Down: our drive)
  randomSeed(hw::entropy());
  display::begin();
  sound::begin();
  save::begin(0);
  hw::watchdogEnable(true);
  pictures::run(wdogReset);
#endif
  bool selfTest = selftest::requested(wdogReset);  // Up held as the chip starts
  power::begin();  // USB + B at power-on: straight to the ROM bootloader

  randomSeed(hw::entropy());  // the engine reseeds from human timing per round

  display::begin();
  sound::begin();
  save::begin(engine::numGames());
  wall::begin();    // time through sleep (the clock unset until the CLOCK card sets it)
  timers::begin();  // the alarm's settings and the clock's trim, from flash
  menu::begin();
  hw::watchdogEnable(true);

  if (selfTest) selftest::run();  // then on as a normal start would

  /* Inserting a cell starts the chip: sleep until the power-on gesture.
     Plugged into USB, there's no battery to save: start at once. After a
     watchdog reset (a hang) neither: straight to the menu, with the reset
     counted (settings, VERSION), so a hang doesn't look like switching
     itself off. */
  if (wdogReset) {
    save::countWatchdogReset(why);
  } else if (hw::vbus()) {
    brand::hello();
  } else {
    brand::wake();  // the face, then the cell's level
  }
  menu::enter();

  for (;;) {
    input::poll();
    usblink::poll();  // the USB link's port on USB, off on the cell (usblink.h)
    /* The page on USB sent a command (usblink.h): served on the connected
       picture, then the menu again. */
    if (usblink::wanted() && usblink::session()) {
      menu::enter();
      continue;
    }
    int8_t sel = menu::tick();
    if (sel >= 0) {
      engine::runGame((uint8_t)sel);  // blocks for the whole round
      menu::enter();
    }
  }
}
