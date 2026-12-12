// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright David Lewis
// AirHandlerPico_impl.h: the AirMaster firmware, on the Pico W carrier, Rev B (pivac docs/air-handler-shield-pcb-plan.md §0).
//
// The product sketch is AirMaster/. Each zone or bench folder is a .ino that defines its constants and includes this file
// through a symlink. All of these are optional:
//   HOSTNAME        the unit's default name, before anyone names it
//   ROM_WSUP/WRET   DS18B20 ROMs for the coil's water supply and return. All zero reads the first two probes in search
//                   order until the unit's Sensors page says otherwise.
//   NTC_R0_OHM, NTC_BETA, NTC_RREF_OHM
//   LOG_HOST        send the log to this host by UDP as well as GP0. Leave it out of anything that leaves the house.
//
// Build: arduino-pico core, board "Raspberry Pi Pico W", USB Stack "Adafruit TinyUSB Host (native)", 1 MB filesystem:
//   arduino-cli compile -b rp2040:rp2040:rpipicow:usbstack=tinyusb_host,flash=2097152_1048576 AirMaster
// Needs the Adafruit TinyUSB library. To reflash over USB, unplug 24 VAC and the USB-A cable first, because the micro-USB
// port and the converter share pin 40. Hold BOOTSEL and plug in. AirMaster/factory does this for a new unit.
//
// Connecting. The factory writes each unit an identity holding its setup password (UnitCore.h). The unit starts its own
// WiFi network, AirMaster-<unit id>, when:
//   - it has no saved home WiFi: first setup. It stays up.
//   - it cannot join its saved WiFi. With nobody connected it reboots to try again after 1 minute, then 1, 2 and 5,
//     then every 10. /api/info keeps the first failure of the run as join_fail.
//   - it has been powered up three times within 30 s of each other: recovery, for a forgotten password. Same 10 minutes.
// It tries a new home WiFi by rebooting onto it, since the radio holds one channel and a phone on the setup network would
// drop anyway; a failure brings the setup network back with the reason. The readings carry on through all of this.
//
// Home Assistant, optional: the owner gives the unit an MQTT broker on the Unit page and the readings appear by MQTT discovery,
// with one state message every 10 s. There is no TLS, so the broker's password crosses the home network in the clear. Changing
// stored airflow from Home Assistant is a separate switch, off by default. Those changes obey the same limits as the page, wait
// for the original settings to be saved, ignore retained messages and are held to one per MQTT_WRITE_GAP_MS and MQTT_WRITES_MAX
// per power-up, because each is a write to the SCB's memory, whose endurance is unknown.
//
// The web page is compiled in, compressed (web_page.h, from AirMaster/web). Viewing is open to the network. Changes need
// the admin password (the label's setup password until the owner sets another), the login cookie and the page's X-AirMaster
// header. The page goes over plain HTTP.
//
// The unit listens to the SCB until asked. Then ScbSetJob answers it just long enough to read or change its settings, in
// the sequence scripts/unico-scb.py proved, and stops. It cannot send the thermostat override or the test bytes.
//
//   GET /                   the page for a browser; the JSON line below for anything else, which is what pivac reads
//   GET /data               the JSON line
//   GET /settings           the stored settings the unit last saw, and the last job's result
//   GET /api/info           name, mode, sensors, WiFi, and the networks seen when on the setup network
//   GET /api/backup         the original settings saved before the first change
//   GET /api/log            the last 2,000 characters of the log, logged in
//   POST /api/login, /api/logout, /api/setup, /api/unit, /api/wifi, /api/rescan, /api/settings/read, /api/set,
//        /api/restore, /api/update, /api/reboot, /api/factory-reset
// AirMaster/README.md lists every call and its fields. Each change the page makes is one of these calls.
//
// Pins: native USB is the host for the Unico's USB board, through TP2 and TP3. GP4 and GP5 are I2C to the DS2482
// and the ADS1115. GP8 Y1, GP9 Y2, GP10 W1, GP11 W2 and GP12 FAN drive the LEDs through 220 ohm,
// by PWM at the brightness saved on the unit; the power LED is on 3V3 and takes no setting. GP0 is a log.
//
// The JSON line, which pivac.UnicoSCB reads as JSON and pivac.ArduinoSensor as a Python literal. A sensor that did not read
// is left out, and every SCB field is left out once no status frame has arrived for 10 s. Temperatures include the
// offsets saved on the unit, and cal is 1 when any are set, so pivac's own offsets stay zero for such a unit. Each extra
// 1-wire probe the owner named on the Unit tab follows the four as t_<name>, "t_ceil":78.40, with its own offset:
//   {"wsup":49.81,"wret":55.37,"aret":76.12,"asup":58.40,"g":1,"y1":1,"y2":0,"w1":0,"w2":0,"e":0,"cfm":300,"rpm":1045,
//    "cfm_g":300,"cfm_y1":300,"cfm_y2":600,"cfm_w1":300,"cfm_w2":600,"cfm_e":600,"flags":32,"model":2430,"scb_age":0.4,
//    "y2_s":4312,"cal":1,"rssi":-61,"uptime_ms":123456,"reboots":0,"last_boot":"power on"}
// model is the unit type from the SCB's frame. reboots counts restarts since power-on, the firmware's own and the
// watchdog's; last_boot says why this boot happened: power on, requested, WiFi lost, setup network idle,
// SCB went silent, no SCB frame after boot, watchdog, or reset.
//
// Each unit announces _airmaster._tcp by mDNS with the TXT keys serial, name, host, fw and api. The other units and the
// Home Assistant integration find it by that record. api is API_VERSION, also in /api/info: it rises only when a key that
// AirMaster/README.md lists under The JSON bodies is removed or changes meaning.

#pragma once

#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include <pico/cyw43_arch.h>
#include <stdarg.h>
#include <LittleFS.h>
#include <LEAmDNS.h>
#include <DNSServer.h>
#include <Updater.h>
#include "Adafruit_TinyUSB.h"
#if __has_include("arduino_secrets.h")
#include "arduino_secrets.h"              // a bench or zone build's WiFi, used until the unit has saved its own
#endif
#include "ScbParser.h"
#include "DS2482Bus.h"
#include "ADS1115.h"
#include "ScbSettings.h"
#include "ScbSetJob.h"
#include "UnitCore.h"
#include "HttpRequest.h"
#include "MqttLite.h"
#include "MqttDiscovery.h"
#include "web_page.h"

#define FW_VERSION "1.3.3"
#define API_VERSION 1                     // of the JSON bodies a reader depends on, AirMaster/README.md, The JSON bodies
#define LOG_PORT 5515
#ifndef ROM_WSUP
#define ROM_WSUP { 0, 0, 0, 0, 0, 0, 0, 0 }
#endif
#ifndef ROM_WRET
#define ROM_WRET { 0, 0, 0, 0, 0, 0, 0, 0 }
#endif

const uint8_t PIN_SDA = 4, PIN_SCL = 5;
const uint8_t PIN_Y1 = 8, PIN_Y2 = 9, PIN_W1 = 10, PIN_W2 = 11, PIN_FAN = 12;

const uint32_t SCB_BAUD        = 4800;
const uint32_t WDT_MS          = 8000;
const uint32_t WIFI_JOIN_MS    = 20000;
const uint32_t WIFI_LOST_MS    = 60000;    // reboot: the boot path is the one that joins
const uint32_t SCB_REPORT_MS   = 10000;    // pivac's stale_s: past this the line drops the SCB fields
const uint32_t LED_STALE_MS    = 5000;     // the SCB's own 2 s gap every 14 s must not blink the LEDs
const uint32_t SILENCE_MS      = 20000;    // mounted and silent: send the line coding again
const uint32_t FIRST_FRAME_MS  = 30000;
const uint32_t STALL_REBOOT_MS = 900000;   // 15 min of silence despite the line coding: one restart per power-up
const uint32_t ADC_PERIOD_MS   = 1000;
const uint32_t DS_PERIOD_MS    = 2000;
const uint32_t RESCAN_MS       = 30000;
const uint32_t HTTP_TIMEOUT_MS = 2000;
const uint32_t AP_IDLE_MS      = 600000;   // setup network with nobody on it, when there is a saved WiFi to retry
const uint32_t FALLBACK_IDLE_MS[] = {60000, 60000, 120000, 300000};   // the first retries of a saved WiFi come sooner
const uint32_t BOOT_WINDOW_MS  = 30000;    // a power-up lasting less counts toward recovery
const int      RECOVERY_BOOTS  = 3;
const uint32_t LOGIN_DELAY_MS  = 2000;     // after a wrong password
const size_t   FORM_MAX        = 1500;
const size_t   FIRMWARE_MAX    = 1044480;  // the sketch space with the 1 MB filesystem
const uint32_t MQTT_STATE_MS   = 10000;
const uint32_t MQTT_RETRY_MIN_MS = 5000, MQTT_RETRY_MAX_MS = 300000;
const uint32_t MQTT_CONNECT_MS = 3000;     // each of DNS and TCP; the two must stay well inside WDT_MS
const uint32_t MQTT_WRITE_GAP_MS = 600000; // 10 minutes
const int      MQTT_WRITES_MAX = 24;       // per power-up
const uint32_t STATS_MS        = 300000;

// Survive a reboot and clear at power-on, in the watchdog's scratch registers
const uint32_t SCRATCH_MAGIC = 0xA1B2C3D4;
#define SCRATCH_TAG    watchdog_hw->scratch[0]
#define SCRATCH_STALLS watchdog_hw->scratch[1]    // stall restarts since the last frame, so a silent line restarts the unit once
#define SCRATCH_TOTAL  watchdog_hw->scratch[2]    // reboots since power-on, on the node's line
#define SCRATCH_BOOT   watchdog_hw->scratch[3]    // bit 0: this boot was a power-up, which counts toward recovery;
                                                  // bits 8-15: why the firmware last rebooted (RebootWhy);
                                                  // bits 16-23: retries of the saved WiFi since it last joined
const uint32_t BOOT_RETRIES = 0x00FF0000;
// scratch[4] to [7] belong to the SDK's watchdog_reboot()

enum RebootWhy : uint8_t { RB_RESET, RB_REQUESTED, RB_WIFI, RB_AP_IDLE, RB_SCB_SILENT, RB_SCB_NONE, RB_WATCHDOG, RB_POWER, RB_COUNT };
const char *const REBOOT_TEXT[RB_COUNT] = {"reset", "requested", "WiFi lost", "setup network idle", "SCB went silent",
                                           "no SCB frame after boot", "watchdog", "power on"};
uint8_t lastBoot = RB_POWER;                      // why this boot happened, on the node's line and the page

Adafruit_USBH_Host USBHost;
Adafruit_USBH_CDC  SerialHost;
WiFiServer         server(80);
DNSServer          dns;
WiFiUDP            udp;
ScbParser          parser;
DS2482Bus          bus;
ADS1115            adc;

typedef uint8_t DeviceAddress[8];
const int     MAX_PROBES = 8;
DeviceAddress found[MAX_PROBES];
int           nFound = 0;
DeviceAddress romWsup = ROM_WSUP;
DeviceAddress romWret = ROM_WRET;
bool          romsByIndex = false;
bool          scanAsked = false;             // the owner pressed Find probes

float    foundF[MAX_PROBES];
float    wsup = NAN, wret = NAN, aret = NAN, asup = NAN;
uint32_t lastFrameMs = 0;
bool     haveFrame = false;
bool     y2Active = false;
uint32_t y2StartMs = 0, y2TotalMs = 0;
uint32_t lastAdc = 0, lastDs = 0, lastScan = 0, lastStats = 0, wifiLostAt = 0;
bool     wifiDown = false;

volatile bool mountEvent = false, umountEvent = false;

// --- this unit: identity, saved configuration, how it is connected --------------------------------

enum Mode { M_NORMAL, M_SETUP, M_FALLBACK, M_RECOVERY, M_NO_ID };
const char *const MODE_NAMES[] = {"normal", "setup", "fallback", "recovery", "no-identity"};

const char *const CONFIG_FILE = "/unit.cfg", *const TRY_FILE = "/wifi.try", *const BOOTS_FILE = "/boots",
                  *const BACKUP_FILE = "/backup.txt", *const MODEL_FILE = "/is3036",
                  *const JOIN_FILE = "/join.fail";
extern "C" uint8_t _EEPROM_start;         // the flash's last sector; the factory's page is at its start

unit::Identity   identity;
unit::UnitConfig cfg;
Mode     mode = M_NORMAL;
char     hostLabel[48] = "";
// the other units on the network, and whether this one holds airmaster.local (UnitCore.h, other units)
MDNSResponder::hMDNSService      amService = nullptr;
MDNSResponder::hMDNSServiceQuery amQuery = nullptr;
const int      MAX_PEERS = 16;
const uint32_t ELECT_EVERY_MS = 20000, ELECT_SETTLE_MS = 45000;   // the settle lets the first answers arrive
const uint32_t GROUP_EVERY_MS = 300000, GROUP_SOON_MS = 3000, GROUP_STEP_MS = 500;   // a round of the other units, and one unit of it
const uint32_t GROUP_HTTP_MS  = 1500;     // each of connecting to another unit and its answer; well inside WDT_MS
uint32_t       groupNext = 0;
int            groupAt = 0;
char           joinPw[64] = "";   // a password just set here, to try against the other units' groups
unit::Peer     peers[MAX_PEERS];
int            nPeers = 0;
bool           leading = false;
volatile bool  leadRefused = false;
uint32_t       announcedAt = 0, lastElection = 0;
void announceUnit();
char     apSsid[32] = "";
char     lastError[80] = "";
char     joinNote[48] = "", joinFail[112] = "";   // the last join that failed, and the one on file
bool     fsOk = false, backupSaved = false, bootsCleared = false;
bool     saved3036 = false, sawLongFrame = false;   // the 3036 answer on file, and a 51-byte frame waiting to be compared with it
uint32_t apIdleSince = 0, rebootAt = 0, loginBlockedUntil = 0;

struct SeenNetwork { char ssid[33]; int8_t rssi; bool open; };
const int   MAX_NETWORKS = 16;
SeenNetwork networks[MAX_NETWORKS];
int         nNetworks = 0;


// A frame for the SCB, handed to core 1, which runs the USB stack and so does the write
uint8_t       txFrame[43];
volatile bool txPending = false;
volatile bool recodeUsb = false;               // core 0 asks core 1 to send the 4800 line coding again
uint8_t       usbIdx = 0;

void queueFrame(const uint8_t *f, size_t n) {
  if (txPending || n > sizeof(txFrame)) return;
  memcpy(txFrame, f, n);
  txPending = true;
}
ScbSetJob job(queueFrame);

// --- log: GP0 and UDP, one packet a line -----------------------------------------------------------

class UdpLog : public Print {
 public:
  size_t write(uint8_t c) override {
    Serial1.write(c);
    ring[head] = (char)c;                          // the last lines, for GET /api/log
    head = (head + 1) % sizeof(ring);
    if (held < sizeof(ring)) held++;
    if (n < sizeof(line)) line[n++] = c;
    if (c == '\n' || n == sizeof(line)) flush();
    return 1;
  }
  void flush() override {
#ifdef LOG_HOST
    if (n && WiFi.status() == WL_CONNECTED) {
      udp.beginPacket(LOG_HOST, LOG_PORT);
      udp.write(line, n);
      udp.endPacket();
    }
#endif
    n = 0;
  }
  // The held text, oldest first, as the inside of a JSON string.
  size_t json(char *b, size_t at, size_t len) {
    char one[2] = "";
    for (size_t i = 0; i < held; i++) {
      one[0] = ring[(head + sizeof(ring) - held + i) % sizeof(ring)];
      at = unit::jsonStr(b, at, len, one);
    }
    return at;
  }
 private:
  uint8_t line[200];
  size_t  n = 0;
  char    ring[2000];
  size_t  head = 0, held = 0;
};
UdpLog Log;

// --- reboot ----------------------------------------------------------------------------------------

void rebootNow(RebootWhy why, bool stall) {
  if (stall) SCRATCH_STALLS = SCRATCH_STALLS + 1;
  SCRATCH_TOTAL = SCRATCH_TOTAL + 1;
  uint32_t retries = (SCRATCH_BOOT & BOOT_RETRIES) >> 16;
  if (why == RB_AP_IDLE && retries < 255) retries++;
  SCRATCH_BOOT = (SCRATCH_BOOT & 1) | ((uint32_t)why << 8) | (retries << 16);
  Log.printf("REBOOT: %s\n", REBOOT_TEXT[why]);
  delay(200);
  rp2040.reboot();
}

// --- sensors --------------------------------------------------------------------------------------

float ntcF(float ratio) {                  // 3V3 - Rref - pin - NTC - GND
  if (ratio < 0.01f || ratio > 0.99f) return NAN;   // shorted or open sensor
  float ohm = NTC_RREF_OHM * ratio / (1.0f - ratio);
  float k = 1.0f / (1.0f / 298.15f + logf(ohm / NTC_R0_OHM) / NTC_BETA);
  return (k - 273.15f) * 9.0f / 5.0f + 32.0f;
}

bool romIsZero(const DeviceAddress a) {
  for (int i = 0; i < 8; i++) if (a[i]) return false;
  return true;
}

// A probe already known keeps its last reading through a scan, so a scan for a missing probe costs the others nothing.
void scanBus() {
  DeviceAddress a, was[MAX_PROBES];
  float wasF[MAX_PROBES];
  int nWas = nFound;
  memcpy(was, found, sizeof(was));
  memcpy(wasF, foundF, sizeof(wasF));
  nFound = 0;
  bus.resetSearch();
  while (nFound < MAX_PROBES && bus.search(a)) {
    if (a[0] != 0x28) continue;
    foundF[nFound] = NAN;
    bool known = false;
    for (int i = 0; i < nWas; i++) if (!memcmp(was[i], a, 8)) { foundF[nFound] = wasF[i]; known = true; }
    memcpy(found[nFound++], a, 8);
    bus.setResolution12(a);
    if (!known) Log.printf("probe %02X %02X %02X %02X %02X %02X %02X %02X\n", a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
  }
}

// The reading of the probe with this ROM, without an offset; NAN when it is not on the bus or did not read.
float romF(const uint8_t rom[8]) {
  for (int i = 0; i < nFound; i++) if (!memcmp(found[i], rom, 8)) return foundF[i];
  return NAN;
}

// Unpinned, the water pair is the first two probes in search order, which holds only while there are two: a third can
// sort ahead of either. With more than two the pair reads nothing until the owner chooses them on the Unit tab.
bool orderAmbiguous() { return romsByIndex && nFound > 2; }

float probeF(const DeviceAddress rom, int index) {
  if (romsByIndex) return index < nFound && !orderAmbiguous() ? foundF[index] : NAN;
  return romF(rom);
}

bool extraMissing() {
  for (const unit::ExtraProbe &e : cfg.extras) if (e.used() && !isfinite(romF(e.rom))) return true;
  return false;
}

void serviceDs(uint32_t now) {
  if (!bus.present()) {
    if (now - lastScan >= RESCAN_MS) {
      lastScan = now;
      if (bus.begin()) Log.println("DS2482 found");
    }
    return;
  }
  if (now - lastDs >= DS_PERIOD_MS) {
    lastDs = now;
    for (int i = 0; i < nFound; i++) foundF[i] = bus.readF(found[i]);
    wsup = probeF(romWsup, 0) + cfg.offWsup;
    wret = probeF(romWret, 1) + cfg.offWret;
    bus.convertAll();
  }
  bool missing = romsByIndex ? nFound < 2 : !(isfinite(probeF(romWsup, 0)) && isfinite(probeF(romWret, 1)));
  if ((missing || extraMissing() || scanAsked) && (scanAsked || now - lastScan >= RESCAN_MS)) {
    scanAsked = false;
    lastScan = now;
    scanBus();
  }
}

void serviceAdc(uint32_t now) {
  adc.tick();
  if (now - lastAdc >= ADC_PERIOD_MS) {
    lastAdc = now;
    float rs, rr;
    if (adc.period(rs, rr)) {
      asup = ntcF(rs) + cfg.offAsup;
      aret = ntcF(rr) + cfg.offAret;
    } else {
      asup = aret = NAN;
    }
  }
}

// --- the SCB --------------------------------------------------------------------------------------

void onFrame(uint32_t now) {
  lastFrameMs = now;
  haveFrame = true;
  if (parser.lastLen == 51) sawLongFrame = true;
  SCRATCH_STALLS = 0;
  if (parser.status.y2 && !y2Active) y2StartMs = now;
  if (!parser.status.y2 && y2Active) y2TotalMs += now - y2StartMs;
  y2Active = parser.status.y2;
}

void serviceUsb(uint32_t now) {
  if (mountEvent) { mountEvent = false; Log.println("USB device mounted"); }
  if (umountEvent) { umountEvent = false; Log.println("USB device removed"); }
  if (!SerialHost.mounted()) return;
  uint8_t chunk[128];
  int avail = SerialHost.available();
  if (avail <= 0) return;
  int got = SerialHost.read(chunk, avail < (int)sizeof(chunk) ? avail : (int)sizeof(chunk));
  if (got > 0 && parser.feed(chunk, got) > 0) {
    onFrame(now);
    job.onFrame(now, parser);
  }
}

// A mounted device that sends no frame is most often the USB board left at the 115200 baud TinyUSB sets on
// enumeration, when the 4800 request from the mount callback was dropped: the bytes arrive and none parse. Core 1
// sends the line coding again every SILENCE_MS while the silence lasts. Only a silence that outlasts STALL_REBOOT_MS
// restarts the unit, once per power-up, so a dead line never takes the page and the sensors down with it.
void watchSilence(uint32_t now) {
  static uint32_t lastRecode = 0;
  if (!SerialHost.mounted()) return;
  // serveClient() reads frames while a slow client talks, so lastFrameMs can be later than this loop's now
  int32_t  since = (int32_t)(now - lastFrameMs);
  uint32_t quiet = haveFrame ? (since > 0 ? (uint32_t)since : 0) : now;
  if (quiet < (haveFrame ? SILENCE_MS : FIRST_FRAME_MS)) return;
  if (now - lastRecode >= SILENCE_MS) {
    lastRecode = now;
    recodeUsb = true;
    Log.printf("no status frame for %lu s: sending 4800 baud again\n", (unsigned long)(quiet / 1000));
  }
  if (quiet > STALL_REBOOT_MS && SCRATCH_STALLS == 0) rebootNow(haveFrame ? RB_SCB_SILENT : RB_SCB_NONE, true);
}

// Each LED is lit at the saved brightness. A pin is written only when its level changes, since this runs every loop.
void showLeds(uint32_t now) {
  static const uint8_t PINS[5] = {PIN_Y1, PIN_Y2, PIN_W1, PIN_W2, PIN_FAN};
  static int shown[5] = {-1, -1, -1, -1, -1};
  bool fresh = haveFrame && now - lastFrameMs < LED_STALE_MS;
  const ScbStatus &s = parser.status;
  bool on[5] = {fresh && s.y1, fresh && s.y2, fresh && s.w1, fresh && s.w2,
                fresh ? (s.hasAirflow && s.actualRpm > 0) : (bool)((now / 1000) & 1)};
  int level = (int)unit::ledLevel(cfg.ledPct);
  for (int i = 0; i < 5; i++) {
    int want = on[i] ? level : 0;
    if (want == shown[i]) continue;
    shown[i] = want;
    analogWrite(PINS[i], want);
  }
}

// --- HTTP -----------------------------------------------------------------------------------------

size_t addF(char *b, size_t n, size_t len, const char *key, float v) {
  if (!isfinite(v) || n >= len) return n;
  return n + snprintf(b + n, len - n, "%s\"%s\":%.2f", n > 1 ? "," : "", key, v);
}
size_t addU(char *b, size_t n, size_t len, const char *key, unsigned long v) {
  if (n >= len) return n;
  return n + snprintf(b + n, len - n, "%s\"%s\":%lu", n > 1 ? "," : "", key, v);
}

void buildLine(char *b, size_t len, uint32_t now) {
  size_t n = snprintf(b, len, "{");
  n = addF(b, n, len, "wsup", wsup);
  n = addF(b, n, len, "wret", wret);
  n = addF(b, n, len, "aret", aret);
  n = addF(b, n, len, "asup", asup);
  for (const unit::ExtraProbe &e : cfg.extras) {
    if (!e.used()) continue;
    char k[16];
    mqttha::extraKey(e.key, k, sizeof(k));
    n = addF(b, n, len, k, romF(e.rom) + e.off);
  }
  if (haveFrame && now - lastFrameMs < SCB_REPORT_MS) {
    const ScbStatus &s = parser.status;
    n = addU(b, n, len, "g", s.g);
    n = addU(b, n, len, "y1", s.y1);
    n = addU(b, n, len, "y2", s.y2);
    n = addU(b, n, len, "w1", s.w1);
    n = addU(b, n, len, "w2", s.w2);
    n = addU(b, n, len, "e", s.e);
    if (s.hasAirflow) {
      static const char *STORED[6] = {"cfm_g", "cfm_y1", "cfm_y2", "cfm_w1", "cfm_w2", "cfm_e"};
      n = addU(b, n, len, "cfm", s.actualCfm);
      n = addU(b, n, len, "rpm", s.actualRpm);
      for (int k = 0; k < 6; k++) n = addU(b, n, len, STORED[k], s.stored[k]);
    }
    n = addU(b, n, len, "flags", s.flags);
    if (s.model) n = addU(b, n, len, "model", s.model);
    n = addF(b, n, len, "scb_age", (now - lastFrameMs) / 1000.0f);
  }
  n = addU(b, n, len, "y2_s", (y2TotalMs + (y2Active ? now - y2StartMs : 0)) / 1000);
  n = addU(b, n, len, "cal", cfg.calibrated() ? 1 : 0);
  if (n < len && WiFi.status() == WL_CONNECTED) n += snprintf(b + n, len - n, ",\"rssi\":%ld", (long)WiFi.RSSI());
  n = addU(b, n, len, "uptime_ms", now);
  n = addU(b, n, len, "reboots", SCRATCH_TOTAL);
  if (n < len) n += snprintf(b + n, len - n, ",\"last_boot\":\"%s\"", REBOOT_TEXT[lastBoot]);
  if (n < len) snprintf(b + n, len - n, "}");
}

void settingsJson(char *b, size_t len, uint32_t now) {
  size_t n = snprintf(b, len, "{\"job\":\"%s\",\"result\":\"%s\",\"backup\":%d,\"model\":%u", job.busy() ? "working" : "idle", job.result,
                      backupSaved ? 1 : 0, haveFrame ? parser.status.model : 0);
  if (job.haveSettings && n < len) {
    const ScbSettings &s = job.settings;
    n += snprintf(b + n, len - n, ",\"age_s\":%lu,\"cfm_max\":%u,\"rpm_min\":%u,\"rpm_max\":%u,\"cfm\":{", (unsigned long)((now - job.settingsMs) / 1000),
                  job.cfmMax, job.rpmMin, scb::RPM_MAX);
    for (int k = 0; k < 6 && n < len; k++) n += snprintf(b + n, len - n, "%s\"%s\":%u", k ? "," : "", scb::MODE_KEYS[k], s.cfm[k]);
    if (n < len) n += snprintf(b + n, len - n, "},\"rpm\":{");
    for (int k = 0; k < 6 && n < len; k++) n += snprintf(b + n, len - n, "%s\"%s\":%u", k ? "," : "", scb::MODE_KEYS[k], s.rpm[k]);
    if (n < len) n += snprintf(b + n, len - n,
      "},\"air\":{\"percent\":%u,\"blower\":%u,\"sqft\":%u,\"occupants\":%u,\"runmin\":%u,\"interval\":%u,\"bedrooms\":%u,"
      "\"eac\":\"%s\",\"mode\":\"%s\"},\"auto\":{\"style\":\"%s\"},\"damper\":\"%s\"", s.percent, s.blower, s.sqft, s.occupants, s.runmin,
      s.interval, s.bedrooms, s.eac ? "on" : "off", s.autoMode ? "auto" : "fixed", s.energySaver ? "energysaver" : "maxcomfort",
      s.powerOpen ? "poweropen" : "powerclose");
  }
  if (n < len) snprintf(b + n, len - n, "}");
}

// --- this unit's files ----------------------------------------------------------------------------

bool saveUnit() {
  if (!fsOk) return false;
  static char b[1800];
  size_t n = unit::saveConfig(cfg, b, sizeof(b));
  if (n >= sizeof(b)) return false;
  File f = LittleFS.open("/unit.tmp", "w");
  if (!f) return false;
  bool ok = f.write((const uint8_t *)b, n) == n;
  f.close();
  if (!ok) return false;
  LittleFS.remove(CONFIG_FILE);
  return LittleFS.rename("/unit.tmp", CONFIG_FILE);
}

void loadUnit() {
  if (!fsOk) return;
  File f = LittleFS.open(CONFIG_FILE, "r");
  if (!f) return;
  static char b[1800];
  size_t n = f.read((uint8_t *)b, sizeof(b) - 1);
  f.close();
  b[n] = 0;
  if (!unit::loadConfig(b, cfg)) Log.println("saved configuration unreadable; starting clean");
}

void randomHex(char *out, size_t bytes) {
  uint8_t r[32];
  for (size_t i = 0; i < bytes && i < sizeof(r); i += 4) {
    uint32_t v = rp2040.hwrand32();
    memcpy(r + i, &v, min((size_t)4, bytes - i));
  }
  unit::toHex(r, bytes, out);
}

// Set on this unit's own page. The other units are offered it within seconds (serviceGroup).
void setAdminPassword(const char *pw) {
  if (cfg.hasAdmin()) strcpy(cfg.prev, cfg.hash);
  cfg.solo = false;
  randomHex(cfg.salt, unit::SALT_HEX / 2);
  unit::hashPassword(pw, cfg.salt, cfg.hash);
  snprintf(joinPw, sizeof(joinPw), "%s", pw);      // held until serviceJoin has asked the other units, then wiped
  groupAt = 0;
  groupNext = millis() + GROUP_SOON_MS;
}

void useSavedProbes() {
  if (!romIsZero(cfg.romSup) && !romIsZero(cfg.romRet)) {
    memcpy(romWsup, cfg.romSup, 8);
    memcpy(romWret, cfg.romRet, 8);
  }
  romsByIndex = romIsZero(romWsup) || romIsZero(romWret);
}

// --- getting onto a network -----------------------------------------------------------------------

bool joinWifi(const char *ssid, const char *pass) {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(hostLabel);
  WiFi.begin(ssid, pass);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < WIFI_JOIN_MS) delay(100);
  bool ok = WiFi.status() == WL_CONNECTED;
  if (!ok) snprintf(joinNote, sizeof(joinNote), "status %d, link %d, %lu ms", (int)WiFi.status(), cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA),
                    (unsigned long)(millis() - t0));
  Log.printf("join %s: %s, %s, RSSI %d dBm, %lu ms\n", ssid, ok ? "ok" : "failed", WiFi.localIP().toString().c_str(), WiFi.RSSI(),
             (unsigned long)(millis() - t0));
  return ok;
}

void scanNetworks() {
  nNetworks = 0;
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    const char *ssid = WiFi.SSID(i);
    if (!ssid || !*ssid || strlen(ssid) > 32) continue;
    int8_t rssi = (int8_t)WiFi.RSSI(i);
    int at = -1;
    for (int k = 0; k < nNetworks; k++) if (!strcmp(networks[k].ssid, ssid)) at = k;
    if (at >= 0) {                                 // the same network from another access point
      if (rssi > networks[at].rssi) networks[at].rssi = rssi;
      continue;
    }
    if (nNetworks == MAX_NETWORKS) {               // keep the strongest
      int weakest = 0;
      for (int k = 1; k < nNetworks; k++) if (networks[k].rssi < networks[weakest].rssi) weakest = k;
      if (rssi <= networks[weakest].rssi) continue;
      at = weakest;
    } else {
      at = nNetworks++;
    }
    strcpy(networks[at].ssid, ssid);
    networks[at].rssi = rssi;
    networks[at].open = WiFi.encryptionType(i) == ENC_TYPE_NONE;
  }
  WiFi.scanDelete();
}

// The saved WiFi did not join. Keeps the first failure of a run on file, with what the scan saw of that network.
void noteJoinFailure() {
  int seen = -1;
  for (int k = 0; k < nNetworks; k++) if (!strcmp(networks[k].ssid, cfg.ssid)) seen = k;
  char line[sizeof(joinFail)];
  if (seen >= 0) snprintf(line, sizeof(line), "%s; %.32s seen at %d dBm; boot %s", joinNote, cfg.ssid, networks[seen].rssi, REBOOT_TEXT[lastBoot]);
  else snprintf(line, sizeof(line), "%s; %.32s not seen among %d networks; boot %s", joinNote, cfg.ssid, nNetworks, REBOOT_TEXT[lastBoot]);
  Log.printf("saved WiFi did not join: %s\n", line);
  if (!fsOk || (SCRATCH_BOOT & BOOT_RETRIES)) return;
  strcpy(joinFail, line);
  File f = LittleFS.open(JOIN_FILE, "w");
  if (f) {
    f.print(line);
    f.close();
  }
}

void startSetupNetwork(Mode m) {
  mode = m;
  scanNetworks();                                  // before the AP: the radio cannot do both reliably
  if (m == M_FALLBACK) noteJoinFailure();
  WiFi.end();
  snprintf(apSsid, sizeof(apSsid), "AirMaster-%s", identity.unitId);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 42, 1), IPAddress(192, 168, 42, 1), IPAddress(255, 255, 255, 0));
  WiFi.beginAP(apSsid, identity.setupPass);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", IPAddress(192, 168, 42, 1));  // every name resolves here, which raises the phone's setup sheet
  server.begin();
  apIdleSince = millis();
  Log.printf("setup network %s up, %d networks seen, mode %s\n", apSsid, nNetworks, MODE_NAMES[mode]);
}

// Counts power-ups that lasted under BOOT_WINDOW_MS. A watchdog or software reboot does not count.
bool countPowerUp() {
  if (!fsOk) return false;
  int boots = 0;
  File f = LittleFS.open(BOOTS_FILE, "r");
  if (f) {
    boots = f.read();
    f.close();
    if (boots < 0) boots = 0;
  }
  boots++;
  if (boots >= RECOVERY_BOOTS) {
    LittleFS.remove(BOOTS_FILE);
    return true;
  }
  f = LittleFS.open(BOOTS_FILE, "w");
  if (f) {
    f.write((uint8_t)boots);
    f.close();
  }
  return false;
}

void startNetwork(bool powerOn) {
  fsOk = LittleFS.begin();
  if (!fsOk) Log.println("filesystem failed; nothing can be saved");
  identity = unit::parseIdentity(&_EEPROM_start);
  loadUnit();
  backupSaved = fsOk && LittleFS.exists(BACKUP_FILE);
  if (fsOk && LittleFS.exists(JOIN_FILE)) {
    File f = LittleFS.open(JOIN_FILE, "r");
    if (f) {
      joinFail[f.readBytes(joinFail, sizeof(joinFail) - 1)] = 0;
      f.close();
    }
  }
  saved3036 = fsOk && LittleFS.exists(MODEL_FILE);
  if (saved3036) parser.recall3036();          // the short frames cannot tell a 3036 from a 3642
#ifndef HOSTNAME
#define HOSTNAME ""
#endif
  unit::hostName(cfg.name[0] ? cfg.name : HOSTNAME, identity.valid ? identity.unitId : "bench", hostLabel, sizeof(hostLabel));

  bool recovery = powerOn && countPowerUp();
  if (!powerOn) bootsCleared = true;
  if (recovery && identity.valid) {
    startSetupNetwork(M_RECOVERY);
    return;
  }

  // A new WiFi from the setup page is proved here, and only then saved.
  unit::UnitConfig trial = cfg;
  bool trying = false;
  if (fsOk && LittleFS.exists(TRY_FILE)) {
    File f = LittleFS.open(TRY_FILE, "r");
    static char b[320];                            // every byte of both fields as %XX
    size_t n = f ? f.read((uint8_t *)b, sizeof(b) - 1) : 0;
    if (f) f.close();
    b[n] = 0;
    LittleFS.remove(TRY_FILE);
    trying = unit::formGet(b, "ssid", trial.ssid, sizeof(trial.ssid)) && unit::formGet(b, "pass", trial.pass, sizeof(trial.pass)) && trial.ssid[0];
  }
  if (trying) {
    if (joinWifi(trial.ssid, trial.pass)) {
      strcpy(cfg.ssid, trial.ssid);
      strcpy(cfg.pass, trial.pass);
      saveUnit();
    } else {
      snprintf(lastError, sizeof(lastError), "Could not join %.32s. Check the password.", trial.ssid);
      WiFi.disconnect();
    }
  }
  if (WiFi.status() != WL_CONNECTED && cfg.hasWifi()) joinWifi(cfg.ssid, cfg.pass);
#ifdef SECRET_SSID
  if (WiFi.status() != WL_CONNECTED && !cfg.hasWifi()) joinWifi(SECRET_SSID, SECRET_PASS);
#endif
#ifdef SET_TOKEN
  if (!cfg.hasAdmin() && strlen(SET_TOKEN) >= 8) setAdminPassword(SET_TOKEN);
#endif

  if (WiFi.status() == WL_CONNECTED) {
    mode = M_NORMAL;
    groupNext = millis() + ELECT_SETTLE_MS + ELECT_EVERY_MS;   // once the other units have been heard
    SCRATCH_BOOT &= ~BOOT_RETRIES;
    server.begin();
    if (MDNS.begin(hostLabel)) {
      MDNS.addService("http", "tcp", 80);
      announceUnit();
    }
    Log.printf("boot: %s %s, %s, reboots %lu, stalls %lu, last %s\n", hostLabel, WiFi.localIP().toString().c_str(), identity.valid ? identity.serial : "no identity",
               (unsigned long)SCRATCH_TOTAL, (unsigned long)SCRATCH_STALLS, REBOOT_TEXT[lastBoot]);
  } else if (identity.valid) {
    startSetupNetwork(cfg.hasWifi() ? M_FALLBACK : M_SETUP);
  } else if (cfg.hasWifi()) {
    mode = M_NORMAL;                               // a bench board: keep retrying through the reboot below
    server.begin();
  } else {
    mode = M_NO_ID;
    Log.println("no factory identity and no WiFi: run AirMaster/factory on this board");
  }
}

// --- other units ----------------------------------------------------------------------------------------------------

void announceUnit() {
  amService = MDNS.addService(nullptr, "airmaster", "tcp", 80);
  if (amService) {
    char name[40];
    unit::announceText(cfg.name, name, sizeof(name));
    MDNS.addServiceTxt(amService, "serial", identity.serial);
    MDNS.addServiceTxt(amService, "name", name);
    MDNS.addServiceTxt(amService, "host", hostLabel);
    MDNS.addServiceTxt(amService, "fw", FW_VERSION);            // so a reader can refuse a unit too old for it, unasked
    MDNS.addServiceTxt(amService, "api", (uint8_t)API_VERSION);
  }
  // another unit already answers on the name this one probed for
  MDNS.setHostProbeResultCallback([](const char *, bool ok) { if (!ok && leading) leadRefused = true; });
  amQuery = MDNS.installServiceQuery("airmaster", "tcp",
                                     [](const MDNSResponder::MDNSServiceInfo &, MDNSResponder::AnswerType, bool) {});
  announcedAt = millis();
}

// The units heard now. A unit's service records last 75 minutes but its address 2, so only a unit with an address counts:
// one that lost power drops out within a few minutes.
void collectPeers() {
  nPeers = 0;
  if (!amQuery) return;
  IPAddress me = WiFi.localIP();
  uint32_t n = MDNS.answerCount(amQuery);
  for (uint32_t i = 0; i < n && nPeers < MAX_PEERS; i++) {
    if (!MDNS.hasAnswerIP4Address(amQuery, i) || !MDNS.answerIP4AddressCount(amQuery, i)) continue;
    IPAddress a = MDNS.answerIP4Address(amQuery, i, 0);
    if (a == me) continue;
    unit::Peer p;
    for (int k = 0; k < 4; k++) p.ip[k] = a[k];
    if (MDNS.hasAnswerTxts(amQuery, i)) unit::parseTxt(MDNS.answerTxts(amQuery, i), p);
    if (MDNS.hasAnswerHostDomain(amQuery, i)) unit::firstLabel(MDNS.answerHostDomain(amQuery, i), p.answering, sizeof(p.answering));
    if (identity.serial[0] && !strcmp(p.serial, identity.serial)) continue;
    bool dup = false;
    for (int j = 0; j < nPeers; j++) dup = dup || !memcmp(peers[j].ip, p.ip, 4);
    if (!dup) peers[nPeers++] = p;
  }
}

// Takes airmaster.local while no unit with an earlier serial is heard, and gives it back when one is.
void electLeader(uint32_t now) {
  if (!amQuery || now - lastElection < ELECT_EVERY_MS) return;
  lastElection = now;
  collectPeers();
  if (leadRefused) {
    leadRefused = false;
    if (leading) {
      leading = false;
      MDNS.setHostname(hostLabel);
      Log.println("airmaster.local: another unit answers on it");
    }
    return;
  }
  if (now - announcedAt < ELECT_SETTLE_MS) return;
  bool lead = unit::shouldLead(identity.serial, peers, nPeers);
  if (lead != leading) {
    leading = lead;
    MDNS.setHostname(lead ? unit::LEAD_HOST : hostLabel);
    Log.printf("airmaster.local: %s, %d other units\n", lead ? "taken" : "given back", nPeers);
  }
}

// --- the group password: offered to the other units ---------------------------------------------------------------

// One request to another unit. Returns its HTTP status, 0 when it did not answer; its JSON lands in out.
int peerHttp(const uint8_t ip[4], const char *method, const char *path, const char *form, char *out, size_t outLen) {
  static char buf[512];
  WiFiClient c;
  out[0] = 0;
  rp2040.wdt_reset();
  c.setTimeout(GROUP_HTTP_MS);
  if (!c.connect(IPAddress(ip[0], ip[1], ip[2], ip[3]), 80)) return 0;
  rp2040.wdt_reset();
  c.printf("%s %s HTTP/1.1\r\nHost: %u.%u.%u.%u\r\nX-AirMaster: 1\r\nConnection: close\r\n"
           "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %u\r\n\r\n%s",
           method, path, ip[0], ip[1], ip[2], ip[3], (unsigned)strlen(form), form);
  size_t n = 0;
  uint32_t start = millis();
  while (n < sizeof(buf) - 1 && millis() - start < GROUP_HTTP_MS && (c.connected() || c.available())) {
    serviceUsb(millis());
    if (c.available()) buf[n++] = (char)c.read();
  }
  buf[n] = 0;
  c.stop();
  rp2040.wdt_reset();
  if (strncmp(buf, "HTTP/1.", 7) || n < 12) return 0;
  const char *body = strstr(buf, "\r\n\r\n");
  if (body) snprintf(out, outLen, "%s", body + 4);
  return atoi(buf + 9);
}

// A password was just set on this unit's page. If other units already hold it, this unit takes the salt and hash of the
// largest such group, or of the one with the lowest id among equals, its own fresh one included, and so joins a group in
// place of starting one; units that set the same password at the same moment settle on one. It runs from loop() and
// never inside a request.
void serviceJoin() {
  if (!joinPw[0]) return;
  struct Seen { char id[unit::GROUP_ID_HEX + 1]; char salt[unit::SALT_HEX + 1]; int n; bool tried; };
  static Seen seen[MAX_PEERS];
  int nSeen = 0;
  char mine[unit::GROUP_ID_HEX + 1];
  unit::groupId(cfg, mine);
  for (int i = 0; i < nPeers; i++) {
    char answer[160], id[unit::GROUP_ID_HEX + 1], salt[unit::SALT_HEX + 1];
    if (peerHttp(peers[i].ip, "GET", "/api/group", "", answer, sizeof(answer)) != 200) continue;
    if (!unit::jsonText(answer, "id", id, sizeof(id)) || !unit::jsonText(answer, "salt", salt, sizeof(salt))) continue;
    int at = -1;
    for (int k = 0; k < nSeen; k++) if (!strcmp(seen[k].id, id)) at = k;
    if (at < 0) {
      at = nSeen++;
      strcpy(seen[at].id, id);
      strcpy(seen[at].salt, salt);
      seen[at].n = 0;
      seen[at].tried = false;
    }
    seen[at].n++;
  }
  for (;;) {                                       // best first: the most units, then the lowest id
    int best = -1;
    for (int k = 0; k < nSeen; k++)
      if (!seen[k].tried && (best < 0 || unit::groupBetter(seen[k].n, seen[k].id, seen[best].n, seen[best].id))) best = k;
    if (best < 0 || !unit::groupBetter(seen[best].n, seen[best].id, 1, mine)) break;   // this unit's own is as good
    seen[best].tried = true;
    char hash[unit::HASH_HEX + 1];
    rp2040.wdt_reset();
    bool same = unit::groupSamePassword(joinPw, seen[best].salt, seen[best].id, hash);
    rp2040.wdt_reset();
    if (!same) continue;
    unit::UnitConfig before = cfg;
    strcpy(cfg.salt, seen[best].salt);
    strcpy(cfg.hash, hash);
    if (saveUnit()) Log.printf("password matches group %s of %d: joined it\n", seen[best].id, seen[best].n);
    else cfg = before;
    break;
  }
  memset(joinPw, 0, sizeof(joinPw));
}

// Asks one other unit a pass which password it holds, and offers this unit's where the rules allow (UnitCore.h).
// A round covers every unit heard; rounds are GROUP_EVERY_MS apart, and one starts soon after a change here.
void serviceGroup(uint32_t now) {
  if (joinPw[0]) { serviceJoin(); return; }        // before any offer: the password set here may be another group's
  if (!cfg.hasAdmin() || (int32_t)(now - groupNext) < 0) return;
  if (groupAt >= nPeers) {
    groupAt = 0;
    groupNext = now + GROUP_EVERY_MS;
    return;
  }
  const unit::Peer p = peers[groupAt++];
  groupNext = now + GROUP_STEP_MS;
  char answer[160], id[unit::GROUP_ID_HEX + 1] = "";
  if (peerHttp(p.ip, "GET", "/api/group", "", answer, sizeof(answer)) != 200) return;   // off, or firmware before 1.2.6
  if (!unit::jsonText(answer, "id", id, sizeof(id))) return;
  unit::GroupOffer offer = unit::groupOffer(cfg, id);
  if (offer == unit::GO_NOTHING) return;
  char form[unit::SALT_HEX + 2 * unit::HASH_HEX + 24], proof[unit::HASH_HEX + 1] = "";
  if (offer == unit::GO_PROVE) unit::groupProof(cfg.prev, cfg.salt, cfg.hash, proof);
  snprintf(form, sizeof(form), "salt=%s&hash=%s&proof=%s", cfg.salt, cfg.hash, proof);
  int code = peerHttp(p.ip, "POST", "/api/group", form, answer, sizeof(answer));
  Log.printf("group password offered to %s: %d\n", p.serial[0] ? p.serial : "a unit", code);
}

void serviceNetwork(uint32_t now) {
  if (rebootAt && (int32_t)(now - rebootAt) >= 0) rebootNow(RB_REQUESTED, false);
  if (!bootsCleared && now > BOOT_WINDOW_MS) {     // a power-up that lasted: the count starts again
    bootsCleared = true;
    if (fsOk) LittleFS.remove(BOOTS_FILE);
  }
  if (sawLongFrame) {                              // only a 51-byte frame names a 3036, so its answer is kept on file
    sawLongFrame = false;
    bool is = parser.status.model == 3036;
    if (is != saved3036 && fsOk) {
      if (is) {
        File f = LittleFS.open(MODEL_FILE, "w");
        if (f) { f.write((uint8_t)1); f.close(); saved3036 = true; }
      } else {
        LittleFS.remove(MODEL_FILE);
        saved3036 = false;
      }
    }
  }
  if (job.haveSettings && !backupSaved && fsOk) {  // the first time the unit sees them, before any change of its own
    static char form[420];
    size_t n = scb::settingsForm(job.settings, form, sizeof(form));
    File f = n < sizeof(form) ? LittleFS.open(BACKUP_FILE, "w") : File();
    if (f) {
      f.write((const uint8_t *)form, n);
      f.close();
      backupSaved = true;
      Log.println("original settings saved");
    }
  }
  switch (mode) {
    case M_NORMAL:
      MDNS.update();
      electLeader(now);
      if (WiFi.status() == WL_CONNECTED) {
        wifiDown = false;
        serviceGroup(now);
      } else if (!wifiDown) {
        wifiDown = true;
        wifiLostAt = now;
      } else if (now - wifiLostAt > WIFI_LOST_MS) {
        rebootNow(RB_WIFI, false);
      }
      break;
    case M_SETUP:
      dns.processNextRequest();
      break;
    case M_FALLBACK:
    case M_RECOVERY: {
      dns.processNextRequest();
      uint32_t retries = (SCRATCH_BOOT & BOOT_RETRIES) >> 16, idle = AP_IDLE_MS;
      if (mode == M_FALLBACK && retries < sizeof(FALLBACK_IDLE_MS) / sizeof(FALLBACK_IDLE_MS[0])) idle = FALLBACK_IDLE_MS[retries];
      if (WiFi.softAPgetStationNum() > 0) apIdleSince = now;
      else if (now - apIdleSince > idle) rebootNow(RB_AP_IDLE, false);
      break;
    }
    case M_NO_ID:
      break;
  }
}

// --- MQTT, for Home Assistant -------------------------------------------------------------------------
//
// Runs only on the home network. All of it is on core 0 in the main loop. A connection attempt can hold the loop for a few
// seconds when the broker is down, so attempts back off to one every 5 minutes.

WiFiClient       mqttNet;
MqttLite<WiFiClient> mqtt(mqttNet);
enum MqttPhase { MQ_IDLE, MQ_WAIT_ACK, MQ_DISCOVERY, MQ_RUN };
MqttPhase mqPhase = MQ_IDLE;
char     mqttStatus[64] = "off";
char     mqId[9] = "";
uint32_t mqNextTry = 0, mqBackoff = MQTT_RETRY_MIN_MS, mqLastState = 0, mqAckSince = 0, mqLastWrite = 0;
size_t   mqDiscovery = 0;
char     mqGone[unit::MAX_EXTRAS][unit::EXTRA_KEY_MAX + 1] = {};   // extra probes the owner unnamed, to remove from Home Assistant
int      mqWrites = 0;
bool     mqWroteOnce = false;

mqttha::Unit mqUnit() {
  return mqttha::Unit{mqId, cfg.name, identity.serial, FW_VERSION, hostLabel};
}

void mqttStop(const char *why) {
  if (mqttNet.connected()) mqttNet.stop();
  mqPhase = MQ_IDLE;
  snprintf(mqttStatus, sizeof(mqttStatus), "%s", why);
}

void mqttRestart() {
  mqttStop(cfg.mqttHost[0] ? "connecting" : "off");
  mqNextTry = millis();
  mqBackoff = MQTT_RETRY_MIN_MS;
}

void mqttAnswer(const char *text) {
  char t[48];
  mqttha::Unit u = mqUnit();
  mqttha::baseTopic(u, "write_result", t, sizeof(t));
  mqtt.publish(t, text, false, millis());
  Log.printf("mqtt write: %s\n", text);
}

void mqttMessage(const char *topic, const char *payload, bool retained) {
  if (!strcmp(topic, "homeassistant/status")) {   // Home Assistant restarted and wants the discovery messages again
    if (!strcmp(payload, "online") && mqPhase == MQ_RUN) {
      mqDiscovery = 0;
      mqPhase = MQ_DISCOVERY;
    }
    return;
  }
  char key[ScbSetJob::KEY_LEN];
  mqttha::Unit u = mqUnit();
  if (!mqttha::commandKey(u, topic, key, sizeof(key))) return;
  uint32_t now = millis();
  // A retained command would replay on every reconnect, so it is never obeyed.
  if (retained) { mqttAnswer("refused: retained command"); return; }
  if (!cfg.mqttWrites) { mqttAnswer("refused: changes from Home Assistant are off"); return; }
  if (!backupSaved) {
    mqttAnswer("refused: the original settings are not saved yet; reading them, try again");
    if (!job.busy()) {
      job.clear();
      job.begin(now, SerialHost.mounted() && haveFrame && now - lastFrameMs < SCB_REPORT_MS);
    }
    return;
  }
  if (job.busy()) { mqttAnswer("refused: a job is running"); return; }
  if (mqWrites >= MQTT_WRITES_MAX) { mqttAnswer("refused: the limit of changes since power-up is reached"); return; }
  if (mqWroteOnce && now - mqLastWrite < MQTT_WRITE_GAP_MS) { mqttAnswer("refused: one change per 10 minutes"); return; }
  job.clear();
  if (!job.add(key, payload)) { mqttAnswer("refused: not a valid airflow"); return; }
  if (!job.begin(now, SerialHost.mounted() && haveFrame && now - lastFrameMs < SCB_REPORT_MS)) { mqttAnswer(job.result); return; }
  mqWroteOnce = true;
  mqLastWrite = now;
  mqWrites++;
  mqttAnswer("sent to the control board");
}

void serviceMqtt(uint32_t now) {
  if (mode != M_NORMAL || !cfg.mqttHost[0] || WiFi.status() != WL_CONNECTED) {
    if (mqPhase != MQ_IDLE) mqttStop(cfg.mqttHost[0] ? "waiting for WiFi" : "off");
    return;
  }
  if (mqPhase == MQ_IDLE) {
    if ((int32_t)(now - mqNextTry) < 0) return;
    rp2040.wdt_reset();
    snprintf(mqttStatus, sizeof(mqttStatus), "connecting");
    IPAddress ip;
    mqNextTry = now + mqBackoff;
    mqBackoff = min(mqBackoff * 2, MQTT_RETRY_MAX_MS);
    if (!ip.fromString(cfg.mqttHost) && !WiFi.hostByName(cfg.mqttHost, ip, MQTT_CONNECT_MS)) {
      snprintf(mqttStatus, sizeof(mqttStatus), "cannot find the broker's name");
      return;
    }
    rp2040.wdt_reset();
    mqttNet.setTimeout(MQTT_CONNECT_MS);
    if (!mqttNet.connect(ip, cfg.mqttPort)) {
      snprintf(mqttStatus, sizeof(mqttStatus), "broker not answering");
      return;
    }
    rp2040.wdt_reset();
    if (!mqId[0]) {
      strncpy(mqId, identity.valid ? identity.unitId : "bench", sizeof(mqId) - 1);
      for (char *p = mqId; *p; p++) *p = (char)tolower((unsigned char)*p);
    }
    char client[32], will[48];
    snprintf(client, sizeof(client), "airmaster-%s", mqId);
    mqttha::Unit u = mqUnit();
    mqttha::baseTopic(u, "status", will, sizeof(will));
    mqtt.connect(client, cfg.mqttUser, cfg.mqttPass, will, "offline", now);
    mqAckSince = now;
    mqPhase = MQ_WAIT_ACK;
    return;
  }
  if (!mqttNet.connected()) {
    mqttStop("connection lost, retrying");
    return;
  }
  if (!mqtt.poll(now, mqttMessage)) {
    if (mqtt.refused == 4 || mqtt.refused == 5) mqttStop("the broker refused the user name or password");
    else if (mqtt.refused) mqttStop("the broker refused the connection");
    else mqttStop("broker went quiet, retrying");
    return;
  }
  mqttha::Unit u = mqUnit();
  static char topic[100], payload[900];
  switch (mqPhase) {
    case MQ_WAIT_ACK:
      if (mqtt.ready) {
        mqttha::baseTopic(u, "status", topic, sizeof(topic));
        mqtt.publish(topic, "online", true, now);
        mqttha::baseTopic(u, "set/#", topic, sizeof(topic));
        mqtt.subscribe(topic, now);
        mqtt.subscribe("homeassistant/status", now);
        mqDiscovery = 0;
        mqBackoff = MQTT_RETRY_MIN_MS;
        mqPhase = MQ_DISCOVERY;
      } else if (now - mqAckSince > MQTT_CONNECT_MS) {
        mqttStop("the broker did not answer as MQTT");
      }
      break;
    case MQ_DISCOVERY: {                              // one message a pass, so the USB link keeps being read
      bool removed = false;
      for (auto &g : mqGone) {
        if (!g[0]) continue;
        mqttha::extraGone(u, g, topic, sizeof(topic), payload);
        mqtt.publish(topic, payload, true, now);
        g[0] = 0;
        removed = true;
        break;
      }
      if (removed) break;
      if (mqttha::discovery(mqDiscovery, u, cfg.mqttWrites, 200, job.cfmMax ? job.cfmMax : 750, topic, sizeof(topic), payload, sizeof(payload), cfg.extras)) {
        mqtt.publish(topic, payload, true, now);
        mqDiscovery++;
      } else {
        mqLastState = now - MQTT_STATE_MS;
        snprintf(mqttStatus, sizeof(mqttStatus), "connected");
        mqPhase = MQ_RUN;
      }
      break;
    }
    case MQ_RUN:
      if (now - mqLastState >= MQTT_STATE_MS) {
        mqLastState = now;
        static char line[900];
        buildLine(line, sizeof(line), now);
        mqttha::baseTopic(u, "state", topic, sizeof(topic));
        mqtt.publish(topic, line, false, now);
      }
      break;
    default:
      break;
  }
}

// --- login ----------------------------------------------------------------------------------------

// The login cookie is derived from the saved password, so it survives a restart and a firmware update, and stops
// working for every browser when the password changes or recovery puts the label's back. The browser keeps it 30 days.
const char *sessionToken() {
  static char tok[33];
  uint8_t d[32];
  unit::Sha256 h;
  h.add("airmaster-session|", 18);
  const char *secret = cfg.hasAdmin() ? cfg.hash : identity.setupPass;
  h.add(secret, strlen(secret));
  h.add(identity.serial, strlen(identity.serial));
  h.finish(d);
  unit::toHex(d, 16, tok);
  return tok;
}

bool loggedIn(const HttpRequest &r, uint32_t now) {
  (void)now;
  if (!r.session[0] || (!cfg.hasAdmin() && !identity.valid)) return false;
  return unit::sameText(r.session, sessionToken());
}

const char *SESSION_COOKIE = "Set-Cookie: s=%s; Path=/; Max-Age=2592000; HttpOnly; SameSite=Strict\r\n";
bool adminChanged = false;                       // postUnit changed the password: hand the page its new cookie

// --- answers --------------------------------------------------------------------------------------

const char *statusText(int code) {
  switch (code) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 302: return "Found";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 409: return "Conflict";
    case 413: return "Too Large";
    case 429: return "Too Many Requests";
    default:  return "Error";
  }
}

void respond(WiFiClient &c, int code, const char *body, const char *extraHeader = "") {
  c.printf("HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nConnection: close\r\n%s\r\n", code, statusText(code), extraHeader);
  c.println(body);
}

// A compiled-in file, sent in pieces so the watchdog and the SCB's USB port are served through a slow client.
void serveBlob(WiFiClient &c, const char *head, const uint8_t *data, size_t len) {
  c.printf("HTTP/1.1 200 OK\r\n%sConnection: close\r\nContent-Length: %u\r\n\r\n", head, (unsigned)len);
  size_t sent = 0;
  uint32_t last = millis();
  while (sent < len && c.connected() && millis() - last < HTTP_TIMEOUT_MS) {
    rp2040.wdt_reset();
    serviceUsb(millis());
    size_t n = len - sent;
    if (n > 1024) n = 1024;
    size_t w = c.write(data + sent, n);
    if (w) {
      sent += w;
      last = millis();
    }
  }
}

void servePage(WiFiClient &c) {
  serveBlob(c, "Content-Type: text/html; charset=utf-8\r\nContent-Encoding: gzip\r\nCache-Control: no-cache\r\n", WEB_PAGE_GZ, WEB_PAGE_GZ_LEN);
}

// The home-screen icons and the web manifest that names them. A phone asks for these when the page is added to its
// home screen: iOS for the apple-touch-icon, Android for the manifest and the sizes it lists.
bool serveAsset(WiFiClient &c, const char *t) {
  static const char PNG[] = "Content-Type: image/png\r\nCache-Control: max-age=86400\r\n";
  if (!strcmp(t, "/apple-touch-icon.png") || !strcmp(t, "/apple-touch-icon-precomposed.png")) serveBlob(c, PNG, WEB_ICON_180, WEB_ICON_180_LEN);
  else if (!strcmp(t, "/icon-192.png") || !strcmp(t, "/favicon.ico")) serveBlob(c, PNG, WEB_ICON_192, WEB_ICON_192_LEN);
  else if (!strcmp(t, "/icon-512.png")) serveBlob(c, PNG, WEB_ICON_512, WEB_ICON_512_LEN);
  else if (!strcmp(t, "/manifest.webmanifest")) serveBlob(c, "Content-Type: application/manifest+json\r\nCache-Control: max-age=86400\r\n", WEB_MANIFEST, WEB_MANIFEST_LEN);
  else return false;
  return true;
}

size_t ap(char *b, size_t n, size_t len, const char *fmt, ...);
size_t apStr(char *b, size_t n, size_t len, const char *key, const char *val);

size_t ap(char *b, size_t n, size_t len, const char *fmt, ...) {
  if (n >= len) return n;
  va_list args;
  va_start(args, fmt);
  int w = vsnprintf(b + n, len - n, fmt, args);
  va_end(args);
  if (w < 0) return n;
  return n + (size_t)w < len ? n + (size_t)w : len - 1;
}

size_t apStr(char *b, size_t n, size_t len, const char *key, const char *val) {
  n = ap(b, n, len, "\"%s\":\"", key);
  n = unit::jsonStr(b, n, len, val);
  return ap(b, n, len, "\",");
}

void unitsJson(char *b, size_t len) {
  size_t n = ap(b, 0, len, "{\"lead\":\"%s\",\"units\":[{", unit::LEAD_HOST);
  n = apStr(b, n, len, "serial", identity.serial);
  n = apStr(b, n, len, "name", cfg.name);
  n = apStr(b, n, len, "host", hostLabel);
  n = apStr(b, n, len, "ip", WiFi.localIP().toString().c_str());
  n = ap(b, n, len, "\"leads\":%d,\"self\":1}", leading ? 1 : 0);
  for (int i = 0; i < nPeers; i++) {
    const unit::Peer &p = peers[i];
    char ip[16];
    snprintf(ip, sizeof(ip), "%u.%u.%u.%u", p.ip[0], p.ip[1], p.ip[2], p.ip[3]);
    n = ap(b, n, len, ",{");
    n = apStr(b, n, len, "serial", p.serial);
    n = apStr(b, n, len, "name", p.name);
    n = apStr(b, n, len, "host", p.host);
    n = apStr(b, n, len, "ip", ip);
    n = ap(b, n, len, "\"leads\":%d,\"self\":0}", strcmp(p.answering, unit::LEAD_HOST) ? 0 : 1);
  }
  ap(b, n, len, "]}");
}

void infoJson(char *b, size_t len, const HttpRequest &r, uint32_t now) {
  size_t n = ap(b, 0, len, "{");
  n = apStr(b, n, len, "mode", MODE_NAMES[mode]);
  n = apStr(b, n, len, "fw", FW_VERSION);
  n = ap(b, n, len, "\"api\":%d,", API_VERSION);
  n = apStr(b, n, len, "serial", identity.serial);
  n = apStr(b, n, len, "name", cfg.name);
  n = apStr(b, n, len, "host", hostLabel);
  n = apStr(b, n, len, "ap", apSsid);
  n = apStr(b, n, len, "ssid", WiFi.status() == WL_CONNECTED ? WiFi.SSID().c_str() : "");
  n = apStr(b, n, len, "ip", WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "");
  n = apStr(b, n, len, "error", lastError);
  n = apStr(b, n, len, "last_boot", REBOOT_TEXT[lastBoot]);
  n = apStr(b, n, len, "join_fail", joinFail);
  char group[unit::GROUP_ID_HEX + 1];
  unit::groupId(cfg, group);
  n = apStr(b, n, len, "group", group);
  n = ap(b, n, len, "\"reboots\":%lu,\"model\":%u,", (unsigned long)SCRATCH_TOTAL,
         haveFrame && millis() - lastFrameMs < SCB_REPORT_MS ? parser.status.model : 0);
  n = ap(b, n, len, "\"admin\":%d,\"wifi\":%d,\"logged_in\":%d,\"cal\":%d,\"by_order\":%d,\"backup\":%d,", cfg.hasAdmin() ? 1 : 0, cfg.hasWifi() ? 1 : 0,
         loggedIn(r, now) ? 1 : 0, cfg.calibrated() ? 1 : 0, romsByIndex ? 1 : 0, backupSaved ? 1 : 0);
  n = ap(b, n, len, "\"extras_max\":%d,", unit::MAX_EXTRAS);
  n = apStr(b, n, len, "mqtt_host", cfg.mqttHost);
  n = apStr(b, n, len, "mqtt_user", cfg.mqttUser);
  n = apStr(b, n, len, "mqtt_state", mqttStatus);
  n = ap(b, n, len, "\"mqtt_port\":%u,\"mqtt_pass_set\":%d,\"mqtt_writes\":%d,", cfg.mqttPort, cfg.mqttPass[0] ? 1 : 0, cfg.mqttWrites ? 1 : 0);
  n = ap(b, n, len, "\"led\":%u,", (unsigned)cfg.ledPct);
  n = ap(b, n, len, "\"offsets\":{\"wsup\":%.3f,\"wret\":%.3f,\"asup\":%.3f,\"aret\":%.3f},\"probes\":[", cfg.offWsup, cfg.offWret, cfg.offAsup, cfg.offAret);
  for (int i = 0; i < nFound; i++) {
    char rom[17];
    unit::toHex(found[i], 8, rom);
    const char *role = romsByIndex ? (orderAmbiguous() ? "" : i == 0 ? "sup" : i == 1 ? "ret" : "") : !memcmp(found[i], romWsup, 8) ? "sup" : !memcmp(found[i], romWret, 8) ? "ret" : "";
    n = ap(b, n, len, "%s{\"rom\":\"%s\",\"role\":\"%s\"", i ? "," : "", rom, role);
    if (isfinite(foundF[i])) n = ap(b, n, len, ",\"f\":%.2f", foundF[i]);
    for (const unit::ExtraProbe &e : cfg.extras) {
      if (e.used() && !memcmp(e.rom, found[i], 8)) n = ap(b, n, len, ",\"key\":\"%s\",\"off\":%.3f", e.key, e.off);
    }
    n = ap(b, n, len, "}");
  }
  bool any = nFound > 0;
  for (const unit::ExtraProbe &e : cfg.extras) {       // named and no longer on the bus, so the owner can see and remove it
    bool onBus = false;
    for (int i = 0; i < nFound; i++) if (!memcmp(e.rom, found[i], 8)) onBus = true;
    if (!e.used() || onBus) continue;
    char rom[17];
    unit::toHex(e.rom, 8, rom);
    n = ap(b, n, len, "%s{\"rom\":\"%s\",\"role\":\"\",\"key\":\"%s\",\"off\":%.3f,\"gone\":1}", any ? "," : "", rom, e.key, e.off);
    any = true;
  }
  n = ap(b, n, len, "],\"networks\":[");
  if (mode != M_NORMAL) {
    for (int i = 0; i < nNetworks; i++) {
      n = ap(b, n, len, "%s{\"ssid\":\"", i ? "," : "");
      n = unit::jsonStr(b, n, len, networks[i].ssid);
      n = ap(b, n, len, "\",\"rssi\":%d,\"open\":%d}", networks[i].rssi, networks[i].open ? 1 : 0);
    }
  }
  ap(b, n, len, "]}");
}

int jobError(char *body, size_t len, int code, const char *msg) {
  snprintf(body, len, "{\"error\":\"%s\"}", msg);
  return code;
}

// Starts a read (form null) or a change. The form is decoded in place.
int startJob(char *form, char *body, size_t len, uint32_t now) {
  if (job.busy()) return jobError(body, len, 409, "a job is running");
  job.clear();
  if (form) {
    size_t added = 0;
    for (char *p = form, *next; p && *p; p = next) {
      next = strchr(p, '&');
      if (next) *next++ = 0;
      char *eq = strchr(p, '=');
      if (!eq) return jobError(body, len, 400, "malformed form");
      *eq = 0;
      unit::urlDecode(p);
      unit::urlDecode(eq + 1);
      if (!job.add(p, eq + 1)) {
        snprintf(body, len, "{\"error\":\"bad setting %s\"}", p);
        return 400;
      }
      added++;
    }
    if (!added) return jobError(body, len, 400, "no settings given");
  }
  if (!job.begin(now, SerialHost.mounted() && haveFrame && now - lastFrameMs < SCB_REPORT_MS)) return jobError(body, len, 503, job.result);
  Log.printf("job started: %s\n", form ? "set" : "read");
  snprintf(body, len, "{\"job\":\"started\"}");
  return 202;
}

bool validPassword(const char *pw) { return strlen(pw) >= 8; }

// Another unit's offer. No login: the rules in UnitCore.h decide, and a refusal costs the sender the login delay.
int postGroup(const char *form, char *body, size_t len, uint32_t now) {
  if (mode != M_NORMAL || !identity.valid) return jobError(body, len, 403, "not now");
  if ((int32_t)(loginBlockedUntil - now) > 0) return jobError(body, len, 429, "Wait a moment and try again.");
  char salt[unit::SALT_HEX + 1] = "", hash[unit::HASH_HEX + 1] = "", proof[unit::HASH_HEX + 1] = "";
  unit::formGet(form, "salt", salt, sizeof(salt));
  unit::formGet(form, "hash", hash, sizeof(hash));
  unit::formGet(form, "proof", proof, sizeof(proof));
  unit::UnitConfig before = cfg;
  unit::GroupTaken taken = unit::groupAccept(cfg, salt, hash, proof);
  if (taken == unit::GT_REFUSED) {
    loginBlockedUntil = millis() + LOGIN_DELAY_MS;
    return jobError(body, len, 403, "refused");
  }
  if (taken == unit::GT_TAKEN) {
    if (!saveUnit()) {
      cfg = before;
      return jobError(body, len, 500, "could not save");
    }
    groupAt = 0;                                   // pass it on to units this one hears and the sender may not
    groupNext = millis() + GROUP_SOON_MS;
    Log.println("group password taken from another unit");
  }
  snprintf(body, len, "{\"ok\":1}");
  return 200;
}

// A WiFi to try on the next boot. startNetwork() saves it for good only once the join works, and keeps the saved one otherwise.
bool saveWifiTrial(const char *ssid, const char *pass) {
  File f = LittleFS.open(TRY_FILE, "w");
  if (!f) return false;
  f.print("ssid=");
  for (const char *p = ssid; *p; p++) f.printf("%%%02X", (unsigned char)*p);
  f.print("&pass=");
  for (const char *p = pass; *p; p++) f.printf("%%%02X", (unsigned char)*p);
  f.close();
  return true;
}

// A new WiFi for a unit already on the network, from a logged-in caller. The unit restarts and tries it; if the join fails it
// returns to the saved WiFi and /api/info gives the reason as error.
int postWifi(const char *form, char *body, size_t len, uint32_t now) {
  if (mode != M_NORMAL) return jobError(body, len, 403, "On the unit's own network, use the setup page.");
  char ssid[33] = "", pass[64] = "";
  if (!unit::formGet(form, "ssid", ssid, sizeof(ssid)) || !ssid[0]) return jobError(body, len, 400, "Choose a WiFi network.");
  unit::formGet(form, "pass", pass, sizeof(pass));
  if (pass[0] && strlen(pass) < 8) return jobError(body, len, 400, "A WiFi password has at least 8 characters.");
  if (!fsOk || !saveWifiTrial(ssid, pass)) return jobError(body, len, 500, "could not save");
  Log.printf("wifi: %.32s to be tried after a restart\n", ssid);
  snprintf(body, len, "{\"ok\":1}");
  rebootAt = now + 1500;
  if (!rebootAt) rebootAt = 1;
  return 200;
}

// The first-setup form, and the same form on recovery or fallback, where a blank field keeps what is saved.
int postSetup(const char *form, char *body, size_t len, uint32_t now) {
  if (mode == M_NORMAL) return jobError(body, len, 403, "setup is only open on the unit's own network");
  char ssid[33] = "", pass[64] = "", name[33] = "", admin[64] = "";
  bool hasSsid = unit::formGet(form, "ssid", ssid, sizeof(ssid)) && ssid[0];
  unit::formGet(form, "pass", pass, sizeof(pass));
  bool hasName = unit::formGet(form, "name", name, sizeof(name));
  bool hasAdmin = unit::formGet(form, "admin", admin, sizeof(admin)) && admin[0];
  if (!hasSsid && !cfg.hasWifi()) return jobError(body, len, 400, "Choose a WiFi network.");
  if (hasAdmin && !validPassword(admin)) return jobError(body, len, 400, "The admin password needs at least 8 characters.");
  if (pass[0] && strlen(pass) < 8) return jobError(body, len, 400, "A WiFi password has at least 8 characters.");
  if (hasName && name[0]) strcpy(cfg.name, name);
  if (hasAdmin) {
    setAdminPassword(admin);
  } else if (mode == M_RECOVERY && cfg.hasAdmin()) {   // the owner forgot it: the label's password works again,
    cfg.salt[0] = cfg.hash[0] = cfg.prev[0] = 0;       // and the other units do not hand the forgotten one back
    cfg.solo = true;
  }
  if (!saveUnit()) return jobError(body, len, 500, "could not save");
  if (hasSsid && !saveWifiTrial(ssid, pass)) return jobError(body, len, 500, "could not save");
  char label[48];
  unit::hostName(cfg.name, identity.unitId, label, sizeof(label));
  size_t n = ap(body, 0, len, "{");
  n = apStr(body, n, len, "host", label);
  n = apStr(body, n, len, "ap", apSsid);
  ap(body, n, len, "\"ok\":1}");
  rebootAt = now + 1500;
  if (!rebootAt) rebootAt = 1;
  return 200;
}

// Name, admin password, sensor roles, offsets and LED brightness, each only when present.
int postUnit(const char *form, char *body, size_t len) {
  char v[64];
  if (unit::formGet(form, "name", v, 33) && v[0]) strcpy(cfg.name, v);
  if (unit::formGet(form, "admin", v, sizeof(v)) && v[0]) {
    if (!validPassword(v)) return jobError(body, len, 400, "The admin password needs at least 8 characters.");
    setAdminPassword(v);
    adminChanged = true;
  }
  char sup[20], ret[20];
  if (unit::formGet(form, "romsup", sup, sizeof(sup)) && unit::formGet(form, "romret", ret, sizeof(ret))) {
    uint8_t a[8], b[8];
    if (unit::fromHex(sup, a, 8) != 8 || unit::fromHex(ret, b, 8) != 8 || !memcmp(a, b, 8)) return jobError(body, len, 400, "Choose two different probes.");
    memcpy(cfg.romSup, a, 8);
    memcpy(cfg.romRet, b, 8);
    useSavedProbes();
  }
  static char ex[unit::MAX_EXTRAS * 40];
  if (unit::formGet(form, "extras", ex, sizeof(ex))) {       // the whole list; empty clears it
    unit::ExtraProbe list[unit::MAX_EXTRAS];
    const char *why = "";
    if (!unit::parseExtras(ex, list, &why)) return jobError(body, len, 400, why);
    bool anyExtra = false;
    for (const unit::ExtraProbe &e : list) {
      if (!e.used()) continue;
      anyExtra = true;
      if (!memcmp(e.rom, romWsup, 8) || !memcmp(e.rom, romWret, 8)) return jobError(body, len, 400, "A water probe cannot also be an extra probe.");
    }
    if (anyExtra && romsByIndex) return jobError(body, len, 400, "Choose and save the water supply and return probes first.");
    for (const unit::ExtraProbe &old : cfg.extras) {         // a name that goes leaves Home Assistant too
      bool kept = false;
      for (const unit::ExtraProbe &e : list) if (old.used() && !strcmp(old.key, e.key)) kept = true;
      if (!old.used() || kept) continue;
      for (auto &g : mqGone) if (!g[0]) { strcpy(g, old.key); break; }
    }
    for (int i = 0; i < unit::MAX_EXTRAS; i++) cfg.extras[i] = list[i];
    if (mqPhase == MQ_RUN) { mqDiscovery = 0; mqPhase = MQ_DISCOVERY; }
  } else {
    for (const unit::ExtraProbe &e : cfg.extras) {
      if (e.used() && (!memcmp(e.rom, romWsup, 8) || !memcmp(e.rom, romWret, 8))) return jobError(body, len, 400, "A water probe cannot also be an extra probe.");
    }
  }
  if (unit::formGet(form, "mqtthost", v, sizeof(v))) {       // the MQTT form always sends this
    strcpy(cfg.mqttHost, v);
    char u[33] = "", pw[64] = "", port[8] = "", w[4] = "";
    unit::formGet(form, "mqttuser", u, sizeof(u));
    strcpy(cfg.mqttUser, u);
    if (unit::formGet(form, "mqttpass", pw, sizeof(pw)) && pw[0]) strcpy(cfg.mqttPass, pw);   // blank keeps it
    if (unit::formGet(form, "mqttclearpass", w, sizeof(w))) cfg.mqttPass[0] = 0;
    if (unit::formGet(form, "mqttport", port, sizeof(port))) {
      long pn = atol(port);
      if (pn < 1 || pn > 65535) return jobError(body, len, 400, "The MQTT port must be 1 to 65535.");
      cfg.mqttPort = (unsigned)pn;
    }
    cfg.mqttWrites = unit::formGet(form, "mqttwrites", w, sizeof(w)) && w[0] == '1';
    mqttRestart();
  }
  struct { const char *k; float *p; } offs[] = {{"offwsup", &cfg.offWsup}, {"offwret", &cfg.offWret}, {"offasup", &cfg.offAsup}, {"offaret", &cfg.offAret}};
  for (auto &o : offs) {
    if (!unit::formGet(form, o.k, v, sizeof(v))) continue;
    char *end;
    float f = strtof(v, &end);
    if (end == v || *end || !isfinite(f) || fabsf(f) > 20) return jobError(body, len, 400, "Offsets are degrees F, within 20.");
    *o.p = f;
  }
  if (unit::formGet(form, "led", v, sizeof(v))) {
    char *end;
    long p = strtol(v, &end, 10);
    if (end == v || *end || p < 0 || p > 100) return jobError(body, len, 400, "Brightness is 0 to 100.");
    cfg.ledPct = (uint8_t)p;
  }
  if (!saveUnit()) return jobError(body, len, 500, "could not save");
  snprintf(body, len, "{\"ok\":1}");
  return 200;
}

// Streams the firmware to the filesystem, which the bootloader copies into place on the next boot.
void receiveUpdate(WiFiClient &c, const HttpRequest &r, char *body, size_t len) {
  if (job.busy()) { respond(c, jobError(body, len, 409, "a job is running"), body); return; }
  if (!r.contentLength || r.contentLength > FIRMWARE_MAX) { respond(c, jobError(body, len, 413, "That is not an AirMaster firmware file."), body); return; }
  if (!Update.begin(r.contentLength)) { respond(c, jobError(body, len, 500, "not enough room for the update"), body); return; }
  static uint8_t buf[1024];
  size_t got = 0;
  uint32_t last = millis();
  while (got < r.contentLength && c.connected() && millis() - last < 15000) {
    rp2040.wdt_reset();
    serviceUsb(millis());
    int a = c.available();
    if (a <= 0) continue;
    size_t want = min((size_t)a, sizeof(buf));
    if (want > r.contentLength - got) want = r.contentLength - got;
    int n = c.read(buf, want);
    if (n <= 0) continue;
    if (Update.write(buf, n) != (size_t)n) break;
    got += n;
    last = millis();
  }
  if (got != r.contentLength || !Update.end()) {
    Update.end(true);
    Log.printf("update failed after %u of %u bytes\n", (unsigned)got, (unsigned)r.contentLength);
    respond(c, jobError(body, len, 400, "The update did not complete. The unit is still on its old firmware."), body);
    return;
  }
  snprintf(body, len, "{\"ok\":1}");
  respond(c, 200, body);
  rebootAt = millis() + 1500;
}

int route(WiFiClient &c, const HttpRequest &r, char *form, char *body, size_t len, uint32_t now, const char **extra) {
  static char cookie[128];                     // the login cookie header is 100 characters, and needs its CR LF whole
  const char *t = r.target;
  bool get = !strcmp(r.method, "GET"), post = !strcmp(r.method, "POST");
  if (get) {
    if (!strcmp(t, "/data") || (!strcmp(t, "/") && !r.wantsHtml)) { buildLine(body, len, now); return 200; }
    if (!strcmp(t, "/settings")) { settingsJson(body, len, now); return 200; }
    if (!strcmp(t, "/api/info")) { infoJson(body, len, r, now); return 200; }
    if (!strcmp(t, "/api/units")) { unitsJson(body, len); return 200; }
    if (!strcmp(t, "/api/group")) {
      char id[unit::GROUP_ID_HEX + 1];
      unit::groupId(cfg, id);
      if (cfg.hasAdmin()) snprintf(body, len, "{\"id\":\"%s\",\"salt\":\"%s\"}", id, cfg.salt);
      else snprintf(body, len, "{\"id\":\"%s\"}", id);
      return 200;
    }
    if (!strcmp(t, "/api/backup")) {               // the original settings /api/restore would write, as the form it sends
      static char saved[FORM_MAX + 1];
      File f = fsOk ? LittleFS.open(BACKUP_FILE, "r") : File();
      if (!f) return jobError(body, len, 404, "No original settings are saved.");
      saved[f.read((uint8_t *)saved, FORM_MAX)] = 0;
      f.close();
      size_t n = ap(body, 0, len, "{");
      n = apStr(body, n, len, "backup", saved);
      n = ap(body, n, len, "\"ok\":1}");
      return 200;
    }
    if (!strcmp(t, "/api/log")) {                  // the last 2,000 characters of the log on GP0
      if (!loggedIn(r, now)) return jobError(body, len, 401, "Log in first.");
      size_t n = ap(body, 0, len, "{\"log\":\"");
      n = Log.json(body, n, len - 4);
      ap(body, n, len, "\"}");
      return 200;
    }
    if (!strcmp(t, "/")) return 0;                 // the page
    return jobError(body, len, 404, "not found");
  }
  if (!post) return jobError(body, len, 400, "GET or POST only");
  if (!r.markedApi) return jobError(body, len, 403, "use the AirMaster page");

  if (!strcmp(t, "/api/setup")) return postSetup(form, body, len, now);
  if (!strcmp(t, "/api/group")) return postGroup(form, body, len, now);
  if (!strcmp(t, "/api/login")) {
    if ((int32_t)(loginBlockedUntil - now) > 0) return jobError(body, len, 429, "Wait a moment and try again.");
    char pw[64] = "", hash[unit::HASH_HEX + 1];
    unit::formGet(form, "password", pw, sizeof(pw));
    // the password on the label until the owner sets another
    if (!cfg.hasAdmin() && !identity.valid) return jobError(body, len, 401, "No admin password is set.");
    rp2040.wdt_reset();
    bool good;
    if (cfg.hasAdmin()) {
      unit::hashPassword(pw, cfg.salt, hash);
      good = unit::sameText(hash, cfg.hash);
    } else {
      good = unit::sameText(pw, identity.setupPass);
    }
    if (!good) {
      loginBlockedUntil = millis() + LOGIN_DELAY_MS;
      return jobError(body, len, 401, "Wrong password.");
    }
    snprintf(cookie, sizeof(cookie), SESSION_COOKIE, sessionToken());
    *extra = cookie;
    snprintf(body, len, "{\"ok\":1}");
    return 200;
  }
  if (!loggedIn(r, now)) return jobError(body, len, 401, "Log in first.");

  if (!strcmp(t, "/api/logout")) {               // forgets the cookie in this browser
    snprintf(cookie, sizeof(cookie), "Set-Cookie: s=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict\r\n");
    *extra = cookie;
    snprintf(body, len, "{\"ok\":1}");
    return 200;
  }
  if (!strcmp(t, "/api/unit")) {
    adminChanged = false;
    int code = postUnit(form, body, len);
    if (code == 200 && adminChanged) {
      snprintf(cookie, sizeof(cookie), SESSION_COOKIE, sessionToken());
      *extra = cookie;
    }
    return code;
  }
  if (!strcmp(t, "/api/wifi")) return postWifi(form, body, len, now);
  if (!strcmp(t, "/api/rescan")) {               // a probe plugged in since power-up; the search runs on the next pass
    scanAsked = true;
    snprintf(body, len, "{\"ok\":1}");
    return 200;
  }
  if (!strcmp(t, "/api/settings/read")) return startJob(nullptr, body, len, now);
  if (!strcmp(t, "/api/set")) {
    if (!backupSaved) return jobError(body, len, 409, "read_first");   // never a change before the originals are saved
    return startJob(form, body, len, now);
  }
  if (!strcmp(t, "/api/restore")) {
    File f = fsOk ? LittleFS.open(BACKUP_FILE, "r") : File();
    if (!f) return jobError(body, len, 404, "No original settings are saved.");
    size_t n = f.read((uint8_t *)form, FORM_MAX);
    f.close();
    form[n] = 0;
    return startJob(form, body, len, now);
  }
  if (!strcmp(t, "/api/reboot")) {
    rebootAt = now + 1000;
    snprintf(body, len, "{\"ok\":1}");
    return 200;
  }
  if (!strcmp(t, "/api/factory-reset")) {
    if (fsOk) {
      LittleFS.remove(CONFIG_FILE);
      LittleFS.remove(TRY_FILE);
      LittleFS.remove(BACKUP_FILE);
      LittleFS.remove(MODEL_FILE);
    }
    rebootAt = now + 1000;
    snprintf(body, len, "{\"ok\":1}");
    return 200;
  }
  return jobError(body, len, 404, "not found");
}

void serveClient() {
  WiFiClient client = server.accept();
  if (!client) return;
  static HttpRequest r;
  r = HttpRequest();
  static char body[3072];
  static char form[FORM_MAX + 1];
  uint32_t start = millis();
  bool done = false;
  while (!done && client.connected() && millis() - start < HTTP_TIMEOUT_MS) {
    serviceUsb(millis());                        // frames keep arriving while a slow client talks
    if (!client.available()) continue;
    done = r.feed(client.read());
  }
  if (!done) {
    client.stop();
    return;
  }
  uint32_t now = millis();
  bool ap_ = mode != M_NORMAL;
  if (r.tooLong) {
    respond(client, jobError(body, sizeof(body), 400, "request too long"), body);
  } else if (ap_ && !strcmp(r.method, "GET") && strcmp(r.host, "192.168.42.1")) {
    // A phone's check that it is online, or anything else on the setup network: send it to the setup page.
    client.print("HTTP/1.1 302 Found\r\nLocation: http://192.168.42.1/\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
  } else if (!strcmp(r.method, "POST") && !strcmp(r.target, "/api/update")) {
    if (!r.markedApi || !loggedIn(r, now)) respond(client, jobError(body, sizeof(body), 401, "Log in first."), body);
    else receiveUpdate(client, r, body, sizeof(body));
  } else {
    size_t n = 0;
    if (r.contentLength > FORM_MAX) {
      respond(client, jobError(body, sizeof(body), 413, "form too long"), body);
      client.stop();
      return;
    }
    start = millis();
    while (n < r.contentLength && client.connected() && millis() - start < HTTP_TIMEOUT_MS) {
      serviceUsb(millis());
      int a = client.available();
      if (a > 0) form[n++] = client.read();
    }
    form[n] = 0;
    const char *extra = "";
    if (!strcmp(r.method, "GET") && serveAsset(client, r.target)) {
    } else {
      int code = route(client, r, form, body, sizeof(body), now, &extra);
      // Another unit's page reads this line for its tile. It is the same line any device on the network can read.
      if (code == 200 && !strcmp(r.method, "GET") && !strcmp(r.target, "/data")) extra = "Access-Control-Allow-Origin: *\r\n";
      if (code == 0) servePage(client);
      else respond(client, code, body, extra);
    }
  }
  client.flush();
  client.stop();
}

void logJob() {
  static ScbSetJob::State shown = ScbSetJob::IDLE;
  if (job.state != shown) {
    shown = job.state;
    if (!job.busy()) Log.printf("job: %s\n", job.result);
  }
}

// --- core 0: everything but the USB stack ----------------------------------------------------------

// The two cores otherwise split one 8 KB stack, 4 KB each. Core 0 measured 2.2 KB free inside a request and 3.2 KB in
// loop(), before lwIP and the radio driver take theirs, and units restarted on the watchdog when they called each other
// at the same moment. With this the core gives core 1 its own 8 KB from the heap and core 0 keeps all of the first.
bool core1_separate_stack = true;

void setup() {
  if (SCRATCH_TAG != SCRATCH_MAGIC) {          // power-on: the scratch registers hold nothing yet
    SCRATCH_TAG = SCRATCH_MAGIC;
    SCRATCH_STALLS = 0;
    SCRATCH_TOTAL = 0;
    SCRATCH_BOOT = 1;
    lastBoot = RB_POWER;
  } else if (rp2040.getResetReason() == RP2040::WDT_RESET) {   // a hang the watchdog caught
    SCRATCH_TOTAL = SCRATCH_TOTAL + 1;
    lastBoot = RB_WATCHDOG;
  } else {
    uint8_t why = (SCRATCH_BOOT >> 8) & 0xFF;
    lastBoot = why < RB_COUNT ? why : RB_RESET;
  }
  SCRATCH_BOOT &= BOOT_RETRIES | 1;
  Serial1.begin(115200);
  analogWriteFreq(1000);                   // 1 kHz shows no flicker
  analogWriteRange(unit::LED_PWM_RANGE);
  for (uint8_t p : {PIN_Y1, PIN_Y2, PIN_W1, PIN_W2, PIN_FAN}) {
    pinMode(p, OUTPUT);
    digitalWrite(p, LOW);
    gpio_set_drive_strength(p, GPIO_DRIVE_STRENGTH_8MA);
  }

  Wire.setSDA(PIN_SDA);
  Wire.setSCL(PIN_SCL);
  Wire.setClock(100000);
  Wire.setTimeout(25);
  Wire.begin();

  bool powerOn = SCRATCH_BOOT & 1;
  SCRATCH_BOOT &= BOOT_RETRIES;
  startNetwork(powerOn);

  bool ds = bus.begin();
  Log.println(ds ? "DS2482 found" : "DS2482 did not answer at 0x18, or failed its reset: check 3.3 V at U2 pins 1 and 3");
  useSavedProbes();
  if (ds) {
    scanBus();
    bus.convertAll();
    if (!romsByIndex) {
      bus.setResolution12(romWsup);
      bus.setResolution12(romWret);
    }
  }
  lastDs = lastScan = lastAdc = lastStats = millis();
  rp2040.wdt_begin(WDT_MS);
}

void loop() {
  rp2040.wdt_reset();
  uint32_t now = millis();

  serviceNetwork(now);
  serviceMqtt(now);

  serviceUsb(now);
  job.tick(now, parser);
  logJob();
  serviceAdc(now);
  serviceDs(now);
  showLeds(now);
  if (mode != M_NO_ID) serveClient();
  watchSilence(now);

  if (now - lastStats >= STATS_MS) {
    lastStats = now;
    Log.printf("stats: %lu status, %lu log, %lu PC, %lu stray, %lu overflows, host %s, %.1fF %.1fF %.1fF %.1fF\n",
               (unsigned long)parser.nStatus, (unsigned long)parser.nLog, (unsigned long)parser.nPc,
               (unsigned long)parser.strayBytes, (unsigned long)parser.overflows,
               SerialHost.mounted() ? "mounted" : "absent", wsup, wret, asup, aret);
  }
}

// --- core 1: the USB host stack --------------------------------------------------------------------

void setup1() {
  USBHost.begin(0);                            // the RP2040's own USB controller
  SerialHost.begin(SCB_BAUD);                  // applied on mount; DTR and RTS rise on enumeration
}

void loop1() {
  static uint32_t lastBaudCheck = 0;
  USBHost.task();
  uint32_t t = millis();
  if (SerialHost.mounted() && (recodeUsb || t - lastBaudCheck > 2000)) {
    lastBaudCheck = t;
    if (recodeUsb) {                           // the local copy can say 4800 while the board never took it
      recodeUsb = false;
      tuh_cdc_set_baudrate(usbIdx, SCB_BAUD, nullptr, 0);
    } else if (SerialHost.baud() != SCB_BAUD) {
      SerialHost.setBaudrate(SCB_BAUD);        // the request from the mount callback was refused or failed
    }
  }
  if (txPending) {                             // the frame goes out from the core that runs the USB stack
    if (SerialHost.mounted()) {
      SerialHost.write(txFrame, sizeof(txFrame));
      SerialHost.flush();
    }
    txPending = false;
  }
}

extern "C" {
void tuh_cdc_mount_cb(uint8_t idx) {
  usbIdx = idx;
  SerialHost.mount(idx);
  mountEvent = true;
}
void tuh_cdc_umount_cb(uint8_t idx) {
  SerialHost.umount(idx);
  umountEvent = true;
}
}
