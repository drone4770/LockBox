#include <Bounce2.h>  // Bounce library makes button change detection easy
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include "RTClib.h"
#include "time.h"
#include "SPIFFS.h"
//#include <SD.h>
#include <ESPmDNS.h>
#include <esp_task_wdt.h>
#include <atomic>

//#include <Adafruit_GFX.h>

#include "chasterClient.h"
#include "chasterData.h"

#include "debug.h"
#include "secrets.h"
#include "messages.h"
#include "lockboxDisplay.h"

Preferences preferences;

#ifndef BOARD_HAS_PSRAM
#error "Please enable PSRAM, Arduino IDE -> tools -> PSRAM -> OPI !!!"
#endif

//#undef RAWHID_USAGE_PAGE
//#define RAWHID_USAGE_PAGE       0xFF06  // recommended: 0xFF00 to 0xFFFF
//#undef RAWHID_USAGE
//#define RAWHID_USAGE            0x0606  // recommended: 0x0100 to 0xFFFF

// Replace with your network credentials


#define BUTTON_PIN 18
#define LID_PIN 15
#define TOUCHPIN 10

// DEBUG and the LOG/LOGLN/LOGF macros are defined in debug.h (DEBUG must stay 0 in production)

#define DISPLAY_DEBUG 0


#define SRAM_CS 32
#define LEDPIN 17

// Set web server port number to 80
AsyncWebServer server(80);
// Assign output variables to GPIO pins
const int outputrelay = 16;

Bounce debouncer = Bounce();     // Instantiate a Bounce object
Bounce debouncerLid = Bounce();  // Instantiate a Bounce object

boolean unlockAuthorizedLed = false;
boolean ledOn = false;
boolean lockOpen = false;
unsigned long timeBlink = 1000;
unsigned long lastBlink = millis();
boolean blinkOpen = false;
unsigned long timeBlinkOpenOff = 5000;
unsigned long timeBlinkOpenOn = 500;
unsigned long lastBlinkOpen = millis();
// Timers: always compare elapsed times, "millis() - last >= interval".
// This stays correct when millis() wraps around to 0 after ~49.7 days,
// unlike "last + interval < millis()".
unsigned long lastUpdate = 0;
unsigned long updateInterval = 0;  // 0: update as soon as possible
int lastUpdateHttpCode = 0;        // result of the last GET /locks, shown by /getChasterInfo
uint64_t lastUpdateAtMs = 0;       // its date in epoch milliseconds, 0 if the clock is not set
boolean lidOpen = false;
int rtcFound = 0;
int needAdjust = 0;
const long gmtOffset_sec = 0;
const int daylightOffset_sec = 0;
const char *ntpServerValue = "pool.ntp.org";
unsigned long lasthourCheck = 0;
unsigned long lastminuteCheck = 0;
uint16_t lastyear = 0;
uint8_t lastminutedisplayed = 0;
bool lastToVerify = false;
uint16_t lastHygieneOpenAllowed = 0;
String lastRemainString = "";
String lastModeString = "";
String message = "";
String chasterLock = "";
ChasterAuth auth;
String savedRefreshToken = "";  // refresh token currently stored in preferences
ChasterData data;
ChasterClient cclient;
String lockCode = "";
String lastHOT = "";
boolean lastCanOpen = false;
boolean getVerificationPicture = false;
boolean hasPicture = false;
boolean wasVerify = false;
unsigned long downloadPictureRequestedAt = 0;  // the picture is fetched 30 s after this
#define DOWNLOAD_PICTURE_DELAY_MS 30000UL
unsigned long authTimer = 0;
boolean waitingForAuth = false;

String chasterMessage = "";
uint8_t nowifi_count = 0;
String lastTimeSpent = "";
String lastTaskList = "";


// --- Requests coming from the web server ---------------------------------
// ESPAsyncWebServer handlers run in the async_tcp task, in parallel with loop().
// They must not draw on the screen, use the HTTP client or modify Strings used
// by loop(): they only set these flags, and loop() does the actual work.
std::atomic<bool> restartRequested(false);
std::atomic<bool> refreshScreenRequested(false);
std::atomic<bool> authRefusedWhileLocked(false);
std::atomic<bool> newLockRequested(false);
String requestedSharedLock = "";     // written by the handler before newLockRequested is set
String requestedSharedLockPwd = "";

// Self-lock started from one of the user's shared locks used as a template.
// The handler writes the values below, then sets selfLockRequested.
std::atomic<bool> selfLockRequested(false);
String requestedSelfLockTemplate = "";
uint32_t requestedSelfLockDuration = 0;   // seconds
bool requestedSelfLockOffer = false;
String requestedSelfLockKeyholder = "";
String requestedSelfLockPermissions = "";
#define SELF_LOCK_MIN_DURATION_S 60UL
#define SELF_LOCK_MAX_DURATION_S (30UL * 24UL * 3600UL)  // 30 days
#define TEMPLATE_TAG "Control"                           // only the shared locks with this tag are listed
#define SHARED_LOCKS_REFRESH_MS 600000UL                 // 10 minutes, while the box is free
#define SHARED_LOCKS_RETRY_MS 60000UL                    // after a failed refresh
unsigned long lastSharedLocksFetch = 0;
unsigned long sharedLocksInterval = 0;                   // 0: as soon as possible

// Keyholding offer for the current lock (POST /offerKeyholder).
// The handler writes the username, then sets offerRequested.
std::atomic<bool> offerRequested(false);
String requestedOfferKeyholder = "";

// Configuration stored in preferences, changed by POST /config.
// The handler writes the pending values, then sets configUpdateRequested.
#define DEFAULT_PERMISSIONS "trusted_keyholder"
String cfgKeyholder = "";
String cfgPermissions = DEFAULT_PERMISSIONS;
std::atomic<bool> configUpdateRequested(false);
bool pendingCfgSetKeyholder = false;
String pendingCfgKeyholder = "";
bool pendingCfgSetPermissions = false;
String pendingCfgPermissions = "";

// Result of the last lock creation and keyholder offer, shown by /getChasterInfo.
// The handlers only set PENDING / IDLE when they accept a request; the messages
// are written by loop() only.
typedef enum {
  OP_IDLE,
  OP_PENDING,
  OP_OK,
  OP_ERROR
} opStatusType;
const char *OP_STATUS_NAMES[] = { "idle", "pending", "ok", "error" };
std::atomic<uint8_t> lockCreationStatus(OP_IDLE);
std::atomic<uint8_t> keyholderOfferStatus(OP_IDLE);
String lockCreationMessage = "";
String keyholderOfferMessage = "";

// Values read by the web handlers, copied by loop() under webStateMutex
SemaphoreHandle_t webStateMutex = NULL;
String webStateString = "";
std::shared_ptr<StoredImage> webVerificationPicture;  // nullptr when there is no picture to show
String webChasterInfo = "";          // JSON answer of /getChasterInfo
String webSharedLocks = "";          // JSON answer of /getSharedLocks, "" until the first fetch
String webConfig = "";               // JSON answer of GET /config
String webCfgKeyholder = "";         // copies of the configuration for the handlers
String webCfgPermissions = DEFAULT_PERMISSIONS;
unsigned long lastWebStateUpdate = 0;

unsigned long lastTouchCheck = 0;
bool keyInBox = false;

bool wifiConnected = false;
int firstRun = 1;

typedef enum {
  FREE,
  ONCE,
  LOCKED
} lockModeType;

lockModeType lockMode = FREE;

// --- Validation of the values received by the web API ----------------------
// Chaster ids (used in URL paths): letters and digits only
bool isValidChasterId(const String &s) {
  if (s.length() == 0 || s.length() > 64) return false;
  for (size_t i = 0; i < s.length(); i++) {
    if (!isalnum((unsigned char)s[i])) return false;
  }
  return true;
}

bool isValidUsername(const String &s) {
  if (s.length() == 0 || s.length() > 40) return false;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (!isalnum((unsigned char)c) && c != '_' && c != '-' && c != '.') return false;
  }
  return true;
}

// Permission presets accepted for the self-locks ("custom" is not supported)
bool isValidPermissionsPreset(const String &s) {
  return s == "standard" || s == "trusted_keyholder" || s == "full_trust";
}

// Collects a JSON request body, possibly received in several chunks. The buffer
// is freed by ESPAsyncWebServer with the request.
#define MAX_JSON_BODY 512
void collectJsonBody(AsyncWebServerRequest *request, uint8_t *bodyData, size_t len, size_t index, size_t total) {
  if (total == 0 || total > MAX_JSON_BODY) return;  // rejected by parseJsonBody()
  if (index == 0 && request->_tempObject == NULL) {
    request->_tempObject = calloc(total + 1, 1);  // zero filled: always terminated
  }
  char *buf = (char *)request->_tempObject;
  if (buf == NULL || index + len > total) return;
  memcpy(buf + index, bodyData, len);
}

// Parses the body collected by collectJsonBody(). Sends a 400 and returns false
// when it is missing, too large or not a JSON object.
bool parseJsonBody(AsyncWebServerRequest *request, JsonDocument &doc) {
  const char *buf = (const char *)request->_tempObject;
  if (buf == NULL) {
    request->send(400, "text/plain", "Missing or too large JSON body");
    return false;
  }
  if (deserializeJson(doc, buf) || !doc.is<JsonObject>()) {
    request->send(400, "text/plain", "Invalid JSON body");
    return false;
  }
  return true;
}

RTC_DS3231 rtc;

const char *PARAM_INPUT_PIN = "pin";
const char *PARAM_INPUT_TIME = "time";
const char *PARAM_INPUT_NEWPIN = "newpin";
const char *PARAM_INPUT_MESSAGE = "message";

// Replaces placeholder with button section in your web page
String processor(const String &var) {
  //Serial.println(var);
  return String();
}



void adjustNTP() {
  struct tm nowntp;
  if (!getLocalTime(&nowntp)) {
    LOGLN("Failed to obtain time");
  }
  LOG("Time Adjust: ");
  if (DEBUG) Serial.println(&nowntp, "%A, %B %d %Y %H:%M:%S");
  LOG("nowntp.tm_year:");
  LOGLN(nowntp.tm_year);
  if (nowntp.tm_year >= 122) {
    rtc.adjust(DateTime(nowntp.tm_year - 100, nowntp.tm_mon + 1, nowntp.tm_mday, nowntp.tm_hour, nowntp.tm_min, nowntp.tm_sec));
    summerTime(DateTime(nowntp.tm_year - 100, nowntp.tm_mon + 1, nowntp.tm_mday, nowntp.tm_hour, nowntp.tm_min, nowntp.tm_sec));
    needAdjust = 0;
  } else {
    needAdjust = 1;
  }
}

DateTime getTime() {
  DateTime now;
  if (rtcFound) {
    now = rtc.now();
  } else if (wifiConnected) {
    struct tm nowntp;
    if (!getLocalTime(&nowntp) || nowntp.tm_year < 122) {
      LOGLN("Failed to obtain time");
      now = DateTime(2000, 1, 1, 0, 0, 0);
    } else {
      now = DateTime(nowntp.tm_year - 100, nowntp.tm_mon + 1, nowntp.tm_mday, nowntp.tm_hour, nowntp.tm_min, nowntp.tm_sec);
    }
  } else {
    now = DateTime(2000, 1, 1, 0, 0, 0);
  }
  return now;
}

// European summer time, "now" being UTC (RTC and NTP are kept in UTC):
// it starts on the last Sunday of March and ends on the last Sunday of October,
// both at 01:00 UTC (02:00 -> 03:00 CET in March, 03:00 -> 02:00 CEST in October).
void summerTime(DateTime now) {
  uint8_t last_sunday_march = 0;
  uint8_t day = 31;
  while (last_sunday_march == 0) {
    DateTime t = DateTime(now.year(), 3, day, 3, 0, 0);
    if (t.dayOfTheWeek() == 0) {
      last_sunday_march = day;
    } else {
      day--;
    }
  }
  uint8_t last_sunday_october = 0;
  day = 31;
  while (last_sunday_october == 0) {
    DateTime t = DateTime(now.year(), 10, day, 3, 0, 0);
    if (t.dayOfTheWeek() == 0) {
      last_sunday_october = day;
    } else {
      day--;
    }
  }
  DateTime start_dst = DateTime(now.year(), 3, last_sunday_march, 1, 0, 0);
  DateTime end_dst = DateTime(now.year(), 10, last_sunday_october, 1, 0, 0);
  if (now >= start_dst && now < end_dst) {
    data.gmtplus = 2;
  } else {
    data.gmtplus = 1;
  }
  LOGLN("gmtplus " + String(data.gmtplus));
}

String modeString() {
  String out;
  switch (lockMode) {
    case FREE:
      out = "Free";
      break;
    case ONCE:
      out = "Once";
      break;
    case LOCKED:
      out = "Locked";
      break;
    default:
      out = "Unknown";
  }
  return out;
}

String remainString(DateTime now) {
  String remain = "";
  if (data.isLockActive && data.canBeUnlocked && data.extensionsAllowUnlocking) {
    remain = FPSTR(MSG_READY_TO_UNLOCK);
  } else if (data.isLockActive && data.frozen && data.frozenAt < data.endDateTime && data.displayRemainingTime) {
    TimeSpan ts = data.endDateTime - data.frozenAt;
    remain = FPSTR(MSG_FROZEN_ON);
    if (ts.days() == 0) {
      remain += String(ts.hours());
      remain += FPSTR(MSG_HOURS);
      remain += String(ts.minutes());
      remain += FPSTR(MSG_MINUTES);
    } else {
      remain += String(ts.days());
      remain += FPSTR(MSG_DAYS);
      remain += String(ts.hours());
      remain += FPSTR(MSG_HOURS);
    }
    DateTime ne = now + ts;
    char newEndStr[32];
    snprintf(newEndStr, sizeof(newEndStr), "%s %02d.%02d.%4d at ~%02dh", cclient.dowString(ne.dayOfTheWeek()).c_str(), ne.day(), ne.month(), ne.year(), ne.hour());
    remain += FPSTR(MSG_OPEN_PAREN);
    remain += newEndStr;
    remain += FPSTR(MSG_CLOSE_PAREN);
  } else if (data.isLockActive && now < data.endDateTime && data.displayRemainingTime) {
    TimeSpan ts = data.endDateTime - now;
    remain = "";
    if (ts.days() == 0) {
      remain += String(ts.hours());
      remain += FPSTR(MSG_HOURS);
      remain += String(ts.minutes());
      remain += FPSTR(MSG_MINUTES);
      remain += FPSTR(MSG_UNTIL_END);
    } else {
      remain += String(ts.days());
      remain += FPSTR(MSG_DAYS);
      remain += String(ts.hours());
      remain += FPSTR(MSG_HOURS);
      remain += FPSTR(MSG_UNTIL_END);
    }
    remain += FPSTR(MSG_OPEN_PAREN);
    remain += data.endDateStr;
    remain += FPSTR(MSG_CLOSE_PAREN);
  } else if (data.isLockActive && !data.displayRemainingTime) {
    remain = FPSTR(MSG_TIMER_HIDDEN);
    if (data.frozen ) {
      remain += FPSTR(MSG_AND_FROZEN);
    }
    remain += FPSTR(MSG_CLOSE_PAREN);
  } else if (data.isLockActive && !data.extensionsAllowUnlocking) {
    remain = FPSTR(MSG_MISSING_ACTIONS);
  }
  LOGF("remain: %s", remain.c_str());
  return remain;
}

String currentTimeString() {
  TimeSpan ts = TimeSpan(0, data.gmtplus, 0, 0);
  DateTime now = getTime() + ts;
  String result;
  result.reserve(20);  // "DD.MM.YYYY HH:MM\0"

  if (now.day() < 10) result += "0";
  result += String(now.day());
  result += ".";

  if (now.month() < 10) result += "0";
  result += String(now.month());
  result += ".";

  result += String(now.year());
  result += " ";

  if (now.hour() < 10) result += "0";
  result += String(now.hour());
  result += ":";

  if (now.minute() < 10) result += "0";
  result += String(now.minute());

  return result;
}

const char* wl_status_to_string(wl_status_t status) {
  switch (status) {
    case WL_NO_SHIELD: return "WL_NO_SHIELD";
    case WL_IDLE_STATUS: return "WL_IDLE_STATUS";
    case WL_NO_SSID_AVAIL: return "WL_NO_SSID_AVAIL";
    case WL_SCAN_COMPLETED: return "WL_SCAN_COMPLETED";
    case WL_CONNECTED: return "WL_CONNECTED";
    case WL_CONNECT_FAILED: return "WL_CONNECT_FAILED";
    case WL_CONNECTION_LOST: return "WL_CONNECTION_LOST";
    case WL_DISCONNECTED: return "WL_DISCONNECTED";
    default: return "UNKNOWN";
  }
}

String timeSpent () {
  if (data.isLockActive && data.totalDuration > 0) {
    int m = (data.totalDuration / (60 * 1000)) % 60;
    int h = (data.totalDuration / (3600 * 1000)) % 24;
    int d = (data.totalDuration / (24 * 3600 * 1000));
    String spent;
    spent.reserve(32);  // "Locked for DDd HHhMM"
    spent = FPSTR(MSG_LOCKED_FOR);
    if (d > 0) {
      spent += String(d);
      spent += FPSTR(MSG_DAYS);
    }
    spent += String(h);
    spent += FPSTR(MSG_HOURS);
    if (d == 0) {
      if (m < 10) spent += "0";
      spent += String(m);
    }
    return spent;
  }
  return "";
}

// Habits still to complete, replacing the generic "Complete your habits" home action
String habitList() {
  String list;
  if (!data.habitsLoaded) {
    // Habit details not available: fall back to the home action title
    if (data.habitsHomeAction != "") {
      list += FPSTR(MSG_HABIT_PREFIX);
      list += data.habitsHomeAction;
      list += "\n";
    }
    return list;
  }
  DateTime current = getTime();
  for (uint8_t i = 0; i < data.habitCount; i++) {
    if (data.habitStartsAt[i].year() > 2020 && data.habitStartsAt[i] > current) {
      continue;  // period not started yet
    }
    list += FPSTR(MSG_HABIT_PREFIX);
    list += data.habitLabel[i];
    if (data.habitRequired[i] > 0) {
      list += ": ";
      list += String(data.habitDone[i]);
      list += "/";
      list += String(data.habitRequired[i]);
    }
    if (data.habitEndsAt[i].year() > 2020 && data.habitEndsAt[i] > current) {
      TimeSpan ts = data.habitEndsAt[i] - current;
      list += " (";
      if (ts.days() > 0) {
        list += String(ts.days());
        list += FPSTR(MSG_DAYS);
        list += String(ts.hours());
        list += FPSTR(MSG_HOURS);
      } else if (ts.hours() >= 2) {
        // Hour precision only, to avoid refreshing the e-paper every minute
        list += String(ts.hours());
        list += FPSTR(MSG_HOURS);
      } else if (ts.hours() > 0) {
        list += String(ts.hours());
        list += FPSTR(MSG_HOURS);
        if (ts.minutes() < 10) list += "0";
        list += String(ts.minutes());
      } else {
        list += String(ts.minutes());
        list += FPSTR(MSG_MINUTES);
      }
      list += FPSTR(MSG_HABIT_LEFT);
      list += ")";
    }
    list += "\n";
  }
  return list;
}

String taskList (DateTime now) {
  String list;
  list.reserve(256);
  LOGF("Year open %d", data.nextOpening.year());
  if (data.isLockActive) {
    // Selected task not completed/abandoned yet: always on top
    if (data.currentTask != "") {
      list += FPSTR(MSG_CURRENT_TASK);
      list += data.currentTask;
      list += "\n";
    }
    if (data.canOpen) {
      list += FPSTR(MSG_HYGIENE_ALLOWED);
    } else if (data.nextOpening.year() > 2020) {
      TimeSpan ts = data.nextOpening - getTime();
      list += FPSTR(MSG_NEXT_OPENING);
      if (ts.days() == 0  && ts.hours() < 2) {
        list += String(ts.hours());
        list += FPSTR(MSG_HOURS);
        list += " ";
        list += String(ts.minutes());
        list += FPSTR(MSG_MINUTES);
        list += "\n";
      } else if (ts.days() == 0  && ts.hours() >= 2) {
        list += String(ts.hours());
        list += FPSTR(MSG_HOURS);
        list += "\n";
      } else {
        list += String(ts.days());
        list += FPSTR(MSG_DAYS);
        list += String(ts.hours());
        list += FPSTR(MSG_HOURS);
        list += " \n";
      }
    }
    if (data.homeActions != "") {
      list += data.homeActions;
    }
    list += habitList();
    if (data.lastWheelResult != "") {
      list += FPSTR(MSG_LAST_WHEEL);
      list += data.lastWheelResult;
      list += "\n";
    }
  }
  return list;
}


// Keep the boot screen (IP address, mDNS name) visible until the first
// Chaster data is available, instead of redrawing an empty screen several times.
#define BOOT_SCREEN_MIN_MS 20000UL   // boot screen shown at least 20 s
#define BOOT_SCREEN_MAX_MS 90000UL   // and at most 90 s if Chaster does not answer
bool bootScreenHold = true;
bool firstChasterUpdateDone = false;
unsigned long bootScreenStart = 0;

#define BATTERY_AREA_WIDTH 100  // battery icon + "100%" / "4.26V" text, bottom right

void changeModeDisplay(boolean fullClear = false) {
  if (bootScreenHold) {
    return;  // the screen is drawn once when the boot screen is released
  }
  epd_poweron();
  readBat();
  clearFB(fullClear);

  setFont(OpenSans48B);
  drawString(10, 15, lastModeString, LEFT);
  setFont(OpenSans12);
  drawStringFixed(EPD_WIDTH-10, 8, String(FPSTR(MSG_LAST_UPDATED)) + currentTimeString() , RIGHT);
  if (data.isLockActive) {
    drawStringFixed(EPD_WIDTH-10, 38, String(FPSTR(MSG_LOCKED_USER)) + data.wearer , RIGHT);
    drawStringFixed(EPD_WIDTH-10, 68, lastTimeSpent , RIGHT);
  }
  setFont(OpenSans20B);  // worst case ~910 px wide, fits in the 940 px available
  drawString(10, 110, lastRemainString, LEFT);
  setFont(OpenSans20B);
  if (data.isLockActive) {
    if (data.keyholder != "") {
      drawString(10, 163, String(FPSTR(MSG_LOCKED_BY)) + data.keyholder, LEFT);
    } else {
      drawString(10, 163, FPSTR(MSG_SELF_LOCKED), LEFT);
    }
  } else {
    hasPicture = false;
  }
  if (message != "") {
    setFont(OpenSans18B);
    drawString(10, 210, message, LEFT);
  } else if (data.isLockActive && data.title != "") {
    setFont(OpenSans16);
    drawString(10, 222, String(FPSTR(MSG_LOCK_TITLE)) + data.title, LEFT);
  }

  if (lidOpen && lockMode != FREE && lockMode != ONCE) {
    setFont(OpenSans48B);
    drawString(10, 280, FPSTR(MSG_PLEASE_CLOSE_LID), LEFT);
    if (data.hygieneOpenAllowed == 1) {
      setFont(OpenSans32B);
      drawString(10, 390, lastHOT, LEFT);
    }
  } else if (data.isLockActive && data.toVerify) {
    setFont(OpenSans32B);
    drawString(10, 275, FPSTR(MSG_VERIFICATION_CODE), LEFT);
    setFont(OpenSans96B);
    // Centered in the area left of the battery indicator, so they do not overlap
    drawString((EPD_WIDTH - BATTERY_AREA_WIDTH) / 2, 370, data.verificationCode, CENTER);
  } else if (!wifiConnected) {
    setFont(OpenSans24B);
    drawString(10, 260, wl_status_to_string(WiFi.status()), LEFT);
  } else {
    drawRect(10,280, EPD_WIDTH-20, EPD_HEIGHT-290, Black);
    // Smaller font than the rest of the screen to fit one more task (5 lines instead of 4)
    setFont(OpenSans16);
    drawString(20, 290, lastTaskList, LEFT);
  }
  // Battery: percentage and voltage stacked on two short lines left of the icon
  drawBat(EPD_WIDTH-40, EPD_HEIGHT - 70, 50);
  setFont(OpenSans8);
  drawStringFixed(EPD_WIDTH - 46, EPD_HEIGHT - 65, String(batteryPct) + "%", RIGHT);
  drawStringFixed(EPD_WIDTH - 46, EPD_HEIGHT - 41, String(batteryVolt) + "V", RIGHT);
  epd_update();
  epd_poweroff();
}

void setMessage (String msg, boolean temporary = false) {
  message = msg;
  changeModeDisplay();
  if (temporary) {
    message = "";
  }
}


void changeMode(lockModeType mode, boolean updateDisplay = true) {
  LOGF("changeMode(%d)", mode);
  if (lockMode != mode) {
    lockMode = mode;
    if (lockMode > 1) {
      unlockAuthorizedLed = false;
    }
    preferences.putChar("lockmode", (uint8_t)mode);
    LOGF("Status: %s", modeString().c_str());
    if (lockMode == FREE) {
      // The session is over: forget its verification picture. A picture being
      // sent by the web server is freed once its answer is complete.
      hasPicture = false;
      data.lastVerificationPicture.reset();
      data.lastVerificationImageKey = "";
    }
    if (updateDisplay) changeModeDisplay();
  }
}



// Chaster may return a new refresh token each time the session is refreshed:
// store it, otherwise the box restarts with an outdated token after a reboot.
void saveRefreshTokenIfChanged() {
  if (auth.refreshToken != "" && auth.refreshToken != savedRefreshToken) {
    LOGLN("Saving refresh token in preferences");
    preferences.putString("cRefreshToken", auth.refreshToken);
    savedRefreshToken = auth.refreshToken;
  }
}

void doChasterAuth() {
  String code = "";
  String grantType = "";
  if (auth.refreshToken == "") {
    if (!waitingForAuth) {
      LOGLN("No refresh token found. Requesting through browser");
      String ip = WiFi.localIP().toString();
      LOGF("Open browser at http://%s.local/auth or http://%s/auth\n", HOSTNAME, ip.c_str());
      // Two lines only: a third one would overlap the task list frame
      setMessage(String("Connect: http://") + HOSTNAME + String(".local/auth\nor http://") + ip + String("/auth"), false);
      waitingForAuth = true;
      authTimer = millis();
    }
  } else {
    LOGLN("Using refresh token found in preferences");
    code = auth.refreshToken;
    grantType = "refresh_token";
    int tokenRet = cclient.getToken(&auth, grantType, code);
    LOGF("Token refresh result: %d\n", tokenRet);
    saveRefreshTokenIfChanged();
  }
}


void unlock() {
  LOGLN("Unlock");
  unlockAuthorizedLed = false;
  digitalWrite(outputrelay, LOW);
  lockOpen = true;
  delay(1000);
  digitalWrite(outputrelay, HIGH);
  lockOpen = false;
}

String getStateString() {
  String s = "";
  if (lidOpen) {
    s += "1;";
  } else {
    s += "0;";
  }
  String c = "";
  if (data.isLockActive) {
    c = "Chaster: ";
  }
  s += String(lockMode) + ";" + c + modeString() + ";";
  s += ";";
  if (keyInBox) {
    s += "1";
  } else {
    s += "0";
  }
  s += ";";
  s += message;
  s += ";";
  if (data.isLockActive) {
    s += "1";
  } else {
    s += "0";
  }
  return s;
}

String hygieneOpeningTime(DateTime now) {
  String line2 = "";
  if (data.openedAtDateTime != DateTime(1, 0, 0, 0, 0, 0) && data.hygieneOpenAllowed == 1) {
    TimeSpan ts = now - data.openedAtDateTime;
    int32_t diff = data.openingTime - ts.totalseconds();
    line2.reserve(32);
    if (diff <= 0) {
      line2 = FPSTR(MSG_TOO_LATE);
    } else {
      TimeSpan ts2 = TimeSpan(diff);
      if (ts2.hours() > 0) {
        line2 += String(ts2.hours());
        line2 += FPSTR(MSG_HOURS);
        line2 += " ";
      }
      if (ts2.minutes() < 10) line2 += "0";
      line2 += String(ts2.minutes());
      line2 += FPSTR(MSG_MINUTES);
      line2 += FPSTR(MSG_REMAINING);
    }
  }
  return line2;
}

void updateChasterState(DateTime now) {
  LOGLN("updateChasterState");
  bool update = false;
  if (lastToVerify != data.toVerify) {
    lastToVerify = data.toVerify;
    update = true;
  }
  if (lastHygieneOpenAllowed != data.hygieneOpenAllowed) {
    lastHygieneOpenAllowed = data.hygieneOpenAllowed;
    update = true;
  }
  String remain = remainString(now);
  if (remain != lastRemainString) {
    lastRemainString = remain;
    update = true;
  }
  String list = taskList(now);
  if (list != lastTaskList) {
    lastTaskList = list;
    update = true;
  }
  String spent = timeSpent();
  if (spent != lastTimeSpent) {
    lastTimeSpent = spent;
    update = true;
  }
  if (data.isLockActive) {
    if (data.locked) {
      if (data.hygieneOpenAllowed == 1) {
        if (!lidOpen && lockMode != ONCE) {
          changeMode(ONCE, false);
        } else if (lidOpen) {
          String hot = hygieneOpeningTime(now);
          if (hot != lastHOT) {
            lastHOT = hot;
            update = true;
          }
        }
      } else {
        if (lockMode != LOCKED) {
          changeMode(LOCKED, false);
        }
      }
      if (lastCanOpen != data.canOpen) {
        lastCanOpen = data.canOpen;
        update = true;
      }
    } else {
      if (lockMode != FREE) {
        changeMode(FREE, false);
      }
    }
  } else {
    if (lockMode != FREE) {
      changeMode(FREE, false);
    }
  }
  String mode = modeString();
  if (mode != lastModeString) {
    lastModeString = mode;
    update = true;
  }
  if (update == true) {
    changeModeDisplay();
  }
  if (data.isLockActive && data.toVerify) {
    wasVerify = true;
  } else if (data.isLockActive && !data.toVerify && wasVerify) {
    getVerificationPicture = true;
    downloadPictureRequestedAt = millis();
  }
}

void startScreen() {
  LOGLN("startScreen()");
  displayInit();

  LOG("EPD_WIDTH: ");
  LOGLN(EPD_WIDTH);
  LOG("EPD_HEIGHT: ");
  LOGLN(EPD_HEIGHT);

  LOGLN("ePaper display initialized");

  epd_poweron();
  epd_clear();
  setFont(OpenSans24B);
  drawString(20, 20, "LockBox 2", LEFT);
  setFont(OpenSans12);
  drawString(20, 80, "* v0.2 *", LEFT);
  epd_update();
  epd_poweroff();
}

void reconnect() {
  int tries = 0;
  if (WiFi.status() != WL_CONNECTED) {
    wifiConnected = false;
    LOGLN("Attempting WiFi reconnect");
    WiFi.disconnect();
    WiFi.begin(wifissid, wifipassword);
    while (WiFi.status() != WL_CONNECTED) {
      delay(500);
      if (++tries > 5) break;
    }
    if (WiFi.status() == WL_CONNECTED) {
      LOGLN("WiFi reconnected");
      lastRemainString = "Wifi Reconnected";
      wifiConnected = true;
    } else {
      LOGLN("Wifi Not Connectd");
    }
  }
}

// mDNS has to be (re)started each time the station gets an IP address,
// otherwise lockbox2.local stops resolving after a WiFi reconnection.
volatile bool mdnsRestartNeeded = false;

void onWifiGotIp(WiFiEvent_t event, WiFiEventInfo_t info) {
  mdnsRestartNeeded = true;  // handled in loop(), not in the WiFi event task
}

bool startMdns() {
  MDNS.end();
  if (!MDNS.begin(HOSTNAME)) {
    LOGLN("Error starting mDNS");
    return false;
  }
  MDNS.addService("http", "tcp", 80);
  LOGLN("mDNS started, port 80 published");
  return true;
}

// Add a line to the boot screen without clearing it
void drawBootLine(int y, String text) {
  epd_poweron();
  setFont(OpenSans18);
  drawString(20, y, text, LEFT);
  epd_update();
  epd_poweroff();
}

void startWifi() {
  LOGLN("startWifi");
  int tries = 0;
  wifiConnected = false;
  WiFi.setHostname(HOSTNAME);  // must be set before WiFi.mode() / WiFi.begin()
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);        // modem sleep drops multicast packets, breaking mDNS
  WiFi.setAutoReconnect(true);
  WiFi.onEvent(onWifiGotIp, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  WiFi.begin(wifissid, wifipassword);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    if (++tries > 20) break;  // up to 10 seconds
  }
  // Print local IP address and start web server
  epd_poweron();
  setFont(OpenSans18);
  if (WiFi.status() == WL_CONNECTED) {
    drawString(20, 120, FPSTR(MSG_WIFI_CONNECTED), LEFT);
    String ip = WiFi.localIP().toString();
    drawString(20, 180, String(FPSTR(MSG_IP_ADDRESS)) + ip , LEFT);
    wifiConnected = true;
  } else {
    drawString(20, 120, FPSTR(MSG_WIFI_NOT_CONNECTED), LEFT);
  }
  epd_update();
  epd_poweroff();
}

// Copy a value shared with the web handlers, under the mutex
String webStateCopy(const String &value) {
  String copy;
  if (webStateMutex != NULL && xSemaphoreTake(webStateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    copy = value;
    xSemaphoreGive(webStateMutex);
  }
  return copy;
}

// Called from loop(): publish the values read by the web handlers
// JSON for /getChasterInfo. Built in loop() because it needs the RTC (I2C),
// which must not be used from the web server task.
// remainingMs is null when the timer is hidden or unknown; when the lock is
// frozen it is the remaining time at the moment it was frozen.
// Adds {"status": ..., "message": ...} for an asynchronous operation
void addOpStatus(JsonObject obj, uint8_t status, const String &msg) {
  obj["status"] = OP_STATUS_NAMES[status <= OP_ERROR ? status : OP_IDLE];
  if (status == OP_ERROR && msg != "") {
    obj["message"] = msg;
  } else {
    obj["message"] = nullptr;
  }
}

String chasterInfoJson() {
  bool active = data.isLockActive;
  bool timerHidden = active && !data.displayRemainingTime;
  bool frozen = active && data.frozen;

  JsonDocument doc;
  doc["active"] = active;
  if (active && data.startedAtMs > 0) {
    doc["startedAt"] = data.startedAtMs;
  } else {
    doc["startedAt"] = nullptr;
  }
  doc["remainingMs"] = nullptr;
  if (active && !timerHidden && data.hasEndDate) {
    DateTime ref = frozen ? data.frozenAt : getTime();
    if (ref.year() >= 2022) {  // otherwise the clock is not set yet
      int64_t diff = (int64_t)data.endDateTime.unixtime() - (int64_t)ref.unixtime();
      if (diff < 0) diff = 0;
      doc["remainingMs"] = diff * 1000LL;
    }
  }
  doc["timerHidden"] = timerHidden;
  doc["frozen"] = frozen;
  if (active && data.keyholder != "") {
    doc["keyholder"] = data.keyholder;
  } else {
    doc["keyholder"] = nullptr;  // self-lock, or no lock
  }
  addOpStatus(doc["lockCreation"].to<JsonObject>(), lockCreationStatus, lockCreationMessage);
  addOpStatus(doc["keyholderOffer"].to<JsonObject>(), keyholderOfferStatus, keyholderOfferMessage);
  // Diagnostics: result and date of the last GET /locks
  doc["lastUpdate"]["httpCode"] = lastUpdateHttpCode;
  if (lastUpdateAtMs > 0) {
    doc["lastUpdate"]["at"] = lastUpdateAtMs;
  } else {
    doc["lastUpdate"]["at"] = nullptr;
  }

  String json;
  serializeJson(doc, json);
  return json;
}

// JSON for GET /config
String configJson() {
  JsonDocument doc;
  doc["keyholder"] = cfgKeyholder;
  doc["permissions"] = cfgPermissions;
  String json;
  serializeJson(doc, json);
  return json;
}

void publishWebState() {
  String state = getStateString();
  std::shared_ptr<StoredImage> picture;
  if (hasPicture && data.isLockActive) {
    picture = data.lastVerificationPicture;
  }
  String info = chasterInfoJson();
  String config = configJson();
  if (webStateMutex != NULL && xSemaphoreTake(webStateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    webStateString = state;
    webVerificationPicture = picture;
    webChasterInfo = info;
    webConfig = config;
    webCfgKeyholder = cfgKeyholder;
    webCfgPermissions = cfgPermissions;
    xSemaphoreGive(webStateMutex);
  }
}

void setup() {
  webStateMutex = xSemaphoreCreateMutex();
#if DEBUG
  Serial.begin(115200);
  LOGLN("setup");
#endif

  if (!rtc.begin()) {
    LOGLN("Couldn't find RTC");
    needAdjust = 0;
  } else {
    rtcFound = 1;
  }

  if (rtcFound && rtc.lostPower()) {
    LOGLN("RTC lost power, let's set the time!");
    needAdjust = 1;
  }

  DateTime now = getTime();
  summerTime(now);

  LOG("now.year(): ");
  LOGLN(now.year());
  if (rtcFound && now.year() < 2022 || now.year() > 2069) {
    needAdjust = 1;
  }

  preferences.begin("lockbox", false);
  message = preferences.getString("message", "");
  lockMode = (lockModeType)preferences.getChar("lockmode", 0);
  chasterLock = preferences.getString("chasterLock", "");
  auth.refreshToken = preferences.getString("cRefreshToken", "");
  savedRefreshToken = auth.refreshToken;
  lockCode = preferences.getString("lockCode", "");
  cfgKeyholder = preferences.getString("cfgKeyholder", "");
  cfgPermissions = preferences.getString("cfgPermissions", DEFAULT_PERMISSIONS);
  if (!isValidUsername(cfgKeyholder)) cfgKeyholder = "";
  if (!isValidPermissionsPreset(cfgPermissions)) cfgPermissions = DEFAULT_PERMISSIONS;

  // Reserve space for strings to prevent heap fragmentation
  message.reserve(256);
  lastTimeSpent.reserve(128);
  lastTaskList.reserve(512);
  lastRemainString.reserve(256);
  lastModeString.reserve(64);
  data.homeActions.reserve(512);
  data.lastWheelResult.reserve(96);
  data.currentTask.reserve(96);
  data.unlockReason.reserve(128);

  lastModeString = modeString();

  // put your setup code here, to run once:
  pinMode(LEDPIN, OUTPUT);
  digitalWrite(LEDPIN, LOW);

  debouncer.attach(BUTTON_PIN, INPUT_PULLUP);  // Attach the debouncer to a pin with INPUT_PULLUP mode
  debouncer.interval(25);                      // Use a debounce interval of 25 milliseconds

  debouncerLid.attach(LID_PIN, INPUT_PULLUP);  // Attach the debouncer to a pin with INPUT_PULLUP mode
  debouncerLid.interval(25);                   // Use a debounce interval of 25 milliseconds
  debouncerLid.update();
  if (debouncerLid.read() == HIGH) {
    lidOpen = true;
  }
  LOG("Initial Status: ");
  LOGLN(modeString());

  //for wifi test
  pinMode(outputrelay, OUTPUT);
  // Set outputs to LOW
  digitalWrite(outputrelay, HIGH);

  startScreen();


  startWifi();
  LOGLN("Wifi started");

  configTime(gmtOffset_sec, daylightOffset_sec, ntpServerValue);
  LOGLN("time configured");

  // Do not abort setup() if mDNS fails: it is retried on the next IP event
  if (WiFi.status() == WL_CONNECTED) {
    if (startMdns()) {
      drawBootLine(240, String("mDNS: http://") + HOSTNAME + ".local");
    } else {
      drawBootLine(240, "mDNS: FAILED");
    }
    mdnsRestartNeeded = false;
  }


  if (!SPIFFS.begin(true)) {
    LOGLN("An Error has occurred while mounting SPIFFS");
    return;
  }

  LOGLN("SPIFFS Started");

  LOGLN(auth.refreshToken != "" ? "Refresh token found in preferences" : "No refresh token in preferences");

  // Route for root / web page
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/index.html", String(), false, processor);
    });
  server.on("/index.html", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/index.html", String(), false, processor);
    });
  // Static files are sent as-is: the template processor would treat the text
  // between two '%' (e.g. "width: 20%; ... width: 60%") as a placeholder and remove it.
  server.on("/lockbox.js", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/lockbox.js", "application/javascript");
    });
  server.on("/lockbox.css", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/lockbox.css", "text/css");
    });
  // Last verification picture, downloaded by the box: no Chaster login needed
  server.on("/verificationpicture", HTTP_GET, [](AsyncWebServerRequest *request) {
      std::shared_ptr<StoredImage> picture;
      if (webStateMutex != NULL && xSemaphoreTake(webStateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        picture = webVerificationPicture;
        xSemaphoreGive(webStateMutex);
      }
      if (!picture) {
        request->send(SPIFFS, "/pixel.png", "image/png");
        return;
      }
      // The lambda keeps its own reference: the picture stays valid until the
      // answer is sent, even if loop() stores a newer one in the meantime.
      AsyncWebServerResponse *response = request->beginResponse(
        picture->contentType, picture->size,
        [picture](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
          if (index >= picture->size) return 0;
          size_t n = min(maxLen, picture->size - index);
          memcpy(buffer, picture->bytes + index, n);
          return n;
        });
      response->addHeader("Cache-Control", "no-store");
      request->send(response);
    });
  server.on("/screenimage", HTTP_GET, [](AsyncWebServerRequest *request) {
      AsyncWebServerResponse *response = request->beginResponse_P(200, "image/x-icon", getImageBits(), EPD_WIDTH * EPD_HEIGHT / 16);
      request->send(response);
    });

  server.on("/restart", HTTP_GET, [](AsyncWebServerRequest *request) {
      LOGLN("Web server got request for /restart");
      request->send(200, "text/plain", "restart");
      restartRequested = true;  // done in loop(), once the answer is sent
    });

  server.on("/isAlive", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(200, "text/plain", webStateCopy(webStateString));
    });

  server.on("/getState", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(200, "text/plain", webStateCopy(webStateString));
    });

  // Lock timing as JSON: {"active","startedAt" (epoch ms),"remainingMs" (null if hidden),"timerHidden","frozen"}
  server.on("/getChasterInfo", HTTP_GET, [](AsyncWebServerRequest *request) {
      String json = webStateCopy(webChasterInfo);
      if (json == "") {
        json = "{\"active\":false,\"startedAt\":null,\"remainingMs\":null,\"timerHidden\":false,\"frozen\":false}";
      }
      request->send(200, "application/json", json);
    });
  server.on("/refreshScreen", HTTP_GET, [](AsyncWebServerRequest *request) {
      refreshScreenRequested = true;
      request->send(200, "text/plain", webStateCopy(webStateString));
    });

  server.on("/downloadVerificationPicture", HTTP_GET, [](AsyncWebServerRequest *request) {
      getVerificationPicture = true;
      request->send(200, "text/plain", webStateCopy(webStateString));
    });

  server.on("/auth", HTTP_GET, [](AsyncWebServerRequest *request) {
      if (lockMode != LOCKED || waitingForAuth) {
        // Only forget the stored token when a new authentication is allowed
        preferences.putString("cRefreshToken", "");
        cclient.chasterAuth(request);
      } else {
        authRefusedWhileLocked = true;
        request->send(403, "text/plain", "Cannot re-authenticate while locked");
      }
    });
  server.on("/callback", HTTP_GET, [](AsyncWebServerRequest *request) {
      // Only checks the request and stores the code: the token request is done in loop()
      cclient.chasterAuthCallback(request);
    });

  server.on("/chasterLock", HTTP_GET, [](AsyncWebServerRequest *request) {
      LOGLN("Web server got request for /chasterLock");
      if (lockMode == LOCKED) {
        request->send(500, "text/plain", "Already locked");
        return;
      }
      if (lockCreationStatus == OP_PENDING) {
        request->send(409, "text/plain", "A lock creation is already in progress");
        return;
      }
      if (!request->hasParam("sharedlock")) {
        request->send(400, "text/plain", "Bad Request");
        return;
      }
      // Validate into local variables first: rejected values must never be used
      String sharedLock = request->getParam("sharedlock")->value();
      if (sharedLock.length() == 0 || sharedLock.length() > 64) {
        request->send(400, "text/plain", "Invalid sharedlock");
        return;
      }
      String password = "";
      if (request->hasParam("password")) {
        password = request->getParam("password")->value();
        if (password.length() > 64) {
          request->send(400, "text/plain", "Invalid password");
          return;
        }
      }
      requestedSharedLock = sharedLock;
      requestedSharedLockPwd = password;
      keyholderOfferStatus = OP_IDLE;
      lockCreationStatus = OP_PENDING;
      newLockRequested = true;  // loop() reads the strings only after this flag is set
      // The lock is created by loop(): the result is in /getChasterInfo (lockCreation)
      request->send(202, "text/plain", "Lock creation started");
    });

  // Self-lock from one of the user's shared locks (template) with an exact duration.
  // JSON body: {"sharedLock": id, "duration": seconds, "offerToKeyholder": bool,
  //             "keyholder": username, "permissions": preset}
  server.on("/chasterSelfLock", HTTP_POST, [](AsyncWebServerRequest *request) {
      LOGLN("Web server got request for /chasterSelfLock");
      if (lockMode == LOCKED) {
        request->send(409, "text/plain", "Already locked");
        return;
      }
      if (lockCreationStatus == OP_PENDING) {
        request->send(409, "text/plain", "A lock creation is already in progress");
        return;
      }
      JsonDocument doc;
      if (!parseJsonBody(request, doc)) {
        return;
      }
      // Validate into local variables first: rejected values must never be used
      String sharedLock = doc["sharedLock"] | "";
      if (!isValidChasterId(sharedLock)) {
        request->send(400, "text/plain", "Invalid sharedLock");
        return;
      }
      if (!doc["duration"].is<uint32_t>()) {
        request->send(400, "text/plain", "Invalid duration: integer number of seconds expected");
        return;
      }
      uint32_t duration = doc["duration"];
      if (duration < SELF_LOCK_MIN_DURATION_S || duration > SELF_LOCK_MAX_DURATION_S) {
        request->send(400, "text/plain", "Invalid duration: between 60 and 2592000 seconds (30 days)");
        return;
      }
      if (!doc["offerToKeyholder"].isNull() && !doc["offerToKeyholder"].is<bool>()) {
        request->send(400, "text/plain", "Invalid offerToKeyholder");
        return;
      }
      bool offer = doc["offerToKeyholder"] | false;
      String keyholder = "";
      if (!doc["keyholder"].isNull()) {
        keyholder = doc["keyholder"] | "";
        if (keyholder != "" && !isValidUsername(keyholder)) {
          request->send(400, "text/plain", "Invalid keyholder");
          return;
        }
      }
      if (offer && keyholder == "") {
        keyholder = webStateCopy(webCfgKeyholder);
        if (keyholder == "") {
          request->send(400, "text/plain", "No keyholder given or configured");
          return;
        }
      }
      String permissions = "";
      if (!doc["permissions"].isNull()) {
        permissions = doc["permissions"] | "";
        if (!isValidPermissionsPreset(permissions)) {
          request->send(400, "text/plain", "Invalid permissions: standard, trusted_keyholder or full_trust");
          return;
        }
      } else {
        permissions = webStateCopy(webCfgPermissions);
        if (!isValidPermissionsPreset(permissions)) {
          permissions = DEFAULT_PERMISSIONS;
        }
      }
      requestedSelfLockTemplate = sharedLock;
      requestedSelfLockDuration = duration;
      requestedSelfLockOffer = offer;
      requestedSelfLockKeyholder = keyholder;
      requestedSelfLockPermissions = permissions;
      keyholderOfferStatus = OP_IDLE;
      lockCreationStatus = OP_PENDING;
      selfLockRequested = true;  // loop() reads the values only after this flag is set
      request->send(202, "text/plain", "Lock creation started");
    }, nullptr, collectJsonBody);

  // Offers the current lock to a keyholder. JSON body (optional):
  // {"keyholder": username}, the configured keyholder otherwise
  server.on("/offerKeyholder", HTTP_POST, [](AsyncWebServerRequest *request) {
      LOGLN("Web server got request for /offerKeyholder");
      if (lockMode == FREE) {
        request->send(409, "text/plain", "No active lock");
        return;
      }
      if (lockCreationStatus == OP_PENDING || keyholderOfferStatus == OP_PENDING || offerRequested) {
        request->send(409, "text/plain", "A lock creation or an offer is already in progress");
        return;
      }
      String keyholder = "";
      if (request->_tempObject != NULL) {  // the body is optional
        JsonDocument doc;
        if (!parseJsonBody(request, doc)) {
          return;
        }
        if (!doc["keyholder"].isNull()) {
          keyholder = doc["keyholder"] | "";
          if (!isValidUsername(keyholder)) {
            request->send(400, "text/plain", "Invalid keyholder");
            return;
          }
        }
      }
      if (keyholder == "") {
        keyholder = webStateCopy(webCfgKeyholder);
        if (keyholder == "") {
          request->send(400, "text/plain", "No keyholder given or configured");
          return;
        }
      }
      requestedOfferKeyholder = keyholder;
      keyholderOfferStatus = OP_PENDING;
      offerRequested = true;  // loop() reads the username only after this flag is set
      // The offer is sent by loop(): the result is in /getChasterInfo (keyholderOffer)
      request->send(202, "text/plain", "Keyholder offer started");
    }, nullptr, collectJsonBody);

  server.on("/getSharedLocks", HTTP_GET, [](AsyncWebServerRequest *request) {
      String json = webStateCopy(webSharedLocks);
      if (json == "") {
        json = "{\"updatedAt\":null,\"sharedLocks\":[]}";  // not fetched yet
      }
      request->send(200, "application/json", json);
    });

  server.on("/config", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(200, "application/json", webStateCopy(webConfig));
    });

  // JSON body: {"keyholder": username or "" (no default keyholder), "permissions": preset}
  server.on("/config", HTTP_POST, [](AsyncWebServerRequest *request) {
      LOGLN("Web server got request for POST /config");
      if (configUpdateRequested) {
        request->send(409, "text/plain", "A configuration change is already in progress");
        return;
      }
      JsonDocument doc;
      if (!parseJsonBody(request, doc)) {
        return;
      }
      bool setKeyholder = !doc["keyholder"].isNull();
      bool setPermissions = !doc["permissions"].isNull();
      if (!setKeyholder && !setPermissions) {
        request->send(400, "text/plain", "Nothing to change: keyholder and/or permissions expected");
        return;
      }
      String keyholder = doc["keyholder"] | "";
      if (setKeyholder && (!doc["keyholder"].is<const char *>() || (keyholder != "" && !isValidUsername(keyholder)))) {
        request->send(400, "text/plain", "Invalid keyholder");
        return;
      }
      String permissions = doc["permissions"] | "";
      if (setPermissions && !isValidPermissionsPreset(permissions)) {
        request->send(400, "text/plain", "Invalid permissions: standard, trusted_keyholder or full_trust");
        return;
      }
      pendingCfgSetKeyholder = setKeyholder;
      pendingCfgKeyholder = keyholder;
      pendingCfgSetPermissions = setPermissions;
      pendingCfgPermissions = permissions;
      configUpdateRequested = true;  // loop() reads the values only after this flag is set
      request->send(202, "text/plain", "Configuration change accepted");
    }, nullptr, collectJsonBody);

  LOGLN("Web routes defined");

  // Start server
  server.begin();

  LOGLN("Server started");

  // Initialize watchdog timer (30 seconds)
  // 60 s: the slowest request (lock creation) can take up to ~45 s, see chasterClient.cpp
  esp_task_wdt_init(60, true);
  esp_task_wdt_add(NULL);

  LOGLN("Setup finished");
  bootScreenStart = millis();
  drawBootLine(300, "Waiting for Chaster...");
  publishWebState();  // so that /getState answers right after boot

  getVerificationPicture = true;
  downloadPictureRequestedAt = millis();
}

void loop() {
  if (mdnsRestartNeeded && WiFi.status() == WL_CONNECTED) {
    mdnsRestartNeeded = false;
    startMdns();
  }
  if (bootScreenHold) {
    unsigned long elapsed = millis() - bootScreenStart;
    if ((firstChasterUpdateDone && elapsed > BOOT_SCREEN_MIN_MS)
        || waitingForAuth              // the auth URL has to be displayed
        || elapsed > BOOT_SCREEN_MAX_MS) {
      bootScreenHold = false;
      changeModeDisplay(true);  // single full refresh to remove the boot screen
    }
  }
  DateTime now = getTime();
  unsigned long timeNow = now.secondstime();
  unsigned long millisNow = millis();
  esp_task_wdt_reset();  // Feed the watchdog

  // Check if auth callback has completed or timed out
  if (waitingForAuth) {
    if (auth.accessToken != "" || auth.refreshToken != "") {
      waitingForAuth = false;
      authTimer = 0;
      if (auth.refreshToken != "") {
        saveRefreshTokenIfChanged();
        setMessage("");
      }
    } else if (millis() - authTimer > 600000) {  // 10 minutes timeout
      waitingForAuth = false;
      authTimer = 0;
      setMessage("Auth timeout - retry");
    }
  }

  if (millis() - lasthourCheck >= 3600000UL || lastyear != now.year()) {
    lasthourCheck = millis();
    lastyear = now.year();
    if (rtcFound && WiFi.status() == WL_CONNECTED) {
      if (firstRun == 0) {
        adjustNTP();
      } else {
        firstRun = 0;
      }
    }
    summerTime(now);
    changeModeDisplay(true);
  }
  if (millis() - lastminuteCheck >= 60000UL) {
    lastminuteCheck = millis();
    LOGLN("New minute");
    summerTime(now);  // cheap, so the summer/winter time switch is applied within a minute
    if (!wifiConnected) {
      if (WiFi.status() == WL_CONNECTED) {
        wifiConnected = true;
        LOG("Wifi Now Connected: ");
        LOGLN(WiFi.localIP());
        if (auth.refreshToken == "") {
          doChasterAuth();
        }
      } else if (nowifi_count > 15) {
        LOG("Restart ESP");
        delay(500);
        ESP.restart();
      } else {
        nowifi_count++;
      }
    }

    if (WiFi.status() != WL_CONNECTED) {
      wifiConnected = false;
      changeModeDisplay();
      LOGLN(FPSTR(MSG_WIFI_NOT_CONNECTED));
      reconnect();
    } else {
      wifiConnected = true;
      if (needAdjust == 1 && rtcFound) {
        adjustNTP();
      }
    }
  }

  // Requests received by the web server
  if (restartRequested) {
    delay(500);  // let the HTTP answer leave
    ESP.restart();
  }
  if (refreshScreenRequested) {
    refreshScreenRequested = false;
    changeModeDisplay(true);
  }
  if (authRefusedWhileLocked) {
    authRefusedWhileLocked = false;
    setMessage("Cannot re-authenticate while locked", true);
  }
  if (cclient.hasPendingAuthCode()) {
    esp_task_wdt_reset();
    cclient.exchangePendingAuthCode(&auth);
    saveRefreshTokenIfChanged();
  }

  if (newLockRequested) {
    String newSharedLock = requestedSharedLock;
    String newSharedLockPwd = requestedSharedLockPwd;
    newLockRequested = false;
    if (lockMode == FREE) {
      setMessage("Creating new Chaster.app Lock", true);
      lockCode = cclient.newlock(&data, &auth, newSharedLock, newSharedLockPwd);
      if (lockCode != "") {
        preferences.putString("lockCode", lockCode);
        LOGLN("New lock created");
        changeMode(LOCKED, false);
        updateInterval = 0;  // refresh the lock state right away
        lockCreationMessage = "";
        lockCreationStatus = OP_OK;
      } else {
        lockCreationMessage = "Lock creation failed";
        lockCreationStatus = OP_ERROR;
        setMessage("Failed to create new Chaster.app Lock", true);
      }
    } else {
      lockCreationMessage = "The box is not free";
      lockCreationStatus = OP_ERROR;
    }
  }

  if (selfLockRequested) {
    String templateId = requestedSelfLockTemplate;
    uint32_t duration = requestedSelfLockDuration;
    bool offer = requestedSelfLockOffer;
    String keyholder = requestedSelfLockKeyholder;
    String permissions = requestedSelfLockPermissions;
    selfLockRequested = false;
    if (lockMode == FREE) {
      setMessage("Creating new Chaster.app Lock", true);
      String lockId, error;
      String code = cclient.selfLock(&auth, templateId, duration, permissions, lockId, error);
      if (code != "") {
        // Also stored when the result is uncertain (no answer): the next /locks
        // update decides whether the box is locked.
        lockCode = code;
        preferences.putString("lockCode", lockCode);
        updateInterval = 0;  // refresh the lock state right away
      }
      if (code != "" && error == "") {
        LOGLN("New self-lock created");
        changeMode(LOCKED, false);
        lockCreationMessage = "";
        lockCreationStatus = OP_OK;
        if (offer) {
          keyholderOfferStatus = OP_PENDING;
          String offerError;
          if (cclient.offerToKeyholder(&auth, lockId, keyholder, offerError)) {
            keyholderOfferMessage = "";
            keyholderOfferStatus = OP_OK;
          } else {
            keyholderOfferMessage = offerError;
            keyholderOfferStatus = OP_ERROR;
            setMessage("Keyholder offer failed", true);
          }
        }
      } else {
        lockCreationMessage = error;
        lockCreationStatus = OP_ERROR;
        if (offer) {
          keyholderOfferMessage = "Not sent: lock creation failed";
          keyholderOfferStatus = OP_ERROR;
        }
        setMessage("Failed to create new Chaster.app Lock", true);
      }
    } else {
      lockCreationMessage = "The box is not free";
      lockCreationStatus = OP_ERROR;
    }
  }

  if (offerRequested) {
    String keyholder = requestedOfferKeyholder;
    offerRequested = false;
    if (!data.isLockActive || lockMode == FREE) {
      keyholderOfferMessage = "No active lock";
      keyholderOfferStatus = OP_ERROR;
    } else if (data.keyholder != "") {
      keyholderOfferMessage = "The lock already has a keyholder";
      keyholderOfferStatus = OP_ERROR;
    } else {
      String offerError;
      if (cclient.offerToKeyholder(&auth, data.lockId, keyholder, offerError)) {
        keyholderOfferMessage = "";
        keyholderOfferStatus = OP_OK;
      } else {
        keyholderOfferMessage = offerError;
        keyholderOfferStatus = OP_ERROR;
        setMessage("Keyholder offer failed", true);
      }
    }
  }

  if (configUpdateRequested) {
    if (pendingCfgSetKeyholder) {
      cfgKeyholder = pendingCfgKeyholder;
      preferences.putString("cfgKeyholder", cfgKeyholder);
    }
    if (pendingCfgSetPermissions) {
      cfgPermissions = pendingCfgPermissions;
      preferences.putString("cfgPermissions", cfgPermissions);
    }
    configUpdateRequested = false;
  }

  if (millisNow - lastUpdate >= updateInterval) {
    if (auth.accessToken == "") {
      LOGLN("need token refresh");
      doChasterAuth();
      lastUpdate = millisNow;
      updateInterval = 5000;
    } else {
      LOGLN("update");
      int ret = cclient.update(&data, &auth);
      lastUpdate = millisNow;
      lastUpdateHttpCode = ret;
      DateTime updatedAt = getTime();
      lastUpdateAtMs = updatedAt.year() >= 2022 ? (uint64_t)updatedAt.unixtime() * 1000ULL : 0;
      if (lidOpen || !data.isLockActive || !data.locked) {
        updateInterval = 30000;  // nothing urgent: slower polling
      } else {
        updateInterval = 5000;
      }
      if (ret == 401) {
        LOGLN("Token expired");
        auth.accessToken = "";
      } else {
        LOGLN("update return code: " + String(ret));
        if (ret == 200) {
          firstChasterUpdateDone = true;
          cclient.updateHabits(&data, &auth);  // before the wheel: sets wheelPending
          cclient.updateLastWheelResult(&data, &auth);
        }
        updateChasterState(now);
      }
    }
  }

  // Templates offered for a self-lock: only useful while the box is free
  if (lockMode == FREE && firstChasterUpdateDone && auth.accessToken != ""
      && millis() - lastSharedLocksFetch >= sharedLocksInterval) {
    lastSharedLocksFetch = millis();
    String list;
    int ret = cclient.fetchTaggedSharedLocks(&auth, TEMPLATE_TAG, list);
    if (ret == 200) {
      sharedLocksInterval = SHARED_LOCKS_REFRESH_MS;
      JsonDocument doc;
      DateTime nowUtc = getTime();
      if (nowUtc.year() >= 2022) {
        doc["updatedAt"] = (uint64_t)nowUtc.unixtime() * 1000ULL;
      } else {
        doc["updatedAt"] = nullptr;  // the clock is not set yet
      }
      doc["sharedLocks"] = serialized(list);
      String json;
      serializeJson(doc, json);
      if (webStateMutex != NULL && xSemaphoreTake(webStateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        webSharedLocks = json;
        xSemaphoreGive(webStateMutex);
      }
    } else {
      LOGF("Shared locks refresh failed: %d\n", ret);
      sharedLocksInterval = SHARED_LOCKS_RETRY_MS;
      if (ret == 401) {
        auth.accessToken = "";
      }
    }
  }

  if (lockMode == FREE || lockMode == ONCE) {
    debouncer.update();      // Update the Bounce instance
    if (debouncer.fell()) {  // Call code if button transitions from HIGH to LOW
      unlock();
    }
  } else if (lockMode == LOCKED && data.canBeUnlocked && data.extensionsAllowUnlocking) {
    debouncer.update();
    if(debouncer.read() == LOW && debouncer.currentDuration() > 3000) {
      setMessage("Unlocking Chaster.app Lock", true);
      if (cclient.unlock(&data, &auth)) {
        unlock();
      } else {
        digitalWrite(LEDPIN, HIGH);
        delay(500);
        digitalWrite(LEDPIN, LOW);
      }
    }
  } else if (lockMode == LOCKED && data.canOpen) {
    debouncer.update();
    if(debouncer.read() == LOW && debouncer.currentDuration() > 3000) {
      setMessage("Unlocking Hygiene Opening on Chaster.app", true);
      if (cclient.temporaryOpen(&data, &auth)) {
        unlock();
      } else {
        setMessage("Failed to unlock on Chaster.app", true);
      }
    }
  }

  debouncerLid.update();      // Update the Bounce instance
  if (debouncerLid.fell()) {  // Call code if button transitions from HIGH to LOW
    LOGLN("Lid Closed");
    blinkOpen=false;
    lidOpen = false;
    if (data.isLockActive && data.hygieneOpenAllowed == 1) {
      setMessage("Relocking Chaster.app", true);
      data.hygieneOpenAllowed = 0;
      lockCode = cclient.relock(&data, &auth);
      if (lockCode != "") {
        preferences.putString("lockCode", lockCode);
        LOGLN("Hygiene opening finished, new combination set");
        changeMode(LOCKED, false);

      } else {
        LOGLN("Failed to relock");
        setMessage("Failed to relock", false);
      }
    }
  }
  if (debouncerLid.rose()) {  // Call code if button transitions from LOW to HIGH
    LOGLN("Lid Opened");
    lidOpen = true;
    if (lockMode == ONCE) {
      changeMode(LOCKED);
    }
  }

  if (lidOpen && lockMode != FREE && lockMode != ONCE) {
    blinkOpen=true;
  } else if (lidOpen && lockMode == ONCE) {
    changeMode(LOCKED);
  }

  if (blinkOpen == true) {
    if (ledOn && (millisNow - lastBlinkOpen > timeBlinkOpenOn)) {
      //Serial.println("blink");
      lastBlinkOpen = millisNow;
      digitalWrite(LEDPIN, LOW);
      ledOn = false;
     } else if (!ledOn && (millisNow - lastBlinkOpen > timeBlinkOpenOff)) {
      lastBlinkOpen = millisNow;
      digitalWrite(LEDPIN, HIGH);
      ledOn = true;
    }
  } else if (unlockAuthorizedLed) {
    //Serial.print(".");
    if (timeBlink < millisNow - lastBlink) {
      //Serial.println("blink");
      lastBlink = millisNow;
      if (ledOn) {
        digitalWrite(LEDPIN, LOW);
        ledOn = false;
      } else {
        digitalWrite(LEDPIN, HIGH);
        ledOn = true;
      }
    }
  } else {
    if (ledOn) {
      digitalWrite(LEDPIN, LOW);
      ledOn = false;
    }
  }

  if (millisNow - lastTouchCheck > 10000UL) {

    lastTouchCheck = millisNow;
    int touchpin_val = touchRead(TOUCHPIN);
    LOG("touch ");
    LOGLN(touchpin_val);
    if (touchpin_val < 20) {
      if (!keyInBox) {
        keyInBox = true;
      }
    } else {
      if (keyInBox) {
        keyInBox = false;
      }
    }
  }

  if (millis() - lastWebStateUpdate >= 500) {
    lastWebStateUpdate = millis();
    publishWebState();
  }

  if (getVerificationPicture && millisNow - downloadPictureRequestedAt >= DOWNLOAD_PICTURE_DELAY_MS) {
    if (lockMode == FREE) {
      // No picture while the box is free (e.g. a lock unlocked but not archived yet)
      LOGLN("Box is free: verification picture not fetched");
      hasPicture = false;
    } else if (cclient.getLastVerificationPicture(&data, &auth)) {
      LOGLN("Verification picture saved");
      hasPicture = true;
    } else {
      LOGLN("Failed to get verification picture");
      hasPicture = false;
    }
    getVerificationPicture = false;
  }

  // Free the JSON document between loop iterations (ArduinoJson v7 frees memory on clear())
  cclient.releaseMemory();
}
