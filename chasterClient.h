#pragma once
#include <Arduino.h>
#include <SPIFFS.h>
#include "chasterData.h"
#include <ESPAsyncWebServer.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <atomic>
#include "messages.h"


class ChasterClient {
private:

  String currentKey;
  String currentParent;
  ChasterData *data;
  ChasterAuth *auth;
  bool isDataCall;
  bool isPlaylistsCall;
  bool isUserCall;
  bool inArray;
  String rootPath[10];
  uint8_t level = 0;
  uint8_t arrayLevel = 0;
  uint16_t currentImageHeight;
  String clientId;
  String clientSecret;
  String redirectUri;
  String callbackHost;  // host typed in the browser address bar when starting the auth
  String stateKey;
  String authCode;
  std::atomic<bool> authCodePending{false};
  String trackID;
  
  // Reusable HTTP objects
  WiFiClientSecure _client;
  HTTPClient _http;
  JsonDocument _doc;  // ArduinoJson v7: grows as needed, freed by clear()

  // GET url and parse the answer into _doc, keeping only the fields of filter.
  // Returns the HTTP code (negative on local errors); _doc is valid on 200 only.
  int getJsonFiltered(ChasterAuth *auth, const String &url, JsonDocument &filter);

  // POST a JSON body. When the answer code is expectedCode and filter is given,
  // the answer is parsed into _doc. Returns the HTTP code.
  int postJson(ChasterAuth *auth, const String &url, const String &body, uint16_t timeoutMs,
               int expectedCode, JsonDocument *filter);

  // Downloads a file of a Chaster server into PSRAM. nullptr on failure.
  std::shared_ptr<StoredImage> downloadImage(ChasterAuth *auth, const String &url);

  // root certificate for api.chaster.app
  const char* root_ca= \
    "-----BEGIN CERTIFICATE-----\n" \
    "MIICCTCCAY6gAwIBAgINAgPlwGjvYxqccpBQUjAKBggqhkjOPQQDAzBHMQswCQYD\n" \
    "VQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEUMBIG\n" \
    "A1UEAxMLR1RTIFJvb3QgUjQwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAwMDAw\n" \
    "WjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2Vz\n" \
    "IExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjQwdjAQBgcqhkjOPQIBBgUrgQQAIgNi\n" \
    "AATzdHOnaItgrkO4NcWBMHtLSZ37wWHO5t5GvWvVYRg1rkDdc/eJkTBa6zzuhXyi\n" \
    "QHY7qca4R9gq55KRanPpsXI5nymfopjTX15YhmUPoYRlBtHci8nHc8iMai/lxKvR\n" \
    "HYqjQjBAMA4GA1UdDwEB/wQEAwIBhjAPBgNVHRMBAf8EBTADAQH/MB0GA1UdDgQW\n" \
    "BBSATNbrdP9JNqPV2Py1PsVq8JQdjDAKBggqhkjOPQQDAwNpADBmAjEA6ED/g94D\n" \
    "9J+uHXqnLrmvT/aDHQ4thQEd0dlq7A/Cr8deVl5c1RxYIigL9zC2L7F8AjEA8GE8\n" \
    "p/SgguMh1YQdc4acLa/KNJvxn7kjNuK8YAOdgLOaVsjh4rsUecrNIdSUtUlD\n" \
    "-----END CERTIFICATE-----\n";

public:
  ChasterClient();

  int update(ChasterData *data, ChasterAuth *auth);

  boolean getLastVerificationPicture(ChasterData *data, ChasterAuth *auth);

  boolean updateLastWheelResult(ChasterData *data, ChasterAuth *auth);

  boolean updateHabits(ChasterData *data, ChasterAuth *auth);

  DateTime parseIsoDate(const char *str);

  uint64_t parseIsoDateMs(const char *str);

  String relock(ChasterData *data, ChasterAuth *auth);

  boolean temporaryOpen(ChasterData *data, ChasterAuth *auth);

  boolean unlock(ChasterData *data, ChasterAuth *auth);

  String newlock(ChasterData *data, ChasterAuth *auth, String sharedLock, String password);

  // Creates a self-lock (no keyholder) from one of the user's own shared locks
  // used as a template, with an exact duration in seconds. Returns the
  // combination code ("" on failure); lockIdOut receives the new lock id and
  // errorOut a short message for the web status ("" when everything went well).
  String selfLock(ChasterAuth *auth, const String &sharedLockId, uint32_t durationS,
                  const String &permissionsPreset, String &lockIdOut, String &errorOut);

  // Sends a keyholding offer for lockId to the user named keyholder
  bool offerToKeyholder(ChasterAuth *auth, const String &lockId, const String &keyholder, String &errorOut);

  // Lists the user's active shared locks having the given tag (case ignored) as
  // a JSON array of {_id, name, minDuration, maxDuration}. Returns the HTTP code.
  int fetchTaggedSharedLocks(ChasterAuth *auth, const char *tag, String &jsonOut);

  int getToken(ChasterAuth *auth, String grantType, String code);

  String randomString(int ch, bool numcode);

  void chasterAuth(AsyncWebServerRequest *request);

  // Called by the web server: checks the request and stores the code only
  void chasterAuthCallback(AsyncWebServerRequest *request);

  // Called from loop(): exchanges the stored code for tokens
  bool hasPendingAuthCode();
  bool exchangePendingAuthCode(ChasterAuth *auth);

  String dowString(int dow);

  // Free the memory used by the last parsed answer (ArduinoJson v7)
  void releaseMemory();

  void setCallbackHost(String host);

};
