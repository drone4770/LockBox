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

//#include <Adafruit_GFX.h>

#include "Chasterclient.h"
#include "ChasterData.h"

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

// serial debug, need BOOT button access to flash if set to 1
#define DEBUG 0

#define DISPLAY_DEBUG 0

// Debug logging macros - use LOG/LOGLN/LOGF instead of Serial.print/Serial.println/Serial.printf
#define LOG(x)       do { if (DEBUG) Serial.print(x); } while(0)
#define LOGLN(x)     do { if (DEBUG) Serial.println(x); } while(0)
#define LOGF(fmt, ...) do { if (DEBUG) Serial.printf(fmt, ##__VA_ARGS__); } while(0)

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
unsigned long lastUpdate = millis();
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
ChasterData data;
ChasterClient cclient;
String lockCode = "";
String lastHOT = "";
boolean lastCanOpen = false;
boolean getVerificationPicture = false;
boolean hasPicture = false;
boolean wasVerify = false;
unsigned long downloadPictureTimer = 0;
unsigned long authTimer = 0;
boolean waitingForAuth = false;

String chasterMessage = "";
uint8_t nowifi_count = 0;
String lastTimeSpent = "";
String lastTaskList = "";

String newSharedLock = "";
String newSharedLockPwd = "";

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
    Serial.println("Failed to obtain time");
  }
  Serial.print("Time Adjust: ");
  Serial.println(&nowntp, "%A, %B %d %Y %H:%M:%S");
  Serial.print("nowntp.tm_year:");
  Serial.println(nowntp.tm_year);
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
      Serial.println("Failed to obtain time");
      now = DateTime(2000, 1, 1, 0, 0, 0);
    } else {
      now = DateTime(nowntp.tm_year - 100, nowntp.tm_mon + 1, nowntp.tm_mday, nowntp.tm_hour, nowntp.tm_min, nowntp.tm_sec);
    }
  } else {
    now = DateTime(2000, 1, 1, 0, 0, 0);
  }
  return now;
}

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
  DateTime start_dst = DateTime(now.year(), 3, last_sunday_march, 3, 0, 0);
  DateTime end_dst = DateTime(now.year(), 10, last_sunday_october, 3, 0, 0);
  if (now >= start_dst && now <= end_dst) {
    data.gmtplus = 2;
  } else {
    data.gmtplus = 1;
  }
  Serial.println("gmtplus " + String(data.gmtplus));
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
    char newEndStr[23];
    sprintf(newEndStr, "%s %02d.%02d.%4d at ~%02dh", cclient.dowString(ne.dayOfTheWeek()).c_str(), ne.day(), ne.month(), ne.year(), ne.hour());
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

String taskList (DateTime now) {
  String list;
  list.reserve(256);
  LOGF("Year open %d", data.nextOpening.year());
  if (data.isLockActive) {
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
  }
  return list;
}


void changeModeDisplay(boolean fullClear = false) {
  epd_poweron();
  readBat();
  clearFB(fullClear);

  setFont(OpenSans48B);
  drawString(10, 10, lastModeString, LEFT);
  setFont(OpenSans12);
  drawString(EPD_WIDTH-10, 10, String(FPSTR(MSG_LAST_UPDATED)) + currentTimeString() , RIGHT);
  if (data.isLockActive) {
    drawString(EPD_WIDTH-10, 40, String(FPSTR(MSG_LOCKED_USER)) + data.wearer , RIGHT);
    drawString(EPD_WIDTH-10, 70, lastTimeSpent , RIGHT);
  }
  setFont(OpenSans18B);
  drawString(10, 105, lastRemainString, LEFT);
  setFont(OpenSans18B);
  if (data.isLockActive) {
    if (data.keyholder != "") {
      drawString(10, 155, String(FPSTR(MSG_LOCKED_BY)) + data.keyholder, LEFT);
    } else {
      drawString(10, 155, FPSTR(MSG_SELF_LOCKED), LEFT);
    }
  } else {
    hasPicture = false;
  }
  if (message != "") {
    setFont(OpenSans18B);
    drawString(10, 210, message, LEFT);
  } else if (data.isLockActive && data.title != "") {
    setFont(OpenSans18);
    drawString(10, 220, String(FPSTR(MSG_LOCK_TITLE)) + data.title, LEFT);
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
    drawString(10, 270, FPSTR(MSG_VERIFICATION_CODE), LEFT);
    setFont(OpenSans96B);
    drawString(EPD_WIDTH/2, 370, data.verificationCode, CENTER);
  } else if (!wifiConnected) {
    setFont(OpenSans24B);
    drawString(10, 260, wl_status_to_string(WiFi.status()), LEFT);
  } else {
    drawRect(10,280, EPD_WIDTH-20, EPD_HEIGHT-290, Black);
    setFont(OpenSans18);
    drawString(20, 290, lastTaskList, LEFT);
  }
  setFont(OpenSans12);
  drawBat(EPD_WIDTH-40, EPD_HEIGHT - 70, 50);
  drawString(EPD_WIDTH - 55, EPD_HEIGHT- 35, String(batteryPct) + "% - " + String(batteryVolt) + "V", RIGHT);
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
    if (updateDisplay) changeModeDisplay();
  }
}



void doChasterAuth() {
  String code = "";
  String grantType = "";
  if (auth.refreshToken == "") {
    if (!waitingForAuth) {
      LOGLN("No refresh token found. Requesting through browser");
      LOGF("Open browser at http://%s.local\n", HOSTNAME);
      setMessage(String("connect to \nhttp://") + HOSTNAME + String(".local/auth"), false);
      waitingForAuth = true;
      authTimer = millis();
    }
  } else {
    LOGLN("Using refresh token found in preferences");
    code = auth.refreshToken;
    grantType = "refresh_token";
    int tokenRet = cclient.getToken(&auth, grantType, code);
    LOGF("Refresh token: %s\nAccess Token: %s\n", auth.refreshToken.c_str(), auth.accessToken.c_str());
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
    downloadPictureTimer = millis() + 30000;
  }
}

void startScreen() {
  LOGLN("startScreen()");
  displayInit();

  Serial.print("EPD_WIDTH: ");
  Serial.println(EPD_WIDTH);
  Serial.print("EPD_HEIGHT: ");
  Serial.println(EPD_HEIGHT);

  Serial.println("ePaper display initialized");

  epd_poweron();
  epd_clear();
  setFont(OpenSans24B);
  drawString(20, 20, "LockBox 2", LEFT);
  setFont(OpenSans12);
  drawString(20, 80, "* v0.1 *", LEFT);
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

void startWifi() {
  LOGLN("startWifi");
  int tries = 0;
  wifiConnected = false;
  WiFi.begin(wifissid, wifipassword);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    if (++tries > 5) break;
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

void setup() {
#if DEBUG
  Serial.begin(115200);
  Serial.println("setup");
#endif

  if (!rtc.begin()) {
    Serial.println("Couldn't find RTC");
    Serial.flush();
    needAdjust = 0;
  } else {
    rtcFound = 1;
  }

  if (rtcFound && rtc.lostPower()) {
    Serial.println("RTC lost power, let's set the time!");
    needAdjust = 1;
  }

  DateTime now = getTime();
  summerTime(now);

  Serial.print("now.year(): ");
  Serial.println(now.year());
  if (rtcFound && now.year() < 2022 || now.year() > 2069) {
    needAdjust = 1;
  }

  preferences.begin("lockbox", false);
  message = preferences.getString("message", "");
  lockMode = (lockModeType)preferences.getChar("lockmode", 0);
  chasterLock = preferences.getString("chasterLock", "");
  auth.refreshToken = preferences.getString("cRefreshToken", "");
  lockCode = preferences.getString("lockCode", "");

  // Reserve space for strings to prevent heap fragmentation
  message.reserve(256);
  lastTimeSpent.reserve(128);
  lastTaskList.reserve(512);
  lastRemainString.reserve(256);
  lastModeString.reserve(64);
  data.homeActions.reserve(512);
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
  Serial.print("Initial Status: ");
  Serial.println(modeString());

  //for wifi test
  pinMode(outputrelay, OUTPUT);
  // Set outputs to LOW
  digitalWrite(outputrelay, HIGH);

  startScreen();


  startWifi();
  Serial.println("Wifi started");

  configTime(gmtOffset_sec, daylightOffset_sec, ntpServerValue);
  Serial.println("time configured");

  if (!MDNS.begin(HOSTNAME)) {
    Serial.println("Error starting mDNS");
    return;
  }
  Serial.println("MDNS Started");

  MDNS.addService("http", "tcp", 80);

  Serial.println("added MDNS port 80");


  if (!SPIFFS.begin(true)) {
    Serial.println("An Error has occurred while mounting SPIFFS");
    return;
  }

  Serial.println("SPIFFS Started");

  Serial.println("RefreshToken from memory: " + auth.refreshToken);

  // Route for root / web page
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/index.html", String(), false, processor);
    });
  server.on("/index.html", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/index.html", String(), false, processor);
    });
  server.on("/lockbox.js", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/lockbox.js", String(), false, processor);
    });
  server.on("/lockbox.css", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(SPIFFS, "/lockbox.css", String(), false, processor);
    });
  server.on("/verificationpicture", HTTP_GET, [](AsyncWebServerRequest *request) {
      if (hasPicture && data.isLockActive) {
        request->redirect(data.lastVerificationImage);
      } else {
        request->send(SPIFFS, "/pixel.png", "image/png");
      }
    });
  server.on("/screenimage", HTTP_GET, [](AsyncWebServerRequest *request) {
      AsyncWebServerResponse *response = request->beginResponse_P(200, "image/x-icon", getImageBits(), EPD_WIDTH * EPD_HEIGHT / 16);
      request->send(response);
    });

  server.on("/restart", HTTP_GET, [](AsyncWebServerRequest *request) {
      Serial.println("Web server got request for /restart");
      request->send(200, "text/plain", "restart");
      delay(500);
      ESP.restart();
    });

  server.on("/isAlive", HTTP_GET, [](AsyncWebServerRequest *request) {
      Serial.println("Web server got request for /isAlive");
      request->send(200, "text/plain", getStateString());
    });

  server.on("/getState", HTTP_GET, [](AsyncWebServerRequest *request) {
      //Serial.println("Web server got request for /getState");
      request->send(200, "text/plain", getStateString());
    });
  server.on("/refreshScreen", HTTP_GET, [](AsyncWebServerRequest *request) {
      //Serial.println("Web server got request for /getState");
      changeModeDisplay(true);
      request->send(200, "text/plain", getStateString());
    });

  server.on("/downloadVerificationPicture", HTTP_GET, [](AsyncWebServerRequest *request) {
      //Serial.println("Web server got request for /getState");
      getVerificationPicture = true;
      request->send(200, "text/plain", getStateString());
    });

  server.on("/auth", HTTP_GET, [](AsyncWebServerRequest *request) {
      preferences.putString("cRefreshToken", "");
      if (lockMode != LOCKED || waitingForAuth) {
        cclient.chasterAuth(request);
      } else {
        setMessage("Cannot re-authenticate while locked", true);
      }
    });
  server.on("/callback", HTTP_GET, [](AsyncWebServerRequest *request) {
      cclient.chasterAuthCallback(&auth, request);
    });

  server.on("/chasterLock", HTTP_GET, [](AsyncWebServerRequest *request) {
      Serial.println("Web server got request for /chasterLock");
      if (lockMode != LOCKED) {
        if (request->hasParam("sharedlock")) {
          newSharedLock = request->getParam("sharedlock")->value();
          // Validate input length
          if (newSharedLock.length() == 0 || newSharedLock.length() > 64) {
            request->send(400, "text/plain", "Invalid sharedlock");
            return;
          }
        } else {
          request->send(400, "text/plain", "Bad Request");
          return;
        }
        if (request->hasParam("password")) {
          newSharedLockPwd = request->getParam("password")->value();
          // Validate password length
          if (newSharedLockPwd.length() > 64) {
            request->send(400, "text/plain", "Invalid password");
            return;
          }
        } else {
          newSharedLockPwd = "";
        }
        request->send(200, "text/plain", "Locked");
      } else {
        request->send(500, "text/plain", "Already locked");
      }
    });

  Serial.println("Web routes defined");

  // Start server
  server.begin();

  Serial.println("Server started");

  // Initialize watchdog timer (30 seconds)
  esp_task_wdt_init(30, true);
  esp_task_wdt_add(NULL);

  Serial.println("Setup finished");
  changeModeDisplay();

  getVerificationPicture = true;
  downloadPictureTimer = millis() + 30000;
}

void loop() {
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
        Serial.println("Saving refresh token in preferences");
        preferences.putString("cRefreshToken", auth.refreshToken);
        setMessage("");
      }
    } else if (millis() - authTimer > 600000) {  // 10 minutes timeout
      waitingForAuth = false;
      authTimer = 0;
      setMessage("Auth timeout - retry");
    }
  }

  if (millis() > lasthourCheck + 60*60*1000 || lastyear != now.year()) {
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
  if (millis() > lastminuteCheck + 60000) {
    lastminuteCheck = millis();
    Serial.println("New minute");
    if (!wifiConnected) {
      if (WiFi.status() == WL_CONNECTED) {
        wifiConnected = true;
        Serial.print("Wifi Now Connected: ");
        Serial.println(WiFi.localIP());
        if (auth.refreshToken == "") {
          doChasterAuth();
        }
      } else if (nowifi_count > 15) {
        Serial.print("Restart ESP");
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

  if (newSharedLock != "") {
    if (lockMode == FREE) {
      setMessage("Creating new Chaster.app Lock", true);
      lockCode = cclient.newlock(&data, &auth, newSharedLock, newSharedLockPwd);
      if (lockCode != "") {
        preferences.putString("lockCode", lockCode);
        Serial.println("New lock created with code " + lockCode);
        changeMode(LOCKED, false);
        lastUpdate = 0;
      } else {
        setMessage("Failed to create new Chaster.app Lock", true);
      }
    }
    newSharedLock = "";
  }

  if (lastUpdate + 5000 < millisNow) {
    if (auth.accessToken == "") {
      Serial.println("need token refresh");
      doChasterAuth();
      lastUpdate = millisNow;
    } else {
      Serial.println("update");
      int ret = cclient.update(&data, &auth);
      if (lidOpen || !data.isLockActive || !data.locked) {
        lastUpdate = millisNow + 25000;
      } else {
        lastUpdate = millisNow;
      }
      if (ret == 401) {
        Serial.println("Token expired");
        auth.accessToken = "";
      } else {
        Serial.println("update return code: " + String(ret));
        updateChasterState(now);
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
    Serial.println("Lid Closed");
    blinkOpen=false;
    lidOpen = false;
    if (data.isLockActive && data.hygieneOpenAllowed == 1) {
      setMessage("Relocking Chaster.app", true);
      data.hygieneOpenAllowed = 0;
      lockCode = cclient.relock(&data, &auth);
      if (lockCode != "") {
        preferences.putString("lockCode", lockCode);
        Serial.println("Hygiene opening finished with code " + lockCode);
        changeMode(LOCKED, false);

      } else {
        Serial.println("Failed to relock");
        setMessage("Failed to relock", false);
      }
    }
  }
  if (debouncerLid.rose()) {  // Call code if button transitions from LOW to HIGH
    Serial.println("Lid Opened");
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
    if (ledOn && (timeBlinkOpenOn + lastBlinkOpen < millisNow)) {
      //Serial.println("blink");
      lastBlinkOpen = millisNow;
      digitalWrite(LEDPIN, LOW);
      ledOn = false;
     } else if (!ledOn && (timeBlinkOpenOff + lastBlinkOpen < millisNow)) {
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

  if (lastTouchCheck + 10000 < millisNow) {

    lastTouchCheck = millisNow;
    int touchpin_val = touchRead(TOUCHPIN);
    Serial.print("touch ");
    Serial.println(touchpin_val);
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

  if (getVerificationPicture && downloadPictureTimer < millisNow) {
    if (cclient.getLastVerificationPicture(&data, &auth)) {
      Serial.println("Verification picture saved");
      hasPicture = true;
    } else {
      Serial.println("Failed to get verification picture");
      hasPicture = false;
    }
    getVerificationPicture = false;
  }
}
