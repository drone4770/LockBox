#pragma once
#include <pgmspace.h>

// Static messages in PROGMEM to save RAM
const char MSG_LOCKED_BY[] PROGMEM = "Locked by ";
const char MSG_SELF_LOCKED[] PROGMEM = "Self Locked";
const char MSG_HYGIENE_ALLOWED[] PROGMEM = "- Hygiene opening allowed.\n";
const char MSG_CURRENT_TASK[] PROGMEM = "- Current task: ";
const char MSG_HABIT_PREFIX[] PROGMEM = "- ";
const char MSG_HABIT_LEFT[] PROGMEM = " left";
const char MSG_LAST_WHEEL[] PROGMEM = "- Wheel of fortune: ";
const char MSG_NEXT_OPENING[] PROGMEM = "- Next Hygiene Opening possible in ";
const char MSG_DAYS[] PROGMEM = "d ";
const char MSG_HOURS[] PROGMEM = "h";
const char MSG_MINUTES[] PROGMEM = "min";
const char MSG_REMAINING[] PROGMEM = " REMAINING!!";
const char MSG_TOO_LATE[] PROGMEM = "TOO LATE !";
const char MSG_LOCKED_FOR[] PROGMEM = "Locked for ";
const char MSG_FROZEN_ON[] PROGMEM = "Frozen on ";
const char MSG_TIMER_HIDDEN[] PROGMEM = "??d ??h?? (Timer hidden";
const char MSG_AND_FROZEN[] PROGMEM = " and frozen";
const char MSG_READY_TO_UNLOCK[] PROGMEM = "Ready to unlock";
const char MSG_MISSING_ACTIONS[] PROGMEM = "Missing actions to unlock";
const char MSG_UNTIL_END[] PROGMEM = " until end. ";
const char MSG_OPEN_PAREN[] PROGMEM = " (";
const char MSG_CLOSE_PAREN[] PROGMEM = ")";
const char MSG_LAST_UPDATED[] PROGMEM = "Last updated: ";
const char MSG_LOCKED_USER[] PROGMEM = "Locked User: ";
const char MSG_LOCK_TITLE[] PROGMEM = "Lock title: ";
const char MSG_PLEASE_CLOSE_LID[] PROGMEM = "PLEASE CLOSE LID!!";
const char MSG_VERIFICATION_CODE[] PROGMEM = "Verification code:";
const char MSG_WIFI_CONNECTED[] PROGMEM = "Wifi Connected.";
const char MSG_WIFI_NOT_CONNECTED[] PROGMEM = "Wifi NOT Connected.";
const char MSG_IP_ADDRESS[] PROGMEM = "IP Address: ";
const char MSG_STATUS[] PROGMEM = "Status: ";
const char MSG_OPENED_AT[] PROGMEM = "openedAt: ";
const char MSG_HYGIENE_OPENING_IN_ACTION[] PROGMEM = "Hygiene opening in action";
// Debug messages
const char MSG_HTTP_BEGIN_FAILED[] PROGMEM = "HTTP begin failed";
const char MSG_HTTP_BEGIN_FAILED_FILE_FETCH[] PROGMEM = "HTTP begin failed for file fetch";
const char MSG_HTTP_BEGIN_FAILED_CREATE_LOCK[] PROGMEM = "HTTP begin failed for create-lock";
const char MSG_RELOCK[] PROGMEM = "Relock()";
const char MSG_FAILED_LOCK_COMB[] PROGMEM = "Failed to lock with received combination";
const char MSG_NO_COMBINATION_ID[] PROGMEM = "No combinationId received";
const char MSG_COULD_NOT_SET_COMB[] PROGMEM = "Could not set new combination";
