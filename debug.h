#pragma once
#include <Arduino.h>

// Serial debug output.
// MUST stay 0 in production: with DEBUG 1 the board needs the BOOT button to be
// flashed, and the serial output slows down the main loop.
#define DEBUG 0

// Use LOG/LOGLN/LOGF instead of Serial.print/Serial.println/Serial.printf.
// With DEBUG 0, the arguments are not evaluated and the code is removed by the compiler.
// Never log secrets (tokens, client secret, auth codes, passwords, lock codes).
#define LOG(x)         do { if (DEBUG) Serial.print(x); } while (0)
#define LOGLN(x)       do { if (DEBUG) Serial.println(x); } while (0)
#define LOGF(fmt, ...) do { if (DEBUG) Serial.printf(fmt, ##__VA_ARGS__); } while (0)
