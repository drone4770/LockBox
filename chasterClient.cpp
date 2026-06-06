#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "ChasterClient.h"
#include <ESPAsyncWebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "RTClib.h"
#include "SPIFFS.h"

#include "secrets.h"

#define min(X, Y) (((X) < (Y)) ? (X) : (Y))

#define MBEDTLS_SSL_SERVER_NAME_INDICATION
#define MBEDTLS_SSL_VERIFY_REQUIRED

// Debug logging - disabled in production
#ifndef DEBUG
#define DEBUG 0
#endif

// Use LOGLN/LOG/LOGF instead of Serial.println/Serial.print/Serial.printf for debug messages
#define LOG(x)       do { if (DEBUG) Serial.print(x); } while(0)
#define LOGLN(x)     do { if (DEBUG) Serial.println(x); } while(0)
#define LOGF(fmt, ...) do { if (DEBUG) Serial.printf(fmt, ##__VA_ARGS__); } while(0)

//const char *fmtMemCk = "Free: %d\tMaxAlloc: %d\t PSFree: %d\n";
//#define MEMCK Serial.printf(fmtMemCk, ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getFreePsram())



ChasterClient::ChasterClient() : _client(), _http(), _doc(40960) {
  this->authCode = "";
  this->redirectUri = String("http%3A%2F%2F") + HOSTNAME + String(".local%2Fcallback");
  this->_client.setCACert(root_ca);
}

uint16_t ChasterClient::update(ChasterData *data, ChasterAuth *auth) {
  level = 0;
  isDataCall = true;
  isPlaylistsCall = false;
  isUserCall = false;
  currentParent = "";
  String url = "https://api.chaster.app/locks";

  _doc.garbageCollect();
  _http.useHTTP10(true);
  _http.setTimeout(30000);  // 30 seconds timeout
  if (!_http.begin(_client, url)) {
    Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return 500;
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  int httpCode = _http.GET();

  String ret = _http.getString();
  LOGLN(ret);
  _http.end();

  DeserializationError err = deserializeJson(_doc, ret);
  if (err) {
    LOGF("deserializeJson() failed: %s", err.c_str());
    return 500;
  }
  if (_doc.overflowed()) {
    LOGLN("Overflowed");
  }
  LOGF("Memory Usage: %d - %d", _doc.memoryUsage(), ret.length());

  JsonArray array = _doc.as<JsonArray>();
  //Serial.println("Array size: " + String(array.size()));
  if (array.size() > 0) {
    data->isLockActive = true;
    JsonObject obj = array[0].as<JsonObject>();
    if (obj.containsKey("status")) {
      const char *str = obj["status"];
      data->lockedString = String(str);
      Serial.print(FPSTR(MSG_STATUS));
      Serial.println(data->lockedString);
      if (data->lockedString == "locked") {
        data->locked = true;
      } else {
        data->locked = false;
      }
    }
    if (obj.containsKey("title")) {
      const char *str = obj["title"];
      data->title = String(str);
      //Serial.println("Title: " + data->title);
    } else {
      data->title = "";
    }
    if (obj.containsKey("_id")) {
      const char *str = obj["_id"];
      data->lockId = String(str);
      //Serial.println("LockId: " + data->lockId);
    }

    if (obj.containsKey("displayRemainingTime")) {
      data->displayRemainingTime = obj["displayRemainingTime"];
    }
    if (obj.containsKey("isFrozen")) {
      data->frozen = obj["isFrozen"];
      if (data->frozen && data->displayRemainingTime && obj.containsKey("frozenAt")) {
        const char *str = obj["frozenAt"];
        int yr, mnth, d, h, m, s, ms;
        sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
        data->frozenAt = DateTime(yr, mnth, d, h, m, s);
      }
    }
    if (obj.containsKey("endDate")) {
      if (data->displayRemainingTime) {
        const char *str = obj["endDate"];
        data->endDate = String(str);
        //Serial.println("endDate: " + data->endDate);
        int yr, mnth, d, h, m, s, ms;
        sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
        data->endDateTime = DateTime(yr, mnth, d, h, m, s);
        TimeSpan gts = TimeSpan(data->gmtplus * 3600);
        DateTime ed = data->endDateTime + gts;
        sprintf(data->endDateStr, "%s %02d.%02d.%4d %02d:%02d", this->dowString(ed.dayOfTheWeek()).c_str(), ed.day(), ed.month(), ed.year(), ed.hour(), ed.minute());
      }
    }
    if (obj.containsKey("canBeUnlocked")) {
      data->canBeUnlocked = obj["canBeUnlocked"];
    }
    if (obj.containsKey("extensionsAllowUnlocking")) {
      data->extensionsAllowUnlocking = obj["extensionsAllowUnlocking"];
    }
    if (obj.containsKey("totalDuration")) {
      data->totalDuration = obj["totalDuration"];
      //Serial.println("totalDuration: " + String(data->totalDuration));
    }
    if (obj.containsKey("sharedLock")) {
      JsonObject sl = obj["sharedLock"].as<JsonObject>();
      if (sl.containsKey("_id")) {
        const char *str = sl["_id"];
        data->sharedLockId = String(str);
        //Serial.println("sharedLockId: " + data->sharedLockId);
      }
      if (sl.containsKey("name")) {
        const char *str = sl["name"];
        data->sharedLockName = String(str);
        //Serial.println("sharedLockName: " + data->sharedLockName);
      }
    }
    if (obj.containsKey("user")) {
      JsonObject u = obj["user"].as<JsonObject>();
      if (u.containsKey("username")) {
        const char *str = u["username"];
        data->wearer = String(str);
        //Serial.println("keyholder: " + data->keyholder);
      } else {
        data->wearer = "";
      }
    } else {
      data->wearer = "";
    }
    if (obj.containsKey("keyholder")) {
      JsonObject kh = obj["keyholder"].as<JsonObject>();
      if (kh.containsKey("username")) {
        const char *str = kh["username"];
        data->keyholder = String(str);
        //Serial.println("keyholder: " + data->keyholder);
      } else {
        data->keyholder = "";
      }
    } else {
      data->keyholder = "";
    }
    data->homeActions = "";
    if (obj.containsKey("availableHomeActions")) {
      JsonArray eha = obj["availableHomeActions"].as<JsonArray>();
      for (JsonVariant v : eha) {
        if (v.containsKey("slug")) {
          const char *str = v["title"];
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
    if (obj.containsKey("extensions")) {
      JsonArray ea = obj["extensions"].as<JsonArray>();
      for (JsonVariant v : ea) {
        JsonObject ext = v.as<JsonObject>();
        if (ext.containsKey("slug")) {
          const char *str = ext["slug"];
          //Serial.println("extension : " + String(str));
          if (String(str) == "temporary-opening") {
            JsonObject ud = ext["userData"].as<JsonObject>();
            if (ud.containsKey("openedAt")) {
              if (!ud["openedAt"].isNull()) {
                const char *str = ud["openedAt"];
                int yr, mnth, d, h, m, s, ms;
                sscanf(str, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &yr, &mnth, &d, &h, &m, &s, &ms);
                data->openedAtDateTime = DateTime(yr, mnth, d, h, m, s);
                Serial.print(FPSTR(MSG_OPENED_AT));
                Serial.println(String(str));
                data->hygieneOpenAllowed = 1;
                Serial.println(FPSTR(MSG_HYGIENE_OPENING_IN_ACTION));
              }else {
                data->openedAtDateTime = DateTime(1, 0, 0, 0, 0, 0);
              }
            } else {
              data->openedAtDateTime = DateTime(1, 0, 0, 0, 0, 0);
            }
            if (ext.containsKey("config")) {
              JsonObject toc = ext["config"].as<JsonObject>();
              if (toc.containsKey("openingTime")) {
                data->openingTime = toc["openingTime"];
                //Serial.print("Hygiene opening time allowed: ");
                //Serial.println(data->openingTime);
              }
            }
            data->nextOpening = DateTime(1, 0, 0, 0, 0, 0);
            if (ext.containsKey("nbActionsRemaining")) {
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
            if (ext.containsKey("_id")) {
              const char *str = ext["_id"];
              //Serial.print("openedAt: ");
              //Serial.println(String(str));
              data->tempOpenId = String(str);
            }
          } else if (String(str) == "verification-picture") {
            JsonObject ud = ext["userData"].as<JsonObject>();
            if (ud.containsKey("currentVerificationCode")) {
              if (!ud["currentVerificationCode"].isNull()) {
                const char *str = ud["currentVerificationCode"];
                data->verificationCode = String(str);
                if (data->verificationCode != "") {
                  data->toVerify = true;
                }
              }
            }
            if (ext.containsKey("nextActionDate") && ext["nextActionDate"].isNull()) {
              data->verificationPossible = true;
              if (ext.containsKey("_id")) {
                const char *str = ext["_id"];
                data->verifExtId = String(str);
              }
            }
          }
        }
      }
    }
    data->unlockReason = "";
    if (obj.containsKey("reasonsPreventingUnlocking")) {
      JsonArray ra = obj["reasonsPreventingUnlocking"].as<JsonArray>();
      for (JsonVariant v : ra) {
        JsonObject reason = v.as<JsonObject>();
        if (reason.containsKey("reason")) {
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
    Serial.println("No Lock Set");
    data->isLockActive = false;
  }
  _doc.garbageCollect();

  Serial.println("HTTP Code: " + String(httpCode));

  return httpCode;
}

boolean ChasterClient::getLastVerificationPicture(ChasterData *data, ChasterAuth *auth) {
  Serial.println("getLastVerificationPicture()");
  _doc.garbageCollect();

  if (!data->isLockActive) {
    Serial.println("No Lock -> No Picture to get");
    return false;
  }

  String url = "https://api.chaster.app/locks/" + data->lockId + "/verification-pictures";

  Serial.println("ready to fetch");

  _http.useHTTP10(true);
  _http.setTimeout(30000);  // 30 seconds timeout
  if (!_http.begin(_client, url)) {
    Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return false;
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.GET();

  String ret = _http.getString();
  Serial.println(ret);
  _http.end();

  DeserializationError err = deserializeJson(_doc, ret);
  if (err) {
    Serial.print("deserializeJson() failed: ");
    Serial.println(err.c_str());
    return false;
  }
  if (_doc.overflowed()) {
    Serial.println("Overflowed");
  }
  Serial.println("Memory Usage: " + String(_doc.memoryUsage()) + " - " + ret.length());

  JsonArray array = _doc.as<JsonArray>();
  //Serial.println("Array size: " + String(array.size()));
  if (array.size() > 0) {
    data->isLockActive = true;
    JsonObject obj = array[0].as<JsonObject>();
    if (obj.containsKey("verificationCode")) {
      const char *str = obj["verificationCode"];
      data->lastVerificationCode = String(str);
      str = obj["submittedAt"];
      data->lastVerificationDate = String(str);
      str = obj["imageKey"];
      String fileId = String(str);
      Serial.println("Got verification with file id " + fileId);
      url = "https://api.chaster.app/files/" + fileId;

      _http.useHTTP10(true);
      _http.setTimeout(30000);  // 30 seconds timeout
      if (!_http.begin(_client, url)) {
        Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED_FILE_FETCH));
        return false;
      }
      _http.addHeader("Authorization", "Bearer " + auth->accessToken);
      _http.addHeader("Content-Type", "application/json");
      httpCode = _http.GET();

      ret = _http.getString();
      Serial.println(ret);
      _http.end();

      _doc.garbageCollect();
      err = deserializeJson(_doc, ret);
      if (err) {
        Serial.print("deserializeJson() failed: ");
        Serial.println(err.c_str());
        return false;
      }
      if (_doc.overflowed()) {
        Serial.println("Overflowed");
      }
      obj = _doc.as<JsonObject>();
      if (obj.containsKey("url")) {
        str = obj["url"];
        data->lastVerificationImage = String(str);
        Serial.println("Got image url " + data->lastVerificationImage);
        return true;
      } else {
        Serial.println("No url");
        return false;
      }
    } else {
      Serial.println("No Verification picture");
      return false;
    }
  } else {
    Serial.println("No Verification");
    return false;
  }
}

String ChasterClient::relock(ChasterData *data, ChasterAuth *auth) {
  LOGLN(FPSTR(MSG_RELOCK));
  _doc.garbageCollect();

  String url = "https://api.chaster.app/combinations/code";

  String lbn = lockBoxChasterName;
  String lockCode = this->randomString(4, true);
  String content = "{\"code\": \"" + lbn + "-" + lockCode + "\"}";

  _http.useHTTP10(true);
  _http.setTimeout(30000);  // 30 seconds timeout
  if (!_http.begin(_client, url)) {
    LOGLN(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return "";
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.POST(content);

  if (httpCode == 201) {
    deserializeJson(_doc, _http.getStream());
    if (_doc.containsKey("combinationId")) {
      _http.end();
      const char *str = _doc["combinationId"];
      String combinationId = String(str);
      url = "https://api.chaster.app/extensions/temporary-opening/" + data->lockId + "/combination";
      content = "{\"combinationId\": \"" + combinationId + "\"}";

      _http.useHTTP10(true);
      _http.setTimeout(30000);  // 30 seconds timeout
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
      LOGLN(FPSTR(MSG_NO_COMBINATION_ID));
      LOGLN(_http.getString());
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
    Serial.println("temporaryOpen()");
    _doc.garbageCollect();

    String url = "https://api.chaster.app/locks/" + data->lockId + "/extensions/" + data->tempOpenId + "/action";

    String content = "{\"action\": \"submit\", \"payload\": {}}";

    _http.useHTTP10(true);
    _http.setTimeout(30000);  // 30 seconds timeout
    if (!_http.begin(_client, url)) {
      Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED));
      return false;
    }
    _http.addHeader("Authorization", "Bearer " + auth->accessToken);
    _http.addHeader("Content-Type", "application/json");
    int httpCode = _http.POST(content);
    _http.end();

    if (httpCode == 201) {
      Serial.println("Asked for opening");
      return true;
    } else {
      Serial.println("Failed to ask for opening");
      Serial.print(_http.getString());
      return false;
    }

  } else {
    Serial.println("Opening not allowed");
    return false;
  }
}

boolean ChasterClient::unlock(ChasterData *data, ChasterAuth *auth) {
  if (data->canBeUnlocked && data->extensionsAllowUnlocking) {
    Serial.println("unlock()");
    _doc.garbageCollect();

    String url = "https://api.chaster.app/locks/" + data->lockId + "/unlock";

    String content = "";

    _http.useHTTP10(true);
    _http.setTimeout(30000);  // 30 seconds timeout
    if (!_http.begin(_client, url)) {
      Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED));
      return false;
    }
    _http.addHeader("Authorization", "Bearer " + auth->accessToken);
    _http.addHeader("Content-Type", "application/json");
    int httpCode = _http.POST(content);
    _http.end();

    if (httpCode == 201) {
      Serial.println("Asked for opening");
      return true;
    } else {
      Serial.println("Failed to ask for opening");
      Serial.print(_http.getString());
      return false;
    }

  } else {
    Serial.println("Opening not allowed");
    return false;
  }
}

String ChasterClient::newlock(ChasterData *data, ChasterAuth *auth, String sharedLock, String password) {
  Serial.println("newlock()");
  _doc.garbageCollect();

  String url = "https://api.chaster.app/combinations/code";

  String lbn = lockBoxChasterName;
  String lockCode = this->randomString(4, true);
  String content = "{\"code\": \"" + lbn + "-" + lockCode + "\"}";

  _http.useHTTP10(true);
  _http.setTimeout(30000);  // 30 seconds timeout
  if (!_http.begin(_client, url)) {
    Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return "";
  }
  _http.addHeader("Authorization", "Bearer " + auth->accessToken);
  _http.addHeader("Content-Type", "application/json");
  int httpCode = _http.POST(content);

  if (httpCode == 201) {
    deserializeJson(_doc, _http.getStream());
    _http.end();
    if (_doc.containsKey("combinationId")) {
      const char *str = _doc["combinationId"];
      String combinationId = String(str);
      url = "https://api.chaster.app/public-locks/" + sharedLock + "/create-lock";
      if (password != "") {
        content = "{\"combinationId\": \"" + combinationId + "\", \"password\": \"" + password + "\", \"isTestLock\": false}";
      } else {
        content = "{\"combinationId\": \"" + combinationId + "\", \"isTestLock\": false}";
      }
      Serial.println(content);

      _http.useHTTP10(true);
      if (!_http.begin(_client, url)) {
        Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED_CREATE_LOCK));
        return "";
      }
      _http.setTimeout(60000);
      _http.addHeader("Authorization", "Bearer " + auth->accessToken);
      _http.addHeader("Content-Type", "application/json");
      httpCode = _http.POST(content);
      _http.end();

      if (httpCode == 201) {
        return lockCode;
      } else {
        Serial.println("Failed to lock with received combination");
        Serial.print(_http.getString());
        return "";
      }
    } else {
      Serial.println(FPSTR(MSG_NO_COMBINATION_ID));
      Serial.print(_http.getString());
      _http.end();
      return "";
    }
  } else {
    Serial.println(FPSTR(MSG_COULD_NOT_SET_COMB));
    Serial.print(_http.getString());
    _http.end();
    return "";
  }
}


int ChasterClient::getToken(ChasterAuth *auth, String grantType, String code) {
  isDataCall = false;
  _doc.garbageCollect();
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
  Serial.println(content);
  _http.useHTTP10(true);
  _http.setTimeout(30000);  // 30 seconds timeout
  if (!_http.begin(_client, url)) {
    Serial.println(FPSTR(MSG_HTTP_BEGIN_FAILED));
    return 1;
  }
  _http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int httpCode = _http.POST(content);

  //Serial.print(_http.getString());

  deserializeJson(_doc, _http.getStream());
  _http.end();
  if (_doc.containsKey("access_token")) {
    const char *token = _doc["access_token"];
    auth->accessToken = String(token);
    Serial.println("access_token: " + auth->accessToken);
  }
  // "token_type":"Bearer", String tokenType;
  if (_doc.containsKey("token_type")) {
    const char *str = _doc["token_type"];
    auth->tokenType = String(str);
  }
  // "expires_in":3600, uint16_t expiresIn;
  if (_doc.containsKey("expires_in")) {
    auth->expiresIn = _doc["expires_in"];
  }
  // "refresh_token":"XX", String refreshToken;
  if (_doc.containsKey("refresh_token")) {
    const char *str = _doc["refresh_token"];
    auth->refreshToken = String(str);
    Serial.println("Refresh Token: " + auth->refreshToken);
  }
  // "scope":"user-modify-playback-state user-read-playback-state user-read-currently-playing user-read-private String scope;
  if (_doc.containsKey("scope")) {
    const char *str = _doc["scope"];
    auth->scope = String(str);
  }
  Serial.println("HTTP Code: " + String(httpCode));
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

void ChasterClient::chasterAuth(AsyncWebServerRequest *request) {
  this->stateKey = this->randomString(20, false);
  request->redirect(String("https://sso.chaster.app/auth/realms/app/protocol/openid-connect/auth?response_type=code&client_id="
                           + String(clientId)
                           + "&redirect_uri="
                           + this->redirectUri
                           + "&scope=profile%20locks%20shared_locks%20messaging&state="
                           + this->stateKey));
}

void ChasterClient::chasterAuthCallback(ChasterAuth *auth, AsyncWebServerRequest *request) {
  String returnedKey;
  if (request->hasParam("state") && request->hasParam("code")) {
    returnedKey = request->getParam("state")->value();
    if (returnedKey == this->stateKey) {
      this->authCode = request->getParam("code")->value();
      Serial.println("Received auth code " + this->authCode);
      this->getToken(auth, "authorization_code", this->authCode);
      request->redirect(String("http://") + HOSTNAME + String(".local"));
    } else {
      request->send(403, "text/plain", "Forbidden");
    }
  } else {
    request->send(400, "text/plain", "Bad Request");
  }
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
