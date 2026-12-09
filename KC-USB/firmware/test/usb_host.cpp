/*
 * usb_host.cpp — src/usbcdc.h faked for the host tests (usb_host.h).
 */
#include "usb_host.h"

#include <stdio.h>

#include "host.h"
#include "sys.h"
#include "usbcdc.h"

extern int failures;

std::string usbIn, usbOut;
size_t usbInAt;
int usbInits, usbOffs;
uint32_t usbLastOffMs;
bool usbDeaf;
bool usbHost;
int usbMaxPacket = 63;
std::vector<int> usbPackets;
uint32_t usbBusyTries;
int usbDrops;
std::vector<UsbEvent> usbScript;
static size_t scriptAt;
static bool started;
static int hostDtr, hostStates;

void usbHostReset() {
  usbIn.clear();
  usbOut.clear();
  usbInAt = 0;
  usbInits = usbOffs = 0;
  usbLastOffMs = 0;
  usbDeaf = false;
  usbHost = true;
  usbMaxPacket = 63;
  usbPackets.clear();
  usbBusyTries = 0;
  usbDrops = 0;
  usbScript.clear();
  scriptAt = 0;
  started = false;
  hostDtr = hostStates = 0;
}

/* What the computer has sent by now. */
static void arrive() {
  uint32_t now = host::nowMs();
  while (scriptAt < usbScript.size() && usbScript[scriptAt].at <= now) {
    const UsbEvent& e = usbScript[scriptAt++];
    if (!started) continue;  // the port is down: nobody is there to take it
    usbIn += e.bytes;
    if (e.dtr >= 0) {
      hostDtr = e.dtr;
      hostStates = (hostStates + 1) & 255;
    }
  }
}

static bool lineEnd(char c) { return c == '\n' || c == '\r'; }

static bool record(const char* s, int len) {
  if (len > usbMaxPacket) {
    failures++;
    printf("  FAIL: a %d-byte USB packet (at most %d here)\n", len, usbMaxPacket);
  }
  usbOut.append(s, (size_t)len);
  usbPackets.push_back(len);
  return true;
}

/* ---- the serial port (src/usbcdc.h) ---- */

namespace usbcdc {

void begin() {
  usbInits++;
  started = true;
  hostDtr = 0;
}

void end() {
  usbOffs++;
  usbLastOffMs = host::nowMs();
  started = false;
  usbIn.clear();  // a packet held is gone with the port
  usbInAt = 0;
  hostDtr = 0;
}

bool configured() { return started && usbHost; }

uint8_t available() {
  arrive();
  size_t left = usbIn.size() - usbInAt;
  return (uint8_t)(left > 64 ? 64 : left);
}

int read() {
  arrive();
  return usbInAt < usbIn.size() ? (unsigned char)usbIn[usbInAt++] : -1;
}

uint8_t take(uint8_t* dst, uint8_t max) {
  uint8_t n = 0;
  for (int c; n < max && (c = read()) >= 0;) dst[n++] = (uint8_t)c;
  return n;
}

void holdOut() { host::usbHeld = true; }

bool canSend() {
  if (!configured() || usbDeaf) return false;
  if (usbBusyTries) {
    usbBusyTries--;
    return false;
  }
  return true;
}

bool send(const uint8_t* p, uint8_t n) {
  if (!canSend()) return false;
  record((const char*)p, n);
  return true;
}

bool reply(const char* text, uint8_t n) { return send((const uint8_t*)text, n); }

void drop() { usbDrops++; }

bool dtr() {
  arrive();
  return hostDtr != 0;
}

uint8_t lineStates() {
  arrive();
  return (uint8_t)hostStates;
}

}  // namespace usbcdc
