#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "chasterClient.h"
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "RTClib.h"
#include "SPIFFS.h"
#include <esp_task_wdt.h>

#include "secrets.h"
#include "debug.h"


#define TASK_TEXT_MAX_LEN 80

// Worst case per request: 5 s connect + 10 s TLS handshake + 10 s read = 25 s,
// below the 60 s task watchdog. The watchdog is fed before each request.
#define HTTP_TIMEOUT_MS 10000
#define CREATE_LOCK_TIMEOUT_MS 30000  // 5 + 10 + 30 = 45 s, below the 60 s watchdog
#define TLS_HANDSHAKE_TIMEOUT_S 10
#define MAX_PICTURE_SIZE (3 * 1024 * 1024)  // verification pictures are kept in PSRAM
#define SELF_LOCK_TIMEZONE "Europe/Zurich"  // browserTimezone of the self-locks (schedules)


// DEBUG and the LOG/LOGLN/LOGF macros are defined in debug.h

//const char *fmtMemCk = "Free: %d\tMaxAlloc: %d\t PSFree: %d\n";
//#define MEMCK Serial.printf(fmtMemCk, ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getFreePsram())



ChasterClient::ChasterClient() : _client(), _http(), _doc() {
  this->authCode = "";
  this->setCallbackHost(String(HOSTNAME) + ".local");
  this->_client.setCACert(root_ca);
  this->_client.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
  this->_http.setConnectTimeout(5000);
}

int ChasterClient::update(ChasterData *data, ChasterAuth *auth) {
  level = 0;
  isDataCall = true;
  isPlaylistsCall = false;
  isUserCall = false;
  currentParent = "";
  String url = "https://api.chaster.app/locks";

  _doc.clear();
  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return 500;
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  int httpCode = _http.GET();

  // SAFETY: only a successful answer may change the lock state. An error body
  // (429, 5xx...) is a JSON object, not an array, and must never be read as
  // "no active lock", which would switch the box to FREE mode.
  if (httpCode != 200) {
    LOGF("GET /locks failed: %d\n", httpCode);
    _http.end();
    return httpCode > 0 ? httpCode : 500;
  }

  // Parse the answer directly from the stream, keeping only the fields used below:
  // no copy of the whole answer in a String, and a much smaller document.
  JsonDocument filter;
  JsonObject f = filter.add<JsonObject>();  // applies to every lock of the array
  for (const char *key : { "status", "title", "_id", "displayRemainingTime", "isFrozen", "frozenAt",
                           "endDate", "canBeUnlocked", "extensionsAllowUnlocking", "totalDuration",
                           "startDate" }) {
    f[key] = true;
  }
  f["sharedLock"]["_id"] = true;
  f["sharedLock"]["name"] = true;
  f["user"]["username"] = true;
  f["keyholder"]["username"] = true;
  JsonObject fha = f["availableHomeActions"].add<JsonObject>();
  for (const char *key : { "slug", "title", "extensionPartyId", "badge" }) {
    fha[key] = true;
  }
  JsonObject fext = f["extensions"].add<JsonObject>();
  for (const char *key : { "slug", "_id", "nbActionsRemaining", "nextActionDate" }) {
    fext[key] = true;
  }
  fext["config"]["openingTime"] = true;
  fext["userData"]["openedAt"] = true;
  fext["userData"]["currentVerificationCode"] = true;
  fext["userData"]["currentTask"] = true;
  f["reasonsPreventingUnlocking"].add<JsonObject>()["reason"] = true;

  DeserializationError err = deserializeJson(_doc, _http.getStream(), DeserializationOption::Filter(filter));
  _http.end();
  if (err) {
    LOGF("deserializeJson() failed: %s", err.c_str());
    return 500;
  }
  if (!_doc.is<JsonArray>()) {
    LOGLN("Unexpected /locks answer: not an array");
    return 500;
  }
  if (_doc.overflowed()) {
    LOGLN("Overflowed");
    if (_doc.as<JsonArray>().size() == 0) {
      return 500;  // truncated answer: do not conclude that there is no lock
    }
  }

  JsonArray array = _doc.as<JsonArray>();
  //Serial.println("Array size: " + String(array.size()));
  if (array.size() > 0) {
    data->isLockActive = true;
    JsonObject obj = array[0].as<JsonObject>();
    if (obj["status"].is<const char *>()) {
      const char *str = obj["status"];
      data->lockedString = String(str);
      LOG(FPSTR(MSG_STATUS));
      LOGLN(data->lockedString);
      if (data->lockedString == "locked") {
        data->locked = true;
      } else {
        data->locked = false;
      }
    }
    if (obj["title"].is<const char *>()) {
      const char *str = obj["title"];
      data->title = String(str);
      //Serial.println("Title: " + data->title);
    } else {
      data->title = "";
    }
    if (obj["_id"].is<const char *>()) {
      const char *str = obj["_id"];
      data->lockId = String(str);
      //Serial.println("LockId: " + data->lockId);
    }

    data->startedAtMs = obj["startDate"].is<const char *>() ? parseIsoDateMs(obj["startDate"]) : 0;

    if (obj["displayRemainingTime"].is<bool>()) {
      data->displayRemainingTime = obj["displayRemainingTime"];
    }
    if (obj["isFrozen"].is<bool>()) {
      data->frozen = obj["isFrozen"];
      if (data->frozen && data->displayRemainingTime && obj["frozenAt"].is<const char *>()) {
        const char *str = obj["frozenAt"];
        int yr, mnth, d, h, m, s, ms;
        sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
        data->frozenAt = DateTime(yr, mnth, d, h, m, s);
      }
    }
    data->hasEndDate = false;
    if (obj["endDate"].is<const char *>()) {
      if (data->displayRemainingTime) {
        data->hasEndDate = true;
        const char *str = obj["endDate"];
        data->endDate = String(str);
        //Serial.println("endDate: " + data->endDate);
        int yr, mnth, d, h, m, s, ms;
        sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
        data->endDateTime = DateTime(yr, mnth, d, h, m, s);
        TimeSpan gts = TimeSpan(data->gmtplus * 3600);
        DateTime ed = data->endDateTime + gts;
        snprintf(data->endDateStr, sizeof(data->endDateStr), "%s %02d.%02d.%4d %02d:%02d", this->dowString(ed.dayOfTheWeek()).c_str(), ed.day(), ed.month(), ed.year(), ed.hour(), ed.minute());
      }
    }
    if (obj["canBeUnlocked"].is<bool>()) {
      data->canBeUnlocked = obj["canBeUnlocked"];
    }
    if (obj["extensionsAllowUnlocking"].is<bool>()) {
      data->extensionsAllowUnlocking = obj["extensionsAllowUnlocking"];
    }
    if (!obj["totalDuration"].isNull()) {
      data->totalDuration = obj["totalDuration"];
      //Serial.println("totalDuration: " + String(data->totalDuration));
    }
    if (obj["sharedLock"].is<JsonObject>()) {
      JsonObject sl = obj["sharedLock"].as<JsonObject>();
      if (sl["_id"].is<const char *>()) {
        const char *str = sl["_id"];
        data->sharedLockId = String(str);
        //Serial.println("sharedLockId: " + data->sharedLockId);
      }
      if (sl["name"].is<const char *>()) {
        const char *str = sl["name"];
        data->sharedLockName = String(str);
        //Serial.println("sharedLockName: " + data->sharedLockName);
      }
    }
    if (obj["user"].is<JsonObject>()) {
      JsonObject u = obj["user"].as<JsonObject>();
      if (u["username"].is<const char *>()) {
        const char *str = u["username"];
        data->wearer = String(str);
        //Serial.println("keyholder: " + data->keyholder);
      } else {
        data->wearer = "";
      }
    } else {
      data->wearer = "";
    }
    if (obj["keyholder"].is<JsonObject>()) {
      JsonObject kh = obj["keyholder"].as<JsonObject>();
      if (kh["username"].is<const char *>()) {
        const char *str = kh["username"];
        data->keyholder = String(str);
        //Serial.println("keyholder: " + data->keyholder);
      } else {
        data->keyholder = "";
      }
    } else {
      data->keyholder = "";
    }
    // Find the penalty (habits) extension first, to identify its home action
    data->penaltyExtId = "";
    for (JsonVariant v : obj["extensions"].as<JsonArray>()) {
      if (strcmp(v["slug"] | "", "penalty") == 0) {
        data->penaltyExtId = String((const char *)(v["_id"] | ""));
      }
    }
    data->homeActions = "";
    data->habitsHomeAction = "";
    data->habitsBadge = "";
    if (obj["availableHomeActions"].is<JsonArray>()) {
      JsonArray eha = obj["availableHomeActions"].as<JsonArray>();
      for (JsonVariant v : eha) {
        if (v["slug"].is<const char *>()) {
          const char *str = v["title"];
          if (data->penaltyExtId != "" && data->penaltyExtId == (const char *)(v["extensionPartyId"] | "")) {
            // Replaced by the detailed habit list in the task list
            data->habitsHomeAction = String(str);
            data->habitsBadge = String((const char *)(v["badge"] | ""));
            continue;
          }
          data->homeActions += "- ";
          data->homeActions += str;
          data->homeActions += "\n";
        }
      }
    }

    data->hygieneOpenAllowed = 0;
    data->canOpen = false;
    data->openingTime = 0;
    data->nextOpening = DateTime(1, 0, 0, 0, 0, 0);
    data->toVerify = false;
    data->verificationPossible = false;
    data->hasWheelOfFortune = false;
    data->wheelSignature = "";
    data->currentTask = "";
    if (obj["extensions"].is<JsonArray>()) {
      JsonArray ea = obj["extensions"].as<JsonArray>();
      for (JsonVariant v : ea) {
        JsonObject ext = v.as<JsonObject>();
        if (ext["slug"].is<const char *>()) {
          const char *str = ext["slug"];
          //Serial.println("extension : " + String(str));
          if (String(str) == "temporary-opening") {
            JsonObject ud = ext["userData"].as<JsonObject>();
            if (ud["openedAt"].is<const char *>()) {
              if (!ud["openedAt"].isNull()) {
                const char *str = ud["openedAt"];
                int yr, mnth, d, h, m, s, ms;
                sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
                data->openedAtDateTime = DateTime(yr, mnth, d, h, m, s);
                LOG(FPSTR(MSG_OPENED_AT));
                LOGLN(String(str));
                data->hygieneOpenAllowed = 1;
                LOGLN(FPSTR(MSG_HYGIENE_OPENING_IN_ACTION));
              }else {
                data->openedAtDateTime = DateTime(1, 0, 0, 0, 0, 0);
              }
            } else {
              data->openedAtDateTime = DateTime(1, 0, 0, 0, 0, 0);
            }
            if (ext["config"].is<JsonObject>()) {
              JsonObject toc = ext["config"].as<JsonObject>();
              if (!toc["openingTime"].isNull()) {
                data->openingTime = toc["openingTime"];
                //Serial.print("Hygiene opening time allowed: ");
                //Serial.println(data->openingTime);
              }
            }
            data->nextOpening = DateTime(1, 0, 0, 0, 0, 0);
            if (!ext["nbActionsRemaining"].isNull()) {
              const int rem = ext["nbActionsRemaining"];
              if (rem > 0) {
                data->canOpen = true;
                //Serial.println("Hygiene opening allowed");

              } else {
                if (!ext["nextActionDate"].isNull()) {
                  const char *str = ext["nextActionDate"];
                  int yr, mnth, d, h, m, s, ms;
                  sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
                  data->nextOpening = DateTime(yr, mnth, d, h, m, s);
                }
              }
            }
            if (ext["_id"].is<const char *>()) {
              const char *str = ext["_id"];
              //Serial.print("openedAt: ");
              //Serial.println(String(str));
              data->tempOpenId = String(str);
            }
          } else if (String(str) == "tasks") {
            // userData.currentTask is set while a task is assigned and not yet
            // completed or abandoned (AssignedTaskItem: task, points, duration...)
            JsonVariant ct = ext["userData"]["currentTask"];
            const char *taskText = "";
            if (ct.is<JsonObject>()) {
              taskText = ct["task"] | "";
            } else if (ct.is<const char *>()) {
              taskText = ct.as<const char *>();
            }
            String task = String(taskText);
            task.replace("\n", " ");
            task.trim();
            if (task.length() > TASK_TEXT_MAX_LEN) {
              // Cut without splitting a UTF-8 multibyte character
              unsigned int cut = TASK_TEXT_MAX_LEN;
              while (cut > 0 && (task[cut] & 0xC0) == 0x80) cut--;
              task = task.substring(0, cut) + "...";
            }
            data->currentTask = task;
            LOGLN("Current task: " + data->currentTask);
          } else if (String(str) == "wheel-of-fortune") {
            data->hasWheelOfFortune = true;
            // Build a cheap signature of the extension state: a spin changes
            // the remaining actions / next action date (and often the end date).
            data->wheelSignature = String((int)(ext["nbActionsRemaining"] | -1));
            data->wheelSignature += "|";
            data->wheelSignature += (const char *)(ext["nextActionDate"] | "");
            data->wheelSignature += "|";
            data->wheelSignature += (const char *)(obj["endDate"] | "");
          } else if (String(str) == "verification-picture") {
            JsonObject ud = ext["userData"].as<JsonObject>();
            if (ud["currentVerificationCode"].is<const char *>()) {
              if (!ud["currentVerificationCode"].isNull()) {
                const char *str = ud["currentVerificationCode"];
                data->verificationCode = String(str);
                if (data->verificationCode != "") {
                  data->toVerify = true;
                }
              }
            }
            if (ext["nextActionDate"].isNull()) {
              data->verificationPossible = true;
              if (ext["_id"].is<const char *>()) {
                const char *str = ext["_id"];
                data->verifExtId = String(str);
              }
            }
          }
        }
      }
    }
    data->unlockReason = "";
    if (obj["reasonsPreventingUnlocking"].is<JsonArray>()) {
      JsonArray ra = obj["reasonsPreventingUnlocking"].as<JsonArray>();
      for (JsonVariant v : ra) {
        JsonObject reason = v.as<JsonObject>();
        if (reason["reason"].is<const char *>()) {
          const char *str = reason["reason"];
          if (strcmp(str, "link_not_enough_votes") == 0) {
            data->unlockReason += "votes ";
          } else if (strcmp(str, "tasks") == 0) {
            data->unlockReason += "tasks ";
          } else if (strcmp(str, "temporary-opening") == 0) {
            data->unlockReason += "hygiene ";
          }
        }
      }
    }
  } else {
    LOGLN("No Lock Set");
    data->isLockActive = false;
  }
  _doc.clear();

  LOGLN("HTTP Code: " + String(httpCode));

  return httpCode;
}

boolean ChasterClient::getLastVerificationPicture(ChasterData *data, ChasterAuth *auth) {
  LOGLN("getLastVerificationPicture()");

  if (!data->isLockActive) {
    LOGLN("No Lock -> No Picture to get");
    return false;
  }

  // Only the last picture is used: keep the fields needed from each entry
  JsonDocument filter;
  JsonObject f = filter.add<JsonObject>();
  for (const char *key : { "verificationCode", "submittedAt", "imageKey" }) {
    f[key] = true;
  }
  int httpCode = getJsonFiltered(auth, "https://api.chaster.app/locks/" + data->lockId + "/verification-pictures",
                                 filter);
  if (httpCode != 200 || !_doc.is<JsonArray>() || _doc.as<JsonArray>().size() == 0) {
    LOGF("No verification picture (%d)\n", httpCode);
    _doc.clear();
    return false;
  }
  JsonObject obj = _doc[0].as<JsonObject>();
  if (!obj["verificationCode"].is<const char *>() || !obj["imageKey"].is<const char *>()) {
    LOGLN("No Verification picture");
    _doc.clear();
    return false;
  }
  data->lastVerificationCode = obj["verificationCode"].as<const char *>();
  data->lastVerificationDate = obj["submittedAt"] | "";
  String imageKey = obj["imageKey"].as<const char *>();
  _doc.clear();

  // Same picture as the one already stored: nothing to download
  if (data->lastVerificationPicture && imageKey == data->lastVerificationImageKey) {
    LOGLN("Verification picture unchanged");
    return true;
  }

  // The file endpoint gives a temporary URL of the picture on Chaster's CDN
  JsonDocument fileFilter;
  fileFilter["url"] = true;
  httpCode = getJsonFiltered(auth, "https://api.chaster.app/files/" + imageKey, fileFilter);
  if (httpCode != 200 || !_doc["url"].is<const char *>()) {
    LOGF("No picture url (%d)\n", httpCode);
    _doc.clear();
    return false;
  }
  String url = _doc["url"].as<const char *>();
  _doc.clear();

  std::shared_ptr<StoredImage> picture = downloadImage(auth, url);
  if (!picture) {
    return false;  // keep the previous picture, if any
  }
  data->lastVerificationPicture = picture;
  data->lastVerificationImageKey = imageKey;
  LOGF("Verification picture stored: %u bytes\n", (unsigned)picture->size);
  return true;
}

std::shared_ptr<StoredImage> ChasterClient::downloadImage(ChasterAuth *auth, const String &url) {
  // Only Chaster servers: the access token is sent with the request
  if (!url.startsWith("https://") || url.indexOf(".chaster.app/") < 0) {
    LOGLN("Picture url refused: not a Chaster server");
    return nullptr;
  }
  _http.useHTTP10(true);  // no chunked transfer: the size is known
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED_FILE_FETCH));
    return nullptr;
  }
  const char *headerKeys[] = { "Content-Type" };
  _http.collectHeaders(headerKeys, 1);
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  int httpCode = _http.GET();
  if (httpCode != 200) {
    LOGF("Picture download failed: %d\n", httpCode);
    _http.end();
    return nullptr;
  }
  int len = _http.getSize();
  if (len <= 0 || len > MAX_PICTURE_SIZE) {
    LOGF("Picture size refused: %d\n", len);
    _http.end();
    return nullptr;
  }

  std::shared_ptr<StoredImage> picture = std::make_shared<StoredImage>();
  picture->bytes = (uint8_t *)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (picture->bytes == nullptr) {
    LOGLN("Not enough PSRAM for the picture");
    _http.end();
    return nullptr;
  }
  picture->contentType = _http.header("Content-Type");
  if (!picture->contentType.startsWith("image/")) {
    picture->contentType = "image/jpeg";
  }

  WiFiClient *stream = _http.getStreamPtr();
  size_t received = 0;
  unsigned long lastData = millis();
  while (received < (size_t)len) {
    esp_task_wdt_reset();  // a big picture can take longer than the watchdog delay
    size_t available = stream->available();
    if (available > 0) {
      size_t wanted = min(available, (size_t)len - received);
      received += stream->readBytes(picture->bytes + received, wanted);
      lastData = millis();
    } else if (!stream->connected() || millis() - lastData >= HTTP_TIMEOUT_MS) {
      break;
    } else {
      delay(5);
    }
  }
  _http.end();
  if (received != (size_t)len) {
    LOGF("Picture download incomplete: %u / %d bytes\n", (unsigned)received, len);
    return nullptr;
  }
  picture->size = received;
  return picture;
}

// Fetch the last wheel of fortune result from the lock history.
// The history call is only made when the wheel state changed, the lock changed,
// or WHEEL_REFRESH_INTERVAL elapsed since the last fetch.
#define WHEEL_REFRESH_INTERVAL 300000UL  // 5 minutes
#define WHEEL_RESULT_MAX_LEN 80

boolean ChasterClient::updateLastWheelResult(ChasterData *data, ChasterAuth *auth) {
  if (!data->isLockActive || !data->hasWheelOfFortune || data->wheelPending) {
    // When the wheel habit is still pending, the last result is from a previous
    // period: hide it and skip the history request until the wheel is turned.
    data->lastWheelResult = "";
    data->lastWheelSignature = "";
    data->lastWheelLockId = "";
    return false;
  }

  uint32_t nowMs = millis();
  bool firstFetch = data->lastWheelLockId != data->lockId;
  bool stateChanged = data->wheelSignature != data->lastWheelSignature;
  bool expired = (nowMs - data->lastWheelFetch) > WHEEL_REFRESH_INTERVAL;
  if (!firstFetch && !stateChanged && !expired) {
    return false;
  }

  LOGLN("updateLastWheelResult()");
  _doc.clear();

  String url = "https://api.chaster.app/locks/" + data->lockId + "/history";
  // A few entries in case the extension also logged non-spin actions
  String content = "{\"extension\": \"wheel-of-fortune\", \"limit\": 5}";

  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return false;
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.POST(content);

  if (httpCode != 200 && httpCode != 201) {
    LOGF("History request failed: %d\n", httpCode);
    _http.end();
    return false;
  }

  String ret = _http.getString();
  LOGLN(ret);
  _http.end();

  DeserializationError err = deserializeJson(_doc, ret);
  if (err) {
    LOGF("deserializeJson() failed: %s", err.c_str());
    return false;
  }

  // Remember the state even if no spin is found, to avoid refetching every loop
  data->lastWheelSignature = data->wheelSignature;
  data->lastWheelLockId = data->lockId;
  data->lastWheelFetch = nowMs;

  String result = "";
  JsonArray results = _doc["results"].as<JsonArray>();
  for (JsonVariant v : results) {
    JsonObject entry = v.as<JsonObject>();
    JsonObject segment = entry["payload"]["segment"].as<JsonObject>();
    if (segment.isNull()) {
      continue;  // not a spin (e.g. configuration change)
    }
    const char *text = segment["text"] | "";
    if (strlen(text) > 0) {
      result = String(text);
    } else {
      // Non-text segments (add/remove time, freeze...): use the log description
      result = String((const char *)(entry["description"] | ""));
      if (result == "") {
        result = String((const char *)(segment["type"] | ""));
      }
    }
    break;  // results are sorted from the most recent
  }
  _doc.clear();

  result.replace("\n", " ");
  result.trim();
  if (result.length() > WHEEL_RESULT_MAX_LEN) {
    // Cut without splitting a UTF-8 multibyte character
    unsigned int cut = WHEEL_RESULT_MAX_LEN;
    while (cut > 0 && (result[cut] & 0xC0) == 0x80) cut--;
    result = result.substring(0, cut) + "...";
  }

  bool changed = result != data->lastWheelResult;
  data->lastWheelResult = result;
  return changed;
}

// Fetch the habits that still have to be completed from the penalty session.
// Refreshed when the lock changes, the habits home action badge changes,
// or HABITS_REFRESH_INTERVAL elapsed since the last fetch.
#define HABITS_REFRESH_INTERVAL 60000UL  // 1 minute
#define HABIT_LABEL_MAX_LEN 40

boolean ChasterClient::updateHabits(ChasterData *data, ChasterAuth *auth) {
  if (!data->isLockActive || data->penaltyExtId == "" || data->habitsHomeAction == "") {
    // No habits extension or nothing to do: clear the list
    data->habitsLoaded = false;
    data->wheelPending = false;
    data->habitCount = 0;
    data->lastHabitsLockId = "";
    return false;
  }

  uint32_t nowMs = millis();
  bool firstFetch = data->lastHabitsLockId != data->lockId || !data->habitsLoaded;
  bool badgeChanged = data->habitsBadge != data->lastHabitsBadge;
  bool expired = (nowMs - data->lastHabitsFetch) > HABITS_REFRESH_INTERVAL;
  if (!firstFetch && !badgeChanged && !expired) {
    return false;
  }
  // Avoid hammering the API when the request keeps failing
  if (firstFetch && !badgeChanged && data->lastHabitsFetch != 0 && (nowMs - data->lastHabitsFetch) < HABITS_REFRESH_INTERVAL) {
    return false;
  }
  data->lastHabitsFetch = nowMs;

  LOGLN("updateHabits()");
  _doc.clear();

  String url = "https://api.chaster.app/locks/" + data->lockId + "/extensions/" + data->penaltyExtId + "/penalty-session";

  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return false;
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  int httpCode = _http.GET();
  if (httpCode != 200) {
    LOGF("Penalty session request failed: %d\n", httpCode);
    _http.end();
    return false;
  }

  // The session contains the whole period history: keep only the needed fields
  JsonDocument filter;
  filter["habits"][0]["habitName"] = true;
  filter["habits"][0]["label"] = true;
  filter["habits"][0]["extension"]["slug"] = true;
  filter["penaltyPeriods"][0]["status"] = true;
  filter["penaltyPeriods"][0]["habitName"] = true;
  filter["penaltyPeriods"][0]["nbActionsDone"] = true;
  filter["penaltyPeriods"][0]["nbActionsRequired"] = true;
  filter["penaltyPeriods"][0]["startsAt"] = true;
  filter["penaltyPeriods"][0]["endsAt"] = true;

  DeserializationError err = deserializeJson(_doc, _http.getStream(), DeserializationOption::Filter(filter));
  _http.end();
  if (err) {
    LOGF("deserializeJson() failed: %s", err.c_str());
    return false;
  }
  if (_doc.overflowed()) {
    LOGLN("Overflowed");
  }

  data->lastHabitsBadge = data->habitsBadge;
  data->lastHabitsLockId = data->lockId;

  JsonArray habits = _doc["habits"].as<JsonArray>();
  uint8_t count = 0;
  bool wheelPending = false;
  for (JsonVariant p : _doc["penaltyPeriods"].as<JsonArray>()) {
    if (strcmp(p["status"] | "", "ongoing") != 0) continue;
    uint16_t done = p["nbActionsDone"] | 0;
    uint16_t required = p["nbActionsRequired"] | 0;
    if (required > 0 && done >= required) continue;  // already completed

    const char *habitName = p["habitName"] | "";
    String label = String(habitName);
    const char *extSlug = "";
    for (JsonVariant h : habits) {
      if (strcmp(h["habitName"] | "", habitName) == 0) {
        const char *l = h["label"] | "";
        if (strlen(l) > 0) label = String(l);
        extSlug = h["extension"]["slug"] | "";
        break;
      }
    }
    // Wheel not turned yet in this period: its last result is outdated
    if (done == 0 && (strcmp(extSlug, "wheel-of-fortune") == 0 || strncmp(habitName, "wheel-of-fortune", 16) == 0)) {
      wheelPending = true;
    }
    if (count >= MAX_HABITS) continue;
    label.replace("\n", " ");
    label.trim();
    if (label.length() > HABIT_LABEL_MAX_LEN) {
      // Cut without splitting a UTF-8 multibyte character
      unsigned int cut = HABIT_LABEL_MAX_LEN;
      while (cut > 0 && (label[cut] & 0xC0) == 0x80) cut--;
      label = label.substring(0, cut) + "...";
    }

    data->habitLabel[count] = label;
    data->habitDone[count] = done;
    data->habitRequired[count] = required;
    data->habitStartsAt[count] = parseIsoDate(p["startsAt"] | "");
    data->habitEndsAt[count] = parseIsoDate(p["endsAt"] | "");
    count++;
  }
  _doc.clear();

  data->habitCount = count;
  data->habitsLoaded = true;
  data->wheelPending = wheelPending;
  return true;
}

// "2026-12-06T09:55:12.345Z" -> epoch milliseconds, 0 if the date cannot be parsed
uint64_t ChasterClient::parseIsoDateMs(const char *str) {
  int yr = 0, mnth = 0, d = 0, h = 0, m = 0, s = 0, ms = 0;
  if (str == nullptr) {
    return 0;
  }
  int n = sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
  if (n < 6) {
    return 0;
  }
  if (n < 7) {
    ms = 0;  // no milliseconds in the string
  }
  return (uint64_t)DateTime(yr, mnth, d, h, m, s).unixtime() * 1000ULL + (uint64_t)ms;
}

DateTime ChasterClient::parseIsoDate(const char *str) {
  int yr = 0, mnth = 0, d = 0, h = 0, m = 0, s = 0, ms = 0;
  if (str == nullptr || sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms) < 6) {
    return DateTime(1, 0, 0, 0, 0, 0);
  }
  return DateTime(yr, mnth, d, h, m, s);
}

String ChasterClient::relock(ChasterData *data, ChasterAuth *auth) {
  LOGLN(FPSTR(MSG_RELOCK));
  _doc.clear();

  String url = "https://api.chaster.app/combinations/code";

  String lbn = lockBoxChasterName;
  String lockCode = this->randomString(4, true);
  // Bodies are built with ArduinoJson so that every value is escaped.
  JsonDocument body;
  body["code"] = lbn + "-" + lockCode;
  String content;
  serializeJson(body, content);

  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return "";
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.POST(content);

  if (httpCode == 201) {
    deserializeJson(_doc, _http.getStream());
    if (_doc["combinationId"].is<const char *>()) {
      _http.end();
      const char *str = _doc["combinationId"];
      String combinationId = String(str);
      url = "https://api.chaster.app/extensions/temporary-opening/" + data->lockId + "/combination";
      body.clear();
      body["combinationId"] = combinationId;
      content = "";
      serializeJson(body, content);

      _http.useHTTP10(true);
      _http.setTimeout(HTTP_TIMEOUT_MS);
      esp_task_wdt_reset();  // each request may take up to ~25 s
      if (!_http.begin(_client, url)) {
        LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
        return "";
      }
      _http.addHeader("Authorization", "Bearer " + auth->accessToken);
      _http.addHeader("Content-Type", "application/json");
      httpCode = _http.POST(content);

      if (httpCode == 201) {
        _http.end();
        return lockCode;
      } else {
        LOGLN(FPSTR(MSG_FAILED_LOCK_COMB));
        LOGLN(_http.getString());
        _http.end();
        return "";
      }
    } else {
      LOGLN(FPSTR(MSG_NO_COMBINATION_ID));  // the answer was already consumed by deserializeJson
      _http.end();
      return "";
    }
  } else {
    LOGLN(FPSTR(MSG_COULD_NOT_SET_COMB));
    LOGLN(_http.getString());
    _http.end();
    return "";
  }
}

boolean ChasterClient::temporaryOpen(ChasterData *data, ChasterAuth *auth) {
  if (data->canOpen) {
    LOGLN("temporaryOpen()");
    _doc.clear();

    String url = "https://api.chaster.app/locks/" + data->lockId + "/extensions/" + data->tempOpenId + "/action";

    String content = "{\"action\": \"submit\", \"payload\": {}}";

    _http.useHTTP10(true);
    _http.setTimeout(HTTP_TIMEOUT_MS);
    esp_task_wdt_reset();  // each request may take up to ~25 s
    if (!_http.begin(_client, url)) {
      LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
      return false;
    }
    _http.addHeader("Authorization", "Bearer " + auth->accessToken);
    _http.addHeader("Content-Type", "application/json");
    int httpCode = _http.POST(content);
    String errorBody;
    if (DEBUG && httpCode != 201) {
      errorBody = _http.getString();  // must be read before end()
    }
    _http.end();

    if (httpCode == 201) {
      LOGLN("Asked for opening");
      return true;
    } else {
      LOGLN("Failed to ask for opening");
      LOGLN(errorBody);
      return false;
    }

  } else {
    LOGLN("Opening not allowed");
    return false;
  }
}

boolean ChasterClient::unlock(ChasterData *data, ChasterAuth *auth) {
  if (data->canBeUnlocked && data->extensionsAllowUnlocking) {
    LOGLN("unlock()");
    _doc.clear();

    String url = "https://api.chaster.app/locks/" + data->lockId + "/unlock";

    String content = "";

    _http.useHTTP10(true);
    _http.setTimeout(HTTP_TIMEOUT_MS);
    esp_task_wdt_reset();  // each request may take up to ~25 s
    if (!_http.begin(_client, url)) {
      LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
      return false;
    }
    _http.addHeader("Authorization", "Bearer " + auth->accessToken);
    _http.addHeader("Content-Type", "application/json");
    int httpCode = _http.POST(content);
    String errorBody;
    if (DEBUG && httpCode != 201) {
      errorBody = _http.getString();  // must be read before end()
    }
    _http.end();

    if (httpCode == 201) {
      LOGLN("Asked for opening");
      return true;
    } else {
      LOGLN("Failed to ask for opening");
      LOGLN(errorBody);
      return false;
    }

  } else {
    LOGLN("Opening not allowed");
    return false;
  }
}

String ChasterClient::newlock(ChasterData *data, ChasterAuth *auth, String sharedLock, String password) {
  LOGLN("newlock()");
  _doc.clear();

  String url = "https://api.chaster.app/combinations/code";

  String lbn = lockBoxChasterName;
  String lockCode = this->randomString(4, true);
  // Bodies are built with ArduinoJson so that every value is escaped.
  JsonDocument body;
  body["code"] = lbn + "-" + lockCode;
  String content;
  serializeJson(body, content);

  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return "";
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.POST(content);

  if (httpCode == 201) {
    deserializeJson(_doc, _http.getStream());
    _http.end();
    if (_doc["combinationId"].is<const char *>()) {
      const char *str = _doc["combinationId"];
      String combinationId = String(str);
      url = "https://api.chaster.app/public-locks/" + sharedLock + "/create-lock";
      body.clear();
      body["combinationId"] = combinationId;
      if (password != "") {
        body["password"] = password;  // escaped by ArduinoJson (quotes, backslashes...)
      }
      body["isTestLock"] = false;
      content = "";
      serializeJson(body, content);

      _http.useHTTP10(true);
      esp_task_wdt_reset();  // up to ~45 s for this request
      if (!_http.begin(_client, url)) {
        LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED_CREATE_LOCK));
        return "";
      }
      // Lock creation can be slow on Chaster's side: a too short timeout could
      // create the lock without the box knowing its combination code.
      _http.setTimeout(CREATE_LOCK_TIMEOUT_MS);
      _http.addHeader("Authorization", "Bearer " + auth->accessToken);
      _http.addHeader("Content-Type", "application/json");
      httpCode = _http.POST(content);
      String errorBody;
      if (DEBUG && httpCode != 201) {
        errorBody = _http.getString();  // must be read before end()
      }
      _http.end();

      if (httpCode == 201) {
        return lockCode;
      } else {
        LOGLN("Failed to lock with received combination");
        LOGLN(errorBody);
        return "";
      }
    } else {
      LOGLN(FPSTR(MSG_NO_COMBINATION_ID));  // the answer was already consumed by deserializeJson
      return "";
    }
  } else {
    LOGLN(FPSTR(MSG_COULD_NOT_SET_COMB));
    LOG(_http.getString());
    _http.end();
    return "";
  }
}


int ChasterClient::getJsonFiltered(ChasterAuth *auth, const String &url, JsonDocument &filter) {
  _doc.clear();
  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return -1;
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  int httpCode = _http.GET();
  if (httpCode != 200) {
    LOGF("GET failed: %d\n", httpCode);
    _http.end();
    return httpCode;
  }
  DeserializationError err = deserializeJson(_doc, _http.getStream(), DeserializationOption::Filter(filter));
  _http.end();
  if (err || _doc.overflowed()) {
    LOGF("deserializeJson() failed: %s\n", err.c_str());
    _doc.clear();
    return -2;
  }
  return 200;
}

int ChasterClient::postJson(ChasterAuth *auth, const String &url, const String &body, uint16_t timeoutMs,
                            int expectedCode, JsonDocument *filter) {
  _doc.clear();
  _http.useHTTP10(true);
  esp_task_wdt_reset();  // each request may take up to ~25 s (~45 s for lock creation)
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return -1;
  }
  _http.setTimeout(timeoutMs);
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.POST(body);
  if (httpCode == expectedCode && filter != nullptr) {
    DeserializationError err = deserializeJson(_doc, _http.getStream(), DeserializationOption::Filter(*filter));
    if (err) {
      LOGF("deserializeJson() failed: %s\n", err.c_str());
      _doc.clear();  // the caller sees missing fields, the HTTP code stays the real one
    }
  } else if (httpCode != expectedCode) {
    LOGF("POST failed: %d\n", httpCode);
#if DEBUG
    if (httpCode > 0) {
      LOGLN(_http.getString());  // Chaster error message, must be read before end()
    }
#endif
  }
  _http.end();
  return httpCode;
}

String ChasterClient::selfLock(ChasterAuth *auth, const String &sharedLockId, uint32_t durationS,
                               const String &permissionsPreset, String &lockIdOut, String &errorOut) {
  LOGLN("selfLock()");
  lockIdOut = "";
  errorOut = "";

  // 1. Read the template, keeping only the settings copied to the new lock
  JsonDocument filter;
  for (const char *key : { "lockType", "displayRemainingTime", "hideTimeLogs" }) {
    filter[key] = true;
  }
  filter["emergencyUnlock"]["mode"] = true;
  filter["emergencyUnlock"]["phrase"] = true;
  JsonObject fext = filter["extensions"].add<JsonObject>();
  for (const char *key : { "slug", "config", "mode", "regularity", "timezoneBasis", "scheduleDefinition" }) {
    fext[key] = true;
  }
  int httpCode = getJsonFiltered(auth, "https://api.chaster.app/shared-locks/" + sharedLockId, filter);
  if (httpCode != 200) {
    if (httpCode == 404) {
      errorOut = "Template not found";
    } else {
      errorOut = "Cannot read template (" + String(httpCode) + ")";
    }
    return "";
  }
  const char *lockType = _doc["lockType"] | "chastity";
  if (strcmp(lockType, "chastity") != 0) {
    errorOut = "Only chastity templates are supported";
    _doc.clear();
    return "";
  }

  // 2. Build the new lock from the template: the duration and the permissions
  // come from the box, the template durations and dates are ignored.
  JsonDocument body;
  body["lockType"] = "chastity";
  body["minDuration"] = durationS;
  body["maxDuration"] = durationS;
  body["minLimitDuration"] = nullptr;
  body["maxLimitDuration"] = nullptr;
  body["limitLockTime"] = false;
  body["displayRemainingTime"] = _doc["displayRemainingTime"] | true;
  body["hideTimeLogs"] = _doc["hideTimeLogs"] | false;
  body["allowSessionOffer"] = true;  // cannot be changed after creation
  body["isTestLock"] = false;
  body["browserTimezone"] = SELF_LOCK_TIMEZONE;
  body["permissions"]["preset"] = permissionsPreset;
  // "wearer_choice" is mapped to enabled: keep the safety net when in doubt
  const char *euMode = _doc["emergencyUnlock"]["mode"] | "enabled";
  bool euEnabled = strcmp(euMode, "disabled") != 0;
  body["emergencyUnlock"]["enabled"] = euEnabled;
  const char *euPhrase = _doc["emergencyUnlock"]["phrase"] | "";
  size_t euPhraseLen = strlen(euPhrase);
  if (euEnabled && euPhraseLen >= 1 && euPhraseLen <= 80) {
    body["emergencyUnlock"]["phrase"] = euPhrase;
  }
  JsonArray extensions = body["extensions"].to<JsonArray>();
  for (JsonObject src : _doc["extensions"].as<JsonArray>()) {
    JsonObject ext = extensions.add<JsonObject>();
    ext["slug"] = src["slug"];
    if (src["config"].is<JsonObject>()) {
      ext["config"] = src["config"];  // deep copy
    } else {
      ext["config"].to<JsonObject>();
    }
    ext["mode"] = src["mode"];
    ext["regularity"] = src["regularity"];
    if (src["timezoneBasis"].is<const char *>()) {
      ext["timezoneBasis"] = src["timezoneBasis"];
    }
    if (src["scheduleDefinition"].is<JsonObject>()) {
      ext["scheduleDefinition"] = src["scheduleDefinition"];
    }
  }
  _doc.clear();
  if (body.overflowed()) {
    errorOut = "Out of memory";
    return "";
  }

  // 3. Combination holding the code of the box
  String lockCode = this->randomString(4, true);
  JsonDocument codeBody;
  codeBody["code"] = String(lockBoxChasterName) + "-" + lockCode;
  String content;
  serializeJson(codeBody, content);
  JsonDocument combinationFilter;
  combinationFilter["combinationId"] = true;
  httpCode = postJson(auth, "https://api.chaster.app/combinations/code", content, HTTP_TIMEOUT_MS, 201,
                      &combinationFilter);
  if (httpCode != 201 || !_doc["combinationId"].is<const char *>()) {
    errorOut = "Cannot create combination (" + String(httpCode) + ")";
    _doc.clear();
    return "";
  }
  body["combinationId"] = _doc["combinationId"].as<const char *>();
  _doc.clear();

  // 4. Create the lock. Lock creation can be slow on Chaster's side: a too short
  // timeout could create the lock without the box knowing its combination code.
  content = "";
  serializeJson(body, content);
  body.clear();
  JsonDocument lockFilter;
  lockFilter["lockId"] = true;
  httpCode = postJson(auth, "https://api.chaster.app/locks", content, CREATE_LOCK_TIMEOUT_MS, 201, &lockFilter);
  if (httpCode == 201) {
    if (_doc["lockId"].is<const char *>()) {
      lockIdOut = _doc["lockId"].as<const char *>();
    }
    _doc.clear();
    return lockCode;
  }
  _doc.clear();
  if (httpCode <= 0) {
    // No answer: the lock may exist anyway. Keep the code, the next /locks
    // update decides whether the box is locked.
    errorOut = "No answer from Chaster: check the lock";
    return lockCode;
  }
  errorOut = "Lock creation refused (" + String(httpCode) + ")";
  return "";
}

bool ChasterClient::offerToKeyholder(ChasterAuth *auth, const String &lockId, const String &keyholder,
                                     String &errorOut) {
  LOGLN("offerToKeyholder()");
  errorOut = "";
  if (lockId == "") {
    errorOut = "Lock id unknown, offer it from Chaster";
    return false;
  }
  JsonDocument body;
  body["keyholder"] = keyholder;
  String content;
  serializeJson(body, content);
  int httpCode = postJson(auth, "https://api.chaster.app/session-offer/lock/" + lockId, content,
                          HTTP_TIMEOUT_MS, 201, nullptr);
  if (httpCode == 200 || httpCode == 201) {
    return true;
  }
  errorOut = "Keyholder offer failed (" + String(httpCode) + ")";
  return false;
}

int ChasterClient::fetchTaggedSharedLocks(ChasterAuth *auth, const char *tag, String &jsonOut) {
  LOGLN("fetchTaggedSharedLocks()");
  JsonDocument filter;
  JsonObject f = filter.add<JsonObject>();  // applies to every shared lock of the array
  for (const char *key : { "_id", "name", "tags", "minDuration", "maxDuration" }) {
    f[key] = true;
  }
  int httpCode = getJsonFiltered(auth, "https://api.chaster.app/shared-locks?status=active", filter);
  if (httpCode != 200) {
    return httpCode;
  }
  if (!_doc.is<JsonArray>()) {
    _doc.clear();
    return -2;
  }
  JsonDocument out;
  JsonArray list = out.to<JsonArray>();
  for (JsonObject sharedLock : _doc.as<JsonArray>()) {
    bool tagged = false;
    for (JsonVariant t : sharedLock["tags"].as<JsonArray>()) {
      const char *name = t.as<const char *>();
      if (name != nullptr && strcasecmp(name, tag) == 0) {
        tagged = true;
        break;
      }
    }
    if (tagged) {
      JsonObject item = list.add<JsonObject>();
      item["_id"] = sharedLock["_id"];
      item["name"] = sharedLock["name"];
      item["minDuration"] = sharedLock["minDuration"];
      item["maxDuration"] = sharedLock["maxDuration"];
    }
  }
  _doc.clear();
  jsonOut = "";
  serializeJson(out, jsonOut);
  return 200;
}

int ChasterClient::getToken(ChasterAuth *auth, String grantType, String code) {
  isDataCall = false;
  _doc.clear();
  //https://accounts.chaster.com/api/token
  String url = "https://sso.chaster.app/auth/realms/app/protocol/openid-connect/token";

  //Serial.print("Requesting URL: ");
  //Serial.println(url);
  String codeParam = "code";
  if (grantType == "refresh_token") {
    codeParam = "refresh_token";
  }
  // This will send the request to the server
  String content = "grant_type=" + grantType + "&" + codeParam + "=" + code + "&client_id=" + clientId + "&client_secret=" + clientSecret + "&redirect_uri=" + redirectUri;
  _http.useHTTP10(true);
  _http.setTimeout(HTTP_TIMEOUT_MS);
  esp_task_wdt_reset();  // each request may take up to ~25 s
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return 1;
  }
  _http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int httpCode = _http.POST(content);

  //Serial.print(_http.getString());

  deserializeJson(_doc, _http.getStream());
  _http.end();
  if (_doc["access_token"].is<const char *>()) {
    const char *token = _doc["access_token"];
    auth->accessToken = String(token);
    LOGLN("Access token received");
  }
  // "token_type":"Bearer", String tokenType;
  if (_doc["token_type"].is<const char *>()) {
    const char *str = _doc["token_type"];
    auth->tokenType = String(str);
  }
  // "expires_in":3600, uint16_t expiresIn;
  if (!_doc["expires_in"].isNull()) {
    auth->expiresIn = _doc["expires_in"];
  }
  // "refresh_token":"XX", String refreshToken;
  if (_doc["refresh_token"].is<const char *>()) {
    const char *str = _doc["refresh_token"];
    auth->refreshToken = String(str);
    LOGLN("Refresh token received");
  }
  // "scope":"user-modify-playback-state user-read-playback-state user-read-currently-playing user-read-private String scope;
  if (_doc["scope"].is<const char *>()) {
    const char *str = _doc["scope"];
    auth->scope = String(str);
  }
  LOGLN("HTTP Code: " + String(httpCode));
  if (httpCode == 400) {
    auth->refreshToken = "";
    return 1;
  } else {
    return 0;
  }
}

String ChasterClient::randomString(int ch, bool numcode) {
  String result = "";
  if (numcode) {
    const int ch_MAX = 10;
    char num[ch_MAX] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    for (int i = 0; i < ch; i++) {
      result = result + num[(millis() + std::rand()) % ch_MAX];
    }
  } else {
    const int ch_MAX = 36;
    char alpha[ch_MAX] = { 'a', 'b', 'c', 'd', 'e', 'f', 'g',
                           'h', 'i', 'j', 'k', 'l', 'm', 'n',
                           'o', 'p', 'q', 'r', 's', 't', 'u',
                           'v', 'w', 'x', 'y', 'z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    for (int i = 0; i < ch; i++) {
      result = result + alpha[(millis() + std::rand()) % ch_MAX];
    }
  }

  return result;
}

// Build the OAuth callback from the host used to reach the box
// (IP address or name, with an optional port), e.g. http://192.168.1.42/callback
void ChasterClient::setCallbackHost(String host) {
  bool valid = host.length() > 0 && host.length() <= 64;
  for (unsigned int i = 0; valid && i < host.length(); i++) {
    char c = host[i];
    valid = isalnum(c) || c == '.' || c == '-' || c == ':';
  }
  if (!valid) {
    host = String(HOSTNAME) + ".local";
  }
  this->callbackHost = host;
  String encodedHost = host;
  encodedHost.replace(":", "%3A");
  this->redirectUri = String("http%3A%2F%2F") + encodedHost + String("%2Fcallback");
}

void ChasterClient::chasterAuth(AsyncWebServerRequest *request) {
  this->setCallbackHost(request->host());
  LOGLN("OAuth callback host: " + this->callbackHost);
  this->stateKey = this->randomString(20, false);
  request->redirect(String("https://sso.chaster.app/auth/realms/app/protocol/openid-connect/auth?response_type=code&client_id="
                           + String(clientId)
                           + "&redirect_uri="
                           + this->redirectUri
                           + "&scope=profile%20locks%20shared_locks%20messaging&state="
                           + this->stateKey));
}

void ChasterClient::chasterAuthCallback(AsyncWebServerRequest *request) {
  String returnedKey;
  if (request->hasParam("state") && request->hasParam("code")) {
    returnedKey = request->getParam("state")->value();
    if (this->stateKey != "" && returnedKey == this->stateKey && !this->authCodePending) {
      this->authCode = request->getParam("code")->value();
      this->stateKey = "";          // a state can only be used once
      this->authCodePending = true; // set last: loop() reads authCode after this flag
      LOGLN("Received auth code");
      request->redirect(String("http://") + this->callbackHost);
    } else {
      request->send(403, "text/plain", "Forbidden");
    }
  } else {
    request->send(400, "text/plain", "Bad Request");
  }
}

bool ChasterClient::hasPendingAuthCode() {
  return this->authCodePending;
}

bool ChasterClient::exchangePendingAuthCode(ChasterAuth *auth) {
  if (!this->authCodePending) {
    return false;
  }
  String code = this->authCode;
  this->authCode = "";
  this->authCodePending = false;
  return this->getToken(auth, "authorization_code", code) == 0;
}

void ChasterClient::releaseMemory() {
  _doc.clear();
}

String ChasterClient::dowString(int dow) {
  switch (dow) {
    case 0:
      return "Sun";
    case 1:
      return "Mon";
    case 2:
      return "Tue";
    case 3:
      return "Wed";
    case 4:
      return "Thu";
    case 5:
      return "Fri";
    case 6:
      return "Sat";
    case 7:
      return "Sun";
  }
  return "";
}
