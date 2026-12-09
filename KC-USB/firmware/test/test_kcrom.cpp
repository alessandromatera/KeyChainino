/*
 * test_kcrom.cpp — the patches to WCH's bootloader's RAM copy (src/kcrom.h). The encoders are checked against instructions read in
 * a disassembly of 2.30 (each comment gives the address); the patched image
 * against the dump itself when it is on this disk (firmware/wch-rom/, kept off
 * git: WCH's code), else that test says it was skipped.
 * KC_ROM_PATCHED=path writes the patched copy (from 0x20003400) for objdump.
 */
#include "tests.h"

#include <map>
#include <vector>

#include "board.h"
#include "display.h"
#include "kcrom.h"

using namespace kcrom;

#define OK(c) CHECK(c, "%s", #c)

static int32_t jOffset(uint32_t w) {  // a jal's target, back from its bits
  uint32_t o = ((w >> 31) & 1) << 20 | ((w >> 12) & 0xFF) << 12 | ((w >> 20) & 1) << 11 | ((w >> 21) & 0x3FF) << 1;
  return (int32_t)(o << 11) >> 11;
}
static int32_t bOffset(uint32_t w) {  // a branch's
  uint32_t o = ((w >> 31) & 1) << 12 | ((w >> 7) & 1) << 11 | ((w >> 25) & 0x3F) << 5 | ((w >> 8) & 0xF) << 1;
  return (int32_t)(o << 19) >> 19;
}

KC_TEST(kcrom_encoders_match_the_bootloaders_own_instructions) {
  OK(lbu(X15, X18, -818) == 0xCCE94783u);          // 2000533E
  OK(sb(X0, X18, -818) == 0xCC090723u);            // 20004EF6
  OK(lbu(X15, 24, 6) == 0x006C4783u);               // 20005330
  OK(andi(X15, X15, 0xFC) == 0x0FC7F793u);         // 20004A96
  OK(xori(X14, X14, 64) == 0x04074713u);           // 20004B16
  OK(sw(X15, X14, 160) == 0x0AF72023u);            // 20004DD0
  OK(sw(X14, X15, 244) == 0x0EE7AA23u);            // 2000507A
  OK(lw(X10, X15, 196) == 0x0C47A503u);            // 2000398A
  OK(lui(X15, 0x40001000) == 0x400017B7u);         // 20003884
  OK(srli(X15, X14, 24) == 0x01875793u);           // 20004F72
  OK(addi(27, X0, 249) == 0x0F900D93u);            // 200050A8
  OK(jalr(X1, X1, 38) == 0x026080E7u);             // 20004438
  OK(bgeu(27, X15, 8) == 0x00FDF463u);             // 20005342
  OK(jal(X0, 4) == 0x0040006Fu);                   // the ROM's first word, 0x78000
  OK(lbu(X15, X23, 1029) == 0x405BC783u);          // 20005362
  OK(auipc(X1, 0) == 0x00000097u);                 // 200038E2
  OK(jalr(X1, X1, -178) == 0xF4E080E7u);           // 200038E6
  OK(auipc(X1, 0x1000) == 0x00001097u);            // 200038EA
  OK(jalr(X1, X1, 1440) == 0x5A0080E7u);           // 200038EE
  OK(addi(X15, X0, 0) == 0x00000793u);             // li x15,0
  OK(addi(X15, X9, 248) == 0x0F848793u);           // 2000418C
  OK(lbu(X15, X15, 3) == 0x0037C783u);             // 20004190
  OK(addi(X8, X0, 254) == 0x0FE00413u);            // 20003A98: li x8,254
  OK(ori(X14, X14, 16) == 0x01076713u);            // 200038A4
  OK(bne(X15, X14, 12) == 0x00E79663u);            // 200046BC
  OK(bne(X15, X14, (int32_t)(REPLY - 0x200041A0)) == 0xA2E798E3u);  // 200041A0: A8's own way to the reply
  OK(sub(9, 9, 19) == 0x413484B3u);                // 20005614
  OK(add(X14, X11, X15) == 0x00F58733u);           // 20003A28
  OK(and_(X14, 21, X14) == 0x00EAF733u);           // 20004F22
  OK(or_(X25, X25, X14) == 0x00ECECB3u);           // 200044DC
  OK(bltu(X14, X15, (int32_t)(REPLY - 0x20003AD2)) == 0x0EF76F63u);  // 20003AD2
  OK(slli(X14, X15, 2) == 0x00279713u);            // 200040E6
  OK(srl(X12, X12, X13) == 0x00D65633u);           // not in 2.30: the spec's R-type, funct3 5
  OK(sltiu(X15, X15, 1) == 0x0017B793u);           // not in 2.30: seqz x15,x15
  OK(NOP == 0x00000013u);
  for (int32_t off : {-0x1C3E, -0xCF0, -2048, -2, 2, 0x1C42, 0xFFFFE, -0x100000})
    CHECK(jOffset(jal(X1, off)) == off, "jal %d", off);
  for (int32_t off : {-4096, -16, 8, 24, 4094}) CHECK(bOffset(beq(X15, X0, off)) == off, "branch %d", off);
  for (uint32_t a : {0x2000375Cu, 0x400010C4u, 0x20003F00u, 0x7FFFF800u})
    CHECK(hi(a) + (uint32_t)lo(a) == a && lo(a) >= -2048 && lo(a) < 2048, "%08X", a);
}

KC_TEST(kcrom_code_jumps_where_it_should) {
  CHECK(STATE + sizeof(State) <= ROM_RAM && PATCH_RAM >= 0x20003400u, "the code and its state fit under the copy");
  // the tick: the busy flag, then the VBUS part, whose ways all end at DONE (19), back after the replaced word
  CHECK(CODE[0] == lbu(X15, X18, WINDOW) && CODE[1] == sltiu(X15, X15, 1), "busy = (counter == 0)");
  CHECK(CODE[2] == lui(X14, BUSY) && CODE[3] == sb(X15, X14, lo(BUSY)), "into the state's busy byte");
  OK(VBUS == 4 && CODE[VBUS] == lui(X15, PB_PIN));
  OK(at(9) + bOffset(CODE[9]) == at(13));
  OK(at(12) + jOffset(CODE[12]) == at(19));
  OK(at(14) + bOffset(CODE[14]) == at(19));
  OK(at(17) + bOffset(CODE[17]) == at(19));
  OK(CODE[19] == lbu(X15, X18, WINDOW));
  OK(at(20) + jOffset(CODE[20]) == AT_TICK + 4);
  CHECK(CODE[5] == lw(X15, X15, 0xC4) && CODE[6] == srli(X15, X15, 12), "PB12 off R32_PB_PIN");
  CHECK(hi(SEEN) + (uint32_t)lo(SEEN) == SEEN && hi(BUSY) + (uint32_t)lo(BUSY) == BUSY, "off the lui");
  CHECK(CODE[UID + 5] == jalr(X0, X1, 0), "the UID routine returns");
  // ANIM: not due -> OUT; the frame wraps; back after the poll it replaces
  OK(at(38) + bOffset(CODE[38]) == at(75));
  OK(at(47) + bOffset(CODE[47]) == at(49));
  OK(at(81) + jOffset(CODE[81]) == AT_UART1_POLL + 4);
  CHECK(CODE[80] == addi(X15, X0, 0), "the poll's answer: no byte");
  // the patched places jump into it
  OK(PATCHES[0].at + jOffset(PATCHES[0].now) == at(TICK));
  OK(PATCHES[1].at + jOffset(PATCHES[1].now) == at(UID));
  CHECK(((PATCHES[1].now >> 7) & 31) == X1, "the UID call links");
  const Patch* poll = nullptr;
  for (const Patch& p : PATCHES)
    if (p.at == AT_UART1_POLL) poll = &p;
  OK(poll && poll->at + jOffset(poll->now) == at(ANIM) && ((poll->now >> 7) & 31) == X0);
  // A8: status 0xFE, straight to the common reply
  const Patch& a8 = PATCHES[PATCH_COUNT - 1];
  OK(a8.at == AT_WRITE_CONFIG + 4 && a8.at + jOffset(a8.now) == REPLY);
  OK(PATCHES[PATCH_COUNT - 2].now == addi(X8, X0, 0xFE));
  // the start-up: ROM offset 0x114 in the copy; its copy call (ROM 0x176) nops, its main call kept
  OK(ROM_START == ROM_RAM + 0x114 - 0x94 && AT_COPY_CALL == ROM_START + 0x176 - 0x114);
  OK(AT_COPY_CALL + (-178) == 0x20003830u && AT_MAIN_CALL + 0x1000 + 1440 == ROM_MAIN);
  // EP2: TX NAK + RX ACK (0b0010) -> TX ACK + RX NAK (0b1000) after a request; reply read -> 0b0010
  uint8_t ctrl = 0x12;  // the bus reset's value: auto toggle, TX NAK, RX ACK
  OK((((ctrl ^ 0x0A) & 0x0F) == 0x08) && ((ctrl ^ 0x0A) & 0xF0) == (ctrl & 0xF0));
  uint8_t after = (uint8_t)(((ctrl ^ 0x0A) & 0xF0) | 2);
  CHECK(after == ctrl, "reply read: back to TX NAK, RX ACK");
}

/* A small RV32I interpreter for the patch code (only what CODE uses: it has no compressed words), so the
   tick and ANIM run here as they will on the chip, on a bus of bytes. */
struct Rv {
  uint32_t x[32] = {};
  uint32_t pc = 0;
  std::map<uint32_t, uint8_t> mem;
  uint32_t ld(uint32_t a, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v |= (uint32_t)mem[a + i] << (8 * i);
    return v;
  }
  void st(uint32_t a, uint32_t v, int n) {
    for (int i = 0; i < n; i++) mem[a + i] = (uint8_t)(v >> (8 * i));
  }
  void put(uint32_t a, const void* src, size_t n) {
    for (size_t i = 0; i < n; i++) mem[a + i] = ((const uint8_t*)src)[i];
  }
  bool run(uint32_t from, uint32_t stop, int limit = 1000) {  // false: an unknown word, or no end
    pc = from;
    while (limit-- > 0) {
      if (pc == stop) return true;
      const uint32_t w = ld(pc, 4), op = w & 0x7F, rd = (w >> 7) & 31, f3 = (w >> 12) & 7;
      const uint32_t a = x[(w >> 15) & 31], b = x[(w >> 20) & 31];
      const int32_t immI = (int32_t)w >> 20, immS = ((int32_t)w >> 25) * 32 | (int32_t)((w >> 7) & 31);
      const int32_t immB = (((int32_t)w >> 31) * 4096) | (int32_t)(((w >> 7) & 1) << 11 | ((w >> 25) & 0x3F) << 5 |
                                                                   ((w >> 8) & 0xF) << 1);
      const int32_t immJ = (((int32_t)w >> 31) * (1 << 20)) |
                           (int32_t)(((w >> 12) & 0xFF) << 12 | ((w >> 20) & 1) << 11 | ((w >> 21) & 0x3FF) << 1);
      uint32_t v = 0, next = pc + 4;
      bool write = true;
      switch (op) {
        case 0x37: v = w & 0xFFFFF000u; break;
        case 0x6F: v = pc + 4; next = pc + (uint32_t)immJ; break;
        case 0x67: v = pc + 4; next = (a + (uint32_t)immI) & ~1u; break;
        case 0x63: {
          write = false;
          bool t;
          switch (f3) {
            case 0: t = a == b; break;
            case 1: t = a != b; break;
            case 4: t = (int32_t)a < (int32_t)b; break;
            case 6: t = a < b; break;
            case 7: t = a >= b; break;
            default: return false;
          }
          if (t) next = pc + (uint32_t)immB;
          break;
        }
        case 0x03:
          if (f3 == 4) v = ld(a + (uint32_t)immI, 1);
          else if (f3 == 2) v = ld(a + (uint32_t)immI, 4);
          else return false;
          break;
        case 0x23:
          write = false;
          if (f3 == 0) st(a + (uint32_t)immS, b, 1);
          else if (f3 == 2) st(a + (uint32_t)immS, b, 4);
          else return false;
          break;
        case 0x13:
          switch (f3) {
            case 0: v = a + (uint32_t)immI; break;
            case 1: v = a << (immI & 31); break;
            case 3: v = a < (uint32_t)immI; break;
            case 4: v = a ^ (uint32_t)immI; break;
            case 5: if ((w >> 30) & 1) return false; v = a >> (immI & 31); break;
            case 6: v = a | (uint32_t)immI; break;
            case 7: v = a & (uint32_t)immI; break;
            default: return false;
          }
          break;
        case 0x33: {
          const uint32_t f7 = w >> 25;
          if (f3 == 0 && (f7 == 0 || f7 == 0x20)) v = f7 ? a - b : a + b;
          else if (f3 == 5 && f7 == 0) v = a >> (b & 31);
          else if (f3 == 6 && f7 == 0) v = a | b;
          else if (f3 == 7 && f7 == 0) v = a & b;
          else return false;
          break;
        }
        default: return false;
      }
      if (write && rd) x[rd] = v;
      pc = next;
    }
    return false;
  }
};

constexpr uint32_t COUNTER = 0x20006000u - 818, PA_OUT_R = PA_DIR + 8, PB_OUT_R = PB_DIR + 8;

static Rv patchCode() {
  Rv r;
  r.put(PATCH_RAM, CODE, sizeof(CODE));
  r.put(STATE, &STATE0, sizeof(State));
  r.x[18] = 0x20006000u;  // as main keeps them
  r.x[25] = 1;
  r.x[2] = 0x20006700u;
  return r;
}

KC_TEST(kcrom_tick_runs_busy_flag_and_vbus_window) {
  struct Case {
    uint32_t vbus, seen, counter, busy, seenAfter, counterAfter;
  } cases[] = {
      {1, 0, 0, 1, 1, 0},     // a request since the last tick, USB in: busy, the window starts over
      {1, 1, 1, 0, 1, 0},     // idle, USB in
      {0, 1, 5, 0, 1, 247},   // USB gone: four periods left
      {0, 1, 249, 0, 1, 249}, // already counting out
      {0, 0, 30, 0, 0, 30},   // VBUS never seen: the ROM's own count
      {0, 0, 0, 1, 0, 0},     // a request, VBUS never seen
  };
  for (const Case& c : cases) {
    Rv r = patchCode();
    r.st(PB_PIN, c.vbus << VBUS_BIT, 4);
    r.st(SEEN, c.seen, 1);
    r.st(COUNTER, c.counter, 1);
    CHECK(r.run(at(TICK), AFTER_TICK), "tick ran to its end (VBUS %u, counter %u)", c.vbus, c.counter);
    CHECK(r.ld(BUSY, 1) == c.busy, "busy %u, want %u (counter %u)", r.ld(BUSY, 1), c.busy, c.counter);
    CHECK(r.ld(SEEN, 1) == c.seenAfter && r.ld(COUNTER, 1) == c.counterAfter && r.x[15] == c.counterAfter,
          "seen %u counter %u x15 %u (VBUS %u, counter %u)", r.ld(SEEN, 1), r.ld(COUNTER, 1), r.x[15], c.vbus,
          c.counter);
  }
}

KC_TEST(kcrom_anim_steps_the_bar_and_keeps_everything_else) {
  const uint32_t otherA = 0x03C0u | 0x0200u, otherB = 0x0040E000u;  // buttons, PA9's OUT, USB, piezo...
  auto fresh = [&](uint32_t now, uint32_t next, uint8_t frame, uint8_t busy) {
    Rv r = patchCode();
    r.st(SYSTICK_CNTL, now, 4);
    r.st(STATE, next, 4);
    r.st(STATE + 4, frame, 1);
    r.st(BUSY, busy, 1);
    r.st(PA_OUT_R, otherA | LINES_A, 4);  // junk on the matrix lines, as the games may leave
    r.st(PA_DIR, otherA | 0x0C00u, 4);
    r.st(PB_OUT_R, otherB | LINES_B, 4);
    r.st(PB_DIR, otherB | 0x01u, 4);
    for (uint32_t i = 10; i <= 13; i++) r.x[i] = 0xA5A50000u + i;
    r.x[14] = r.x[15] = 0xDEADBEEFu;
    return r;
  };
  auto kept = [](Rv& r) {
    for (uint32_t i = 10; i <= 13; i++)
      if (r.x[i] != 0xA5A50000u + i) return false;
    return r.x[2] == 0x20006700u && r.x[15] == 0;
  };
  // not due: nothing changes
  Rv r = fresh(1000, 2000, 3, 0);
  OK(r.run(at(ANIM), AT_UART1_POLL + 4) && kept(r));
  OK(r.ld(STATE + 4, 1) == 3 && r.ld(STATE, 4) == 2000 && r.ld(PA_OUT_R, 4) == (otherA | LINES_A));
  // due: the next frame, next = now + step; only the matrix lines change
  for (uint8_t busy : {0, 1})
    for (uint8_t f = 0; f < BAR_FRAMES; f++) {
      Rv s = fresh(5000, 4000, f, busy);
      OK(s.run(at(ANIM), AT_UART1_POLL + 4) && kept(s));
      const unsigned g = (f + 1u) % BAR_FRAMES;
      CHECK(s.ld(STATE + 4, 1) == g, "frame %u -> %u", f, s.ld(STATE + 4, 1));
      CHECK(s.ld(STATE, 4) == 5000 + (STEP_TICKS >> busy), "next %u (busy %u)", s.ld(STATE, 4), busy);
      const Frame& fr = STATE0.frames[g];
      OK(s.ld(PA_OUT_R, 4) == (otherA | fr.a) && s.ld(PA_DIR, 4) == (otherA | fr.a | LIGHT_CATHODE));
      OK(s.ld(PB_OUT_R, 4) == (otherB | fr.b) && s.ld(PB_DIR, 4) == (otherB | fr.b));
    }
  // SysTick's low word wraps: still due, and not due a tick early
  Rv w = fresh(0x00000100u, 0xFFFFFF00u, 0, 0);
  OK(w.run(at(ANIM), AT_UART1_POLL + 4) && w.ld(STATE + 4, 1) == 1 && w.ld(STATE, 4) == 0x100u + STEP_TICKS);
  Rv e = fresh(0xFFFFFEFFu, 0xFFFFFF00u, 0, 0);
  OK(e.run(at(ANIM), AT_UART1_POLL + 4) && e.ld(STATE + 4, 1) == 0);
}

/* The copy as RAM holds it: the dump's bytes from ROM_RAM. */
struct Copy {
  std::vector<uint8_t> b;
  uint16_t* half(uint32_t a) { return (uint16_t*)&b[a - ROM_RAM]; }
};

KC_TEST(kcrom_patches_fit_the_dumped_bootloader) {
  FILE* f = fopen("wch-rom/boot-2.30.bin", "rb");
  if (!f) {
    printf("  (kcrom: wch-rom/boot-2.30.bin not on this disk: the dump check skipped)\n");
    return;
  }
  Copy c;
  c.b.resize(ROM_SIZE);
  OK(fread(c.b.data(), 1, ROM_SIZE, f) == ROM_SIZE);
  fclose(f);
  auto map = [&](uint32_t a) { return c.half(a); };
  CHECK(patchesFit(map), "every original where the patches expect it");
  // the fingerprint the jump is armed for (hw::romBootloaderSum's weights)
  uint32_t sum = 0;
  for (uint32_t i = 0; i < ROM_SIZE / 4; i++) {
    uint32_t w;
    memcpy(&w, &c.b[4 * i], 4);
    sum += w * (2 * i + 1);
  }
  CHECK(sum == 0xC493D19Au, "fingerprint %08X", sum);
  // one word off anywhere a patch looks: no fit, so the jump falls back to the download pin's patch alone
  for (unsigned i = 0; i < PATCH_COUNT; i++) {
    Copy d = c;
    *d.half(PATCHES[i].at) ^= 0x0400;
    auto dm = [&](uint32_t a) { return d.half(a); };
    CHECK(!patchesFit(dm), "patch %u checked", i);
  }
  for (uint32_t a : {AT_MAIN_CALL, AT_MAIN_CALL + 4}) {
    Copy d = c;
    *d.half(a) ^= 0x0400;
    auto dm = [&](uint32_t x) { return d.half(x); };
    CHECK(!patchesFit(dm), "main call at %08X checked", a);
  }
  // the start-up the jump now enters: PLL check, R16_CLK_SYS_CFG = 0x4A (PLL / 10 = 48 MHz), R8_FLASH_CFG = 3
  OK(read32(c.half(ROM_START)) == 0xC6061141u);                   // addi sp,-16 ; sw ra,12(sp)
  OK(read32(c.half(0x200038CC)) == addi(X14, X0, 0x4A));          // li x14,74
  OK(read32(c.half(0x200038D0)) == 0x00E79423u);                  // sh x14,8(x15): 0x40001008
  OK(read32(c.half(0x200038DA)) == 0x80D703A3u);                  // sb x13,-2041(x14): 0x40001807
  // the reply A8 now jumps to: buf = [0x20006210], buf[0] = the command ... buf[4] = x8, the status
  OK(read32(c.half(REPLY)) == 0x210A2783u);                       // lw x15,528(x20)
  OK(read32(c.half(0x20003BF6)) == 0x00878223u);                  // sb x8,4(x15)
  // A8's erase of the code flash from 0, which the patch now never reaches
  OK(read32(c.half(0x2000430A)) == 0x10974505u);                  // li a0,1 (erase) ; auipc ra,0x1
  OK(read32(c.half(0x20004310)) == 0x14E080E7u);                  // jalr ra,334(ra): 0x2000545A
  applyPatches(map);
  for (unsigned i = 0; i < PATCH_COUNT; i++) OK(read32(c.half(PATCHES[i].at)) == PATCHES[i].now);
  OK(read32(c.half(AT_COPY_CALL)) == NOP && read32(c.half(AT_COPY_CALL + 4)) == NOP);
  OK(read32(c.half(AT_MAIN_CALL)) == auipc(X1, 0x1000));          // straight on into main
  if (const char* out = getenv("KC_ROM_PATCHED")) {
    *c.half(BUTTON_CHECK) = 0x4505;
    std::vector<uint8_t> img(ROM_RAM - PATCH_RAM, 0);
    memcpy(img.data(), CODE, sizeof(CODE));
    memcpy(img.data() + (STATE - PATCH_RAM), &STATE0, sizeof(State));
    img.insert(img.end(), c.b.begin(), c.b.end());
    FILE* o = fopen(out, "wb");
    OK(o && fwrite(img.data(), 1, img.size(), o) == img.size());
    if (o) fclose(o);
  }
}

/* The rescue light's frames: row 6's LEDs (cathode L6 = PA15) in the bar's columns, by the LED map itself, on
   the board's own pins. */
static void checkFrames(const uint32_t (&pins)[N_LINES], const char* board) {
  const State st = stateFor(pins);
  for (uint32_t col = 0; col < MATRIX_W; col++) {
    uint8_t a = 0, c = 0;
    display::ledLines(col * MATRIX_H + 6, a, c);
    CHECK(c == BAR_CATHODE && a == barAnode(col), "row 6, column %u: anode L%u cathode L%u", col, a, c);
  }
  for (unsigned f = 0; f < BAR_FRAMES; f++) {
    uint32_t wantA = 0, wantB = 0;
    for (uint32_t col = 0; col < MATRIX_W; col++) {
      if (col + BAR_HALF[f] < 6 || col >= 6u + BAR_HALF[f]) continue;
      const uint32_t p = pins[barAnode(col)];
      (PIN_IS_B(p) ? wantB : wantA) |= PIN_BIT(p);
    }
    CHECK(st.frames[f].a == wantA && st.frames[f].b == wantB, "%s frame %u", board, f);
    CHECK(__builtin_popcount(wantA) + __builtin_popcount(wantB) == 2 * BAR_HALF[f], "%s frame %u: %u LEDs", board,
          f, 2 * BAR_HALF[f]);
    OK((st.frames[f].a & ~LINES_A) == 0 && (st.frames[f].b & ~LINES_B) == 0 && !(st.frames[f].a & LIGHT_CATHODE));
  }
  OK(pins[BAR_CATHODE] == PA15 && LIGHT_CATHODE == 1u << PA15);
}

KC_TEST(kcrom_bar_frames_are_row_6s_columns) {
  const uint32_t pins[N_LINES] = LINE_PINS;
  checkFrames(pins, "KC-USB");
  OK(LINES_A == LINE_MASK_A_EXPECTED && LINES_B == LINE_MASK_B_EXPECTED);
  OK(STATE0.step == STEP_TICKS && STATE0.next == STEP_TICKS && STATE0.frame == 0 && STATE0.busy == 0);
  OK(STATE0.notA == ~LINES_A && STATE0.notB == ~LINES_B && STATE0.cathA == LIGHT_CATHODE);
  for (unsigned f = 0; f + 1 < BAR_FRAMES; f++)  // a breath: out to the edges and back, a column a side a step
    OK(BAR_HALF[f + 1] == BAR_HALF[f] + 1 || BAR_HALF[f + 1] + 1 == BAR_HALF[f]);
  OK(BAR_HALF[0] == 1 && BAR_HALF[BAR_FRAMES - 1] == 2 && BAR_HALF[5] == 6);
  // none of the pins the ROM uses after a jump: PA8/PA9 (UART1), PB10/PB11 (USB), PB12 (our VBUS read)
  OK((LINES_A & (3u << 8)) == 0 && (LINES_B & (7u << 10)) == 0);
}
