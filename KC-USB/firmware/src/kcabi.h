/*
 * kcabi.h — what the system and a game file built on the KC API (studio/api/kc.h) agree on
 * (started 2026-11-25). kc.h includes it for its inline calls, the system
 * (src/kcapi.cpp) for the other side; studio/api/kc_game.ld.in for the addresses.
 *
 * A game file is linked on its own, not with the system: its code and constants in the
 * library's part of the flash, its variables in the game pool, and every call into the system through one
 * table of C functions whose address the system keeps at KC_API_PTR. So a game file doesn't
 * depend on which build of the system it lands on: only on these numbers and on the table's
 * version.
 *
 * The table only grows: a new version adds entries at the end and never changes one, so a game
 * built for version n runs on every system of version n or later. A system refuses a game whose
 * `api` is newer than its own.
 *
 * The library (2026-11-25): game files sit anywhere in the library's area of the flash
 * (KC_LIB_BASE..KC_LIB_END), each on a 4 KB boundary. A game file is linked at KC_LINK_BASE and
 * moved where it is installed by its fix-ups: the list of its 32-bit words that hold an address
 * inside it (its header's pointers, a table of pointers, an instruction's upper 20 bits: a `lui`).
 * Moving it by d, a multiple of 4 KB, is adding d to each of those words: the lower 12 bits of an
 * address never change, so neither does the instruction that adds them. The installer applies them
 * (the page, tools/kc_link.py, tools/kc_game.py), knowing the address; the board only checks the
 * header (its `base` is where it lies). The pool's addresses and the table's are the same wherever
 * a game lies.
 *
 * C, exact-width types only (GCC and clang name `int` and `long` differently in C++, and the two
 * meet here: the system is built with GCC, a game in KC Studio with clang).
 */
#ifndef KC_KCABI_H
#define KC_KCABI_H

/* The numbers below are read by C (unsigned) and by the linker (studio/api/kc_game.ld.in, which
   has no `u`), and by tools/kc_game.py. */
#ifdef KC_LINKER_SCRIPT
#define KC_N(x) x
#else
#define KC_N(x) x##u
#endif

#define KC_API_VERSION 1

/* The flash word holding the table's address: right after the system's image header (kcboot.h's
   KcAppHeader, 32 bytes at 0x4100). */
#define KC_API_PTR KC_N(0x4120)
/* The library: game files from KC_LIB_BASE to the end of the CodeFlash, each starting on a
   KC_LIB_ALIGN boundary and at most KC_GAME_MAX long (the system's image must end below it:
   tools/boot_ld.py checks). A game file is linked at KC_LINK_BASE (the owner's slot until
   2026-11-25, so the game files linked then still lie there unmoved). */
#define KC_LIB_BASE KC_N(0x20000)
#define KC_LIB_END KC_N(0x70000)
#define KC_LIB_ALIGN KC_N(0x1000)
#define KC_LINK_BASE KC_N(0x60000)
#define KC_GAME_MAX KC_N(0x20000)
/* The game pool (engine.h), at the start of the RAM in a build with the KC API. A game file's
   variables take the first KC_GAME_RAM bytes; the system's own state for the game (KcRun,
   kcapi.cpp) the rest. */
#define KC_POOL_BASE KC_N(0x20000000)
#define KC_POOL_BYTES KC_N(1248)
#define KC_RUN_BYTES KC_N(96)
#define KC_GAME_RAM (KC_POOL_BYTES - KC_RUN_BYTES)
/* The system's variables the stock games reach directly (the inline gfx::px writes the framebuffer; the engine's
   score, keepAwake and onLeave; TENNIS FOR TWO's twoDraw): KcShared (below), right after the pool, at addresses a
   game is linked with (--defsym) and the system's linker script asserts (tools/boot_ld.py). A variable never goes
   through the stubs of src/stockabi.txt: a game's store to it would land on the stub, in flash (twoDraw did until
   2026-11-26: the match was never drawn; tools/stock_abi.py check refuses it now). Then the keep area: the plain
   statics some stock games keep across other cards (MUSIC's recording), each game at its own offset. */
#define KC_SHARED_BASE KC_N(0x200004E0)
#define KC_SHARED_BYTES KC_N(156)
#define KC_SHARED_FB KC_N(0)
#define KC_SHARED_SCORE KC_N(144)
#define KC_SHARED_KEEPAWAKE KC_N(146)
#define KC_SHARED_ONLEAVE KC_N(148)
#define KC_SHARED_TWODRAW KC_N(152)
#define KC_KEEP_BASE KC_N(0x2000057C)
#define KC_KEEP_BYTES KC_N(304)
/* The code area: a stock game's hot functions (KC_RAM, sys.h: flash costs 8 cycles a word, and LANTERN's frame is
   5 times slower from it) run from here. They lie in the game's file (ramLoad) and are copied to the start of the
   area when the game is selected; the game is linked to run them here, and the calls into them from the file are
   fixed up the other way (an offset's bit 0). One game at a time, so one area. */
#define KC_CODE_BASE KC_N(0x200006AC)
#define KC_CODE_BYTES KC_N(1792)

#define KC_GAME_MAGIC KC_N(0x4147434B)  // "KCGA", the file's first word
/* A .kcg file: the game file's bytes (its header's end - base), then its fix-ups, which the
   installer reads and never writes to the flash: KC_FIXUP_MAGIC, the count (uint32), then that
   many offsets from the file's start (uint16, rising), padded with zeros to 4 bytes. A file with
   none (made before 2026-11-25) can lie only at KC_LINK_BASE. */
#define KC_FIXUP_MAGIC KC_N(0x5846434B)  // "KCFX"
#define KC_FIXUP_MAGIC32 KC_N(0x5946434B)  // "KCFY": the same with 32-bit offsets, for a file over 64 KB
#define KC_KIND_GAME 0
#define KC_KIND_TOOL 1
#define KC_KIND_TWO 2

#ifndef KC_LINKER_SCRIPT
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game file's first bytes (section .kc_game, its first): written by the GAME(),
   TOOL() and GAME_FOR_TWO() macros of kc.h, the addresses filled in by the linker
   (studio/api/kc_game.ld.in). Pointers only, so that both compilers lay it out in flash as
   written, with no code run to fill it. */
struct KcGame {
  uint32_t magic;    // KC_GAME_MAGIC
  uint16_t api;      // the KC_API_VERSION it was built for
  uint8_t kind;      // KC_KIND_*
  uint8_t format;    // this structure's version: 1
  const void* base;  // where it lies (linked at KC_LINK_BASE, moved by the fix-ups)
  const void* end;   // the end of its flash: code, constants and the variables' starting values
  const char* name;  // capitals, digits and spaces, 1 to 16
  const char* icon;  // 11 rows of 12 characters as drawImage() reads them, or NULL
  const char* intro; // melodies as play() reads them, or NULL
  const char* win;
  const char* lose;
  uint16_t* score;
  void (*setup)(void);
  void (*loop)(void);
  void (*leave)(void);  // NULL if the game has none
  /* Its variables (all in the pool): the starting values copied from dataLoad to
     [dataStart, dataEnd), then zeros up to bssEnd, then the constructors between initStart and
     initEnd run, at the start of every round. */
  const uint32_t* dataLoad;
  uint32_t* dataStart;
  uint32_t* dataEnd;
  uint32_t* bssEnd;
  void (*const* initStart)(void);
  void (*const* initEnd)(void);
};

/* Format 2 (the stock games, 2026-11-25): right after the KcGame above, in the same section (stockgames/wrap.cpp).
   A game file of the KC API (format 1) has none: its header is the KcGame alone. */
struct KcGameExt {
  const void* def;  // the game's own GameDef (src/engine.h), which the system runs as it stands
  uint8_t slot;     // its record's slot in the stock saves (save.h), 0xFF: none (its record is a log of its own)
  uint8_t flags;    // KC_GF_*
  uint16_t stateTag;  // its saved state's tag (save.h, loadState), 0: none: taken out with the game
  uint8_t item;     // its item (save.h, ITEMS), 0xFF: none: its progress, taken out with the game (the owner's own things are kept)
  uint8_t pad[3];
  const uint32_t* ramLoad;  // its hot code (KC_RAM): where it lies in the file, copied to [ramStart, ramEnd) in the code area
  uint32_t* ramStart;
  uint32_t* ramEnd;  // = ramStart: none
};
struct KcStockGame {
  KcGame head;
  KcGameExt ext;
};
#define KC_GF_STOCK 1  // a stock game: it keeps its record and its saved state in the stock slots

/* The system's table (src/kcapi.cpp), version 1. Lights are 0..4 (OFF..FULL), buttons kc.h's
   BUTTON_* bits, booleans 0 or 1. */
struct KcApi {
  uint32_t version;  // KC_API_VERSION of the system
  uint32_t count;    // the number of function entries after these two words

  /* The round */
  void (*win)(void);
  void (*lose)(void);
  uint16_t (*record)(void);
  void (*keepAwake)(uint8_t on);

  /* The screen */
  void (*clear)(void);
  void (*fillScreen)(uint8_t light);
  void (*drawPixel)(int16_t x, int16_t y, uint8_t light);
  uint8_t (*getPixel)(int16_t x, int16_t y);
  void (*drawLine)(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t light);
  void (*drawRect)(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t light);
  void (*fillRect)(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t light);
  void (*drawCircle)(int16_t x, int16_t y, int16_t r, uint8_t light);
  void (*fillCircle)(int16_t x, int16_t y, int16_t r, uint8_t light);
  void (*drawImage)(int16_t x, int16_t y, int16_t width, const char* picture, uint8_t light);  // light 0xFF: as written
  void (*drawChar)(int16_t x, char c, uint8_t light);
  int16_t (*drawText)(int16_t x, const char* text, uint8_t light);
  void (*drawNumber)(int16_t xRight, int16_t y, uint16_t n, uint8_t light);
  void (*scroll)(const char* text);
  void (*scrollNumber)(uint16_t n);
  void (*invertScreen)(void);
  void (*shiftScreen)(int16_t dx, int16_t dy);

  /* The buttons */
  uint8_t (*pressed)(uint8_t buttons);
  uint8_t (*released)(uint8_t buttons);
  uint8_t (*held)(uint8_t buttons);
  uint8_t (*repeated)(uint8_t buttons);
  uint16_t (*heldTime)(uint8_t button);
  int8_t (*slide)(uint16_t everyMs);

  /* Time, chance */
  uint32_t (*millis)(void);
  uint32_t (*frames)(void);
  void (*delay)(uint16_t ms);
  int32_t (*random)(int32_t min, int32_t max);

  /* Sound */
  void (*tone)(uint16_t hz, uint16_t ms);
  void (*sweep)(uint16_t fromHz, uint16_t toHz, uint16_t ms);
  void (*noise)(uint16_t hz, uint16_t ms);
  void (*play)(const char* melody);
  uint8_t (*playing)(void);
  void (*stopSound)(void);
  void (*noteOn)(uint16_t hz);
  void (*noteOff)(void);

  /* Saving */
  void (*saveBytes)(const void* data, uint8_t length);
  uint8_t (*loadBytes)(void* data, uint8_t length);
  void (*forget)(void);

  /* Two players */
  uint8_t (*player)(void);
  void (*send)(int32_t n);
  int32_t (*received)(void);

  /* The clock */
  uint8_t (*clockIsSet)(void);
  uint8_t (*hour)(void);
  uint8_t (*minute)(void);
  uint8_t (*second)(void);

  /* What the compilers call by themselves (a struct copied, an array cleared) */
  void* (*memcpy)(void* to, const void* from, size_t n);
  void* (*memset)(void* to, int byte, size_t n);
  void* (*memmove)(void* to, const void* from, size_t n);

  /* The stock games' calls (stockabi.txt, tools/stock_abi.py): their mangled names, one per entry, in order */
  const void* const* stock;
  uint32_t stockCount;
};

#define KC_API_ENTRIES ((offsetof(struct KcApi, stock) - 2 * sizeof(uint32_t)) / sizeof(void*))  // the functions, not the stock table's fields

#ifdef __cplusplus
}
#endif
#endif  // KC_LINKER_SCRIPT
#endif
