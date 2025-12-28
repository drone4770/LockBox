#include <Bounce2.h>  // Bounce library makes button change detection easy
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include "RTClib.h"
#include "time.h"
#include "SPIFFS.h"
//#include <SD.h>
#include <ESPmDNS.h>

//#include <Adafruit_GFX.h>

#include "Chasterclient.h"
#include "ChasterData.h"

#include "lockbox.h"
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


#define COUNTDOWN 5
#define INCREMENT 60 * 1000

#define BUTTON_PIN 18
#define LID_PIN 15
#define TOUCHPIN 10

#define DISPLAY_DEBUG 0

// ESP32 settings

#define SRAM_CS 32
#define LEDPIN 17

#define FILE_NAME "/logfile.txt"

//std::mutex file_mutex;

unsigned long timer = 10000;     // timer for screen shutdown when paused
unsigned long timerMsg = 20000;  // timer for screen shutdown when no message is received

// Set web server port number to 80
AsyncWebServer server(80);
// Variable to store the HTTP request
String header;
// Assign output variables to GPIO pins
const int outputrelay = 16;

unsigned long startTimer;
unsigned long timerDuration = 0;
unsigned long remainingTime = 0;
unsigned long lastPrint = ULONG_MAX;
unsigned long buttonTimer = 0;
unsigned long lastTimerChange;

Bounce debouncer = Bounce();     // Instantiate a Bounce object
Bounce debouncerLid = Bounce();  // Instantiate a Bounce object

boolean unlockAuthorizedLed = false;
boolean ledOn = false;
boolean lockOpen = false;
boolean unlockOnce = true;
unsigned long unlockTimer = 0;
String securitypin;
unsigned long timeBlink = 1000;
unsigned long timeFastBlink = 300;
unsigned long lastBlink = millis();
unsigned long lastUpdate = millis();
boolean lidOpen = false;
int rtcFound = 0;
int needAdjust = 0;
const long gmtOffset_sec = 0;
const int daylightOffset_sec = 0;
char *ntpServerValue = "pool.ntp.org";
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
ChasterClient cclient = ChasterClient();
String lockCode;
String lastHOT;
boolean lastCanOpen = false;
boolean getVerificationPicture = false;
boolean hasPicture = false;
boolean wasVerify = false;
unsigned long downloadPictureTimer = 0;


String chasterMessage = "";
uint8_t nowifi_count = 0;
String lastTimeSpent = "";
String lastTaskList = "";

String newSharedLock = "";
String newSharedLockPwd = "";

bool sdinit = false;

File myFile;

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
    remain = "Ready to unlock";
  } else if (data.isLockActive && data.frozen && data.frozenAt < data.endDateTime && data.displayRemainingTime) {
    TimeSpan ts = data.endDateTime - data.frozenAt;
    if (ts.days() == 0) {
      String h = ts.hours() > 9 ? String(ts.hours()) : "0" + String(ts.hours());
      String m = ts.minutes() > 9 ? String(ts.minutes()) : "0" + String(ts.minutes());
      remain = "Frozen on " + h + "h" + m;
    } else {
      String h = ts.hours() > 9 ? String(ts.hours()) : "0" + String(ts.hours());
      remain = "Frozen on " + String(ts.days()) + "d " + h + "h";
    }
    remain += " (" + String(data.endDateStr) + ")";
  } else if (data.isLockActive && now < data.endDateTime && data.displayRemainingTime) {
    TimeSpan ts = data.endDateTime - now;
    if (ts.days() == 0) {
      String h = ts.hours() > 9 ? String(ts.hours()) : "0" + String(ts.hours());
      String m = ts.minutes() > 9 ? String(ts.minutes()) : "0" + String(ts.minutes());
      remain = h + "h" + m + " until end. ";
    } else {
      String h = ts.hours() > 9 ? String(ts.hours()) : "0" + String(ts.hours());
      remain = String(ts.days()) + "d " + h + "h until end. ";
    }
    remain += "(" + String(data.endDateStr) + ")";
  } else if (data.isLockActive && !data.displayRemainingTime) {
    remain = "??d ??h?? (Timer hidden";
    if (data.frozen ) {
      remain += " and frozen";
    }
    remain += ")";
  } else if (data.isLockActive && !data.extensionsAllowUnlocking) {
    remain = "Missing actions to unlock";
  }
  Serial.print("remain: ");
  Serial.println(remain);
  return remain;
}

String currentTimeString() {
  TimeSpan ts = TimeSpan(0, data.gmtplus, 0, 0);
  DateTime now = getTime() + ts;
  String M = now.month() > 9 ? String(now.month()) : "0" + String(now.month());
  String D = now.day() > 9 ? String(now.day()) : "0" + String(now.day());
  String h = now.hour() > 9 ? String(now.hour()) : "0" + String(now.hour());
  String m = now.minute() > 9 ? String(now.minute()) : "0" + String(now.minute());
  return D + "." + M + "." + String(now.year()) + " " + h + ":" + m;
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
  }
}

String timeSpent () {
  if (data.isLockActive && data.totalDuration > 0) {
    int m = (data.totalDuration / (60 * 1000)) % 60;
    int h = (data.totalDuration / (3600 * 1000)) % 24;
    int d = (data.totalDuration / (24 * 3600 * 1000));
    String spent = "Locked for ";
    if (d > 0) spent += String(d) + "d ";
    spent += String(h) + "h";
    if (d == 0) spent += m > 9 ? String(m) : "0" + String(m);
    return spent;
  }
  return "";
}

String taskList (DateTime now) {
  String list = "";
  Serial.println("Year open " + String(data.nextOpening.year()));
  if (data.isLockActive) {
    if (data.canOpen) {
      list += "- Hygiene opening allowed.\n";
    } else if (data.nextOpening.year() > 2020) {
      TimeSpan ts = data.nextOpening - getTime();
      list += "- Next Hygiene Opening possible in ";
      if (ts.days() == 0) {
        String h = ts.hours() > 9 ? String(ts.hours()) : "0" + String(ts.hours());
        String m = ts.minutes() > 9 ? String(ts.minutes()) : "0" + String(ts.minutes());
        list += h + "h " + m + "min \n";
      } else {
        String h = ts.hours() > 9 ? String(ts.hours()) : "0" + String(ts.hours());
        list += String(ts.days()) + "d " + h + "h \n";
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
  drawString(EPD_WIDTH-10, 10, "Last updated: " + currentTimeString() , RIGHT);
  if (data.isLockActive) {
    drawString(EPD_WIDTH-10, 40, "Locked User: " + data.wearer , RIGHT);
    drawString(EPD_WIDTH-10, 70, lastTimeSpent , RIGHT);
  }
  setFont(OpenSans18B);
  drawString(10, 105, lastRemainString, LEFT);
  setFont(OpenSans18B);
  if (data.isLockActive) {
    if (data.keyholder != "") {
      drawString(10, 155, "Locked by " + data.keyholder, LEFT);
    } else {
      drawString(10, 155, "Self Locked", LEFT);
    }
  }
  if (message != "") {
    setFont(OpenSans18B);
    drawString(10, 210, message, LEFT);
  } else if (data.isLockActive && data.title != "") {
    setFont(OpenSans18);
    drawString(10, 220, "Lock title: " + data.title, LEFT);
  }

  if (lidOpen && lockMode != FREE && lockMode != ONCE) {
    setFont(OpenSans48B);
    drawString(10, 280, "PLEASE CLOSE LID!!", LEFT);
    if (data.hygieneOpenAllowed == 1) {
      setFont(OpenSans32B);
      drawString(10, 390, lastHOT, LEFT);
    }
  } else if (data.isLockActive && data.toVerify) {
    setFont(OpenSans32B);
    drawString(10, 270, "Verification code:", LEFT);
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
  Serial.println("changeMode(" + String(mode) + ")");
  if (lockMode != mode) {
    lockMode = mode;
    if (lockMode > 1) {
      unlockAuthorizedLed = false;
    }
    preferences.putChar("lockmode", (uint8_t)mode);
    Serial.println("Status: " + modeString());
    if (updateDisplay) changeModeDisplay();
  }
}



void doChasterAuth() {
  String code = "";
  String grantType = "";
  if (auth.refreshToken == "") {
    Serial.println("No refresh token found. Requesting through browser");


    Serial.println(String("Open browser at http:///") + HOSTNAME + String(".local\n"));

      setMessage(String("connect to \nhttp://") + HOSTNAME + String(".local/auth"), false);

    while (auth.accessToken == "" && auth.refreshToken == "") {
      delay(500);
    }
    if (auth.refreshToken != "") {
      Serial.println("Saving refresh token in preferences");
      preferences.putString("cRefreshToken", auth.refreshToken);
      setMessage("");
    }
  } else {
    Serial.println("Using refresh token found in preferences");
    code = auth.refreshToken;
    grantType = "refresh_token";
    int tokenRet = cclient.getToken(&auth, grantType, code);
    Serial.printf("Refresh token: %s\nAccess Token: %s\n", auth.refreshToken.c_str(), auth.accessToken.c_str());
  }
}


void unlock() {
  Serial.println("Unlock");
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
  TimeSpan ts = now - data.openedAtDateTime;
  int32_t diff = data.openingTime - ts.totalseconds();
  String line2;
  if (diff <= 0) {
    line2 = "TOO LATE !";
  } else {
    TimeSpan ts2 = TimeSpan(diff);
    String m = ts2.minutes() > 9 ? String(ts2.minutes()) : "0" + String(ts2.minutes());
    String h = ts2.hours() > 0 ? String(ts2.hours()) + "h " : "";
    line2 = h + m + "min" + " REMAINING!!";
  }
  return line2;
}

void updateChasterState(DateTime now) {
  Serial.println("updateChasterState");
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
  Serial.println("startScreen()");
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
    Serial.println("Attempting WiFi reconnect");
    WiFi.disconnect();
    WiFi.begin(wifissid, wifipassword);
    while (WiFi.status() != WL_CONNECTED) {
      delay(500);
      if (++tries > 5) break;
    }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("WiFi reconnected");
      lastRemainString = "Wifi Reconnected";
      wifiConnected = true;
    } else {
      Serial.println("Wifi Not Connectd");
    }
  }
}

void startWifi() {
  Serial.println("startWifi");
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
    drawString(20, 120, "Wifi Connected.", LEFT);
    String ip = WiFi.localIP().toString();
    drawString(20, 180, "IP Address: " + ip , LEFT);
    wifiConnected = true;
  } else {
    drawString(20, 120, "Wifi NOT Connected.", LEFT);
  }
  epd_update();
  epd_poweroff();
}

void setup() {
  Serial.begin(115200);
  Serial.println("setup");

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
      cclient.chasterAuth(request);
    });
  server.on("/callback", HTTP_GET, [](AsyncWebServerRequest *request) {
      cclient.chasterAuthCallback(&auth, request);
    });

  server.on("/chasterLock", HTTP_GET, [](AsyncWebServerRequest *request) {
      Serial.println("Web server got request for /chasterLock");
      if (lockMode != LOCKED) {
        if (request->hasParam("sharedlock")) {
          newSharedLock = request->getParam("sharedlock")->value();
        } else {
          request->send(400, "text/plain", "Bad Request");
          return;
        }
        if (request->hasParam("password")) {
          newSharedLockPwd = request->getParam("password")->value();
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

  Serial.println("Setup finished");
  changeModeDisplay();

  getVerificationPicture = true;
  downloadPictureTimer = millis() + 30000;
}

void loop() {
  DateTime now = getTime();
  unsigned long timeNow = now.secondstime();
  unsigned long millisNow = millis();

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
      Serial.println("Wifi NOT Connected");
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
    digitalWrite(LEDPIN, LOW);
    lidOpen = false;
    if (data.isLockActive && data.hygieneOpenAllowed == 1) {
      setMessage("Relocking Chaster.app", false);
      data.hygieneOpenAllowed = 0;
      lockCode = cclient.relock(&data, &auth);
      if (lockCode != "") {
        preferences.putString("lockCode", lockCode);
        Serial.println("Hygiene opening finished with code " + lockCode);
        changeMode(LOCKED, false);
        if (data.verificationPossible) {
          setMessage("Triggering verification picture on Chaster.app", false);
          if (!cclient.triggerVerify(&data, &auth)) {
            setMessage("Failed to trigger verification", true);
          }
          lastUpdate = millis();
        }
        message = "";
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
    digitalWrite(LEDPIN, HIGH);
  } else if (lidOpen && lockMode == ONCE) {
    changeMode(LOCKED);
  }

  if (unlockAuthorizedLed) {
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
