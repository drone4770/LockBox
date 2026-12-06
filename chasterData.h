#pragma once

#include "RTClib.h"
#include <memory>
#include <esp_heap_caps.h>

// Picture downloaded by the box and kept in PSRAM. Shared with the web server
// through std::shared_ptr: a picture being sent stays alive until the answer
// is complete, even if a newer picture replaced it in the meantime.
struct StoredImage {
  uint8_t *bytes = nullptr;
  size_t size = 0;
  String contentType;
  ~StoredImage() {
    if (bytes != nullptr) heap_caps_free(bytes);
  }
};

#define MAX_HABITS 8

typedef struct ChasterAuth {
  // "access_token": "XXX"
  String accessToken;
  // "token_type":"Bearer",
  String tokenType;
  // "expires_in":3600,
  uint16_t expiresIn;
  // "refresh_token":"XX",
  String refreshToken;
  // "scope":"user-modify-playback-state user-read-playback-state user-read-currently-playing user-read-private
  String scope;

} ChasterAuth;

typedef struct ChasterData {
  boolean isLockActive = false;
  boolean locked = false;
  String lockedString;
  String unlockReason;
  String title;
  String lockId;
  String endDate;
  String homeActions;
  String wearer;
  char endDateStr[32];
  String tempOpenId;
  String verifExtId;
  DateTime endDateTime;
  bool hasEndDate = false;      // endDate known and visible to the wearer
  uint64_t startedAtMs = 0;     // lock start date, epoch milliseconds (0 if unknown)
  DateTime frozenAt;
  uint64_t totalDuration = 0;
  String keyholder;
  String sharedLockId;
  String sharedLockName;
  bool displayRemainingTime;
  uint16_t hygieneOpenAllowed;
  bool extensionsAllowUnlocking = false;
  bool frozen = false;
  bool canBeUnlocked = false;
  String verificationCode;
  bool toVerify = false;
  bool verificationPossible = false;
  bool canOpen = false;
  DateTime openedAtDateTime = DateTime(1, 0, 0, 0, 0, 0);
  DateTime nextOpening = DateTime(1, 0, 0, 0, 0, 0);
  uint32_t openingTime;
  uint8_t gmtplus = 0;
  String lastVerificationCode;
  String lastVerificationDate;
  String lastVerificationImageKey;                     // Chaster file key of the stored picture
  std::shared_ptr<StoredImage> lastVerificationPicture;  // nullptr when there is none
  // Tasks extension
  String currentTask;           // task selected and not completed/abandoned yet, "" if none
  // Habits (penalty extension)
  String penaltyExtId;          // _id of the penalty extension on the lock, "" if none
  String habitsHomeAction;      // title of the habits home action ("Complete your habits")
  String habitsBadge;           // badge of the habits home action, used to detect changes
  String lastHabitsBadge;
  String lastHabitsLockId;
  uint32_t lastHabitsFetch = 0;
  bool habitsLoaded = false;    // true when the habit list below is valid
  bool wheelPending = false;    // a wheel of fortune habit has not been done yet in the current period
  uint8_t habitCount = 0;
  String habitLabel[MAX_HABITS];
  uint16_t habitDone[MAX_HABITS];
  uint16_t habitRequired[MAX_HABITS];
  DateTime habitStartsAt[MAX_HABITS];
  DateTime habitEndsAt[MAX_HABITS];
  // Wheel of fortune
  bool hasWheelOfFortune = false;
  String wheelSignature;        // changes when the wheel extension state changes
  String lastWheelSignature;    // signature at the time of the last history fetch
  String lastWheelLockId;       // lock id at the time of the last history fetch
  uint32_t lastWheelFetch = 0;  // millis() of the last history fetch
  String lastWheelResult;       // text of the last wheel of fortune segment
} ChasterData;
