# LockBox
A software for creating a remotely controlled LockBox using ESP32-S3
epaper screen and an electric lock.

This version requires chaster.app to work.

![LockBox Picture](./renders/photo.jpeg)

Fot this project I used:
 * Lilygo T5-4.7-S3 e-paper board
   ( https://de.aliexpress.com/item/1005004647326743.html )
 * 3v Electric lock with integrated open/closed sensor ( https://de.aliexpress.com/item/1005002079294096.htm )
 * Push button with integrated LED
 * USB-C panel mount extension ( https://de.aliexpress.com/item/1005007792961281.html )
 * 18650 battery and socket
 * p-channel mosfet
 * resistors

## Features
 * Web page to start a session using a chaster.app shared lock ID
 * Web page and HTTP API to start a self-lock from one of your own shared
   locks used as a template, with an exact duration, optionally offered to a
   keyholder
 * Can work completely battery powered (unlock included)
 * Integration with chaster.app :
   * The box can be linked to a Chaster.app account
   * The box follows one unarchived lock of the account (see "Followed lock")
   * By default, the screen displays the state, the remaining time (or
     question marks if timer is hidden) and the lock name
   * If the Chaster.app lock is in state unlocked or temporary unlocked, the button can open the box
   * If the Chaster.app lock is not unlocked or temporary unlocked but a temporary unlock is possible, a long press (more than 10 seconds) will request a temporary unlock to Chaster.app and open the box
   * When temporary unlocked, the screen will display the remaining opening time allowed before getting a penalty
   * Automatically relock on chaster when closing the box during a
     temporary opening
   * Trigger a verification picture after re-lock if the extension is
     available.
   * When a verification code is generated on Chaster.app for a new verification picture, the code is displayed in big on the screen so the wearer can take the picture with the box and doesn't need to write codes anymore

## Followed lock

A Chaster.app account may have several unarchived locks (for example a lock
unlocked but not archived yet). The box follows one of them:

* A lock created by the box (`/chasterLock`, `/chasterSelfLock`) is followed
  at once.
* When the box follows no lock and a lock it has never seen appears, it
  follows it (the most recent one when there are several).
* The followed lock stays followed while it is in the list, also once
  unlocked ("Free").
* When the followed lock is archived or deleted, the box follows no lock and
  is free. It does not follow another lock that already existed: only a lock
  that appears afterwards.
* The followed lock and the ids of the known locks are kept in the
  preferences across a restart. They only change with a complete answer
  (HTTP 200) of Chaster.app.
* First start without anything in memory: the first lock of the list is
  followed, and all the locks of the list become known.

## HTTP API

`GET /getChasterInfo` returns the timing of the current Chaster.app lock as JSON:

```json
{
  "active": true,
  "startedAt": 1765000000000,
  "remainingMs": 273600000,
  "timerHidden": false,
  "frozen": false,
  "unlocked": false,
  "keyholder": "username"
}
```

* `active`: a Chaster.app lock is linked to the box
* `startedAt`: lock start date in epoch milliseconds (`null` when there is no lock)
* `remainingMs`: remaining time in milliseconds, `null` when the timer is hidden
  or unknown. When the lock is frozen, it is the remaining time at the moment
  it was frozen
* `timerHidden`, `frozen`: to display "Time hidden" or "Frozen" instead of a countdown
* `unlocked`: the lock was unlocked on Chaster.app but is not archived yet.
  The box is then free, `remainingMs` is `null` and `timerHidden`/`frozen`
  are `false`
* `keyholder`: username of the keyholder of the current lock, `null` for a
  self-lock or when there is no lock
* `lockId`: id of the current Chaster.app lock, `null` when there is no lock
* `screenRev`: counter increased by 1 at each update of the e-paper screen
  (1 for the first one after a start-up): the `rev` of `/screen`
* `lockCreation`: result of the last lock creation requested with
  `/chasterLock` or `/chasterSelfLock`
* `keyholderOffer`: result of the last keyholder offer (`/chasterSelfLock`
  or `/offerKeyholder`)
* `lastUpdate`: diagnostics of the last poll of the Chaster.app locks:
  `httpCode` (200 when it worked) and `at`, its date in epoch milliseconds

`lockCreation` and `keyholderOffer` are objects:

```json
{ "status": "error", "message": "Template not found" }
```

`status` is `idle` (nothing requested), `pending`, `ok` or `error`.
`message` is a short explanation when `status` is `error`, `null` otherwise.

The values are refreshed every 500 ms by the main loop.

### Start a lock from a template

`POST /chasterSelfLock` starts a self-lock (no keyholder) from one of your
own Chaster.app shared locks used as a template:

```json
{
  "sharedLock": "64f0c2a1b2c3d4e5f6a7b8c9",
  "duration": 7200,
  "offerToKeyholder": true,
  "keyholder": "username",
  "permissions": "trusted_keyholder"
}
```

* `sharedLock` (required): id of the shared lock used as a template
* `duration` (required): exact lock duration in seconds, from 60 to 2592000 (30 days)
* `offerToKeyholder` (optional, default `false`): send a keyholding offer
  once the lock is created. The keyholder still has to accept it in Chaster.app
* `keyholder` (optional): username to offer the lock to, instead of the one
  set with `/config`
* `permissions` (optional): `standard`, `trusted_keyholder` or `full_trust`,
  instead of the one set with `/config`. The permissions of a self-lock cannot
  be changed after its creation

The request body must be sent with `Content-Type: application/json`.
The box answers `202` and creates the lock in the background: follow
`lockCreation` and `keyholderOffer` in `/getChasterInfo`. It answers `400`
for an invalid value and `409` when the box is already locked or a lock
creation is in progress.

What is copied from the template: the extensions, the timer visibility, the
history time visibility and the emergency unlock setting ("wearer choice" is
copied as enabled). The template durations and dates are ignored, the lock is
always created with `allowSessionOffer` (so it can still be offered later from
Chaster.app), and bondage templates are refused.

The lock is created with `POST /locks` of the Chaster API: it is not linked
to the shared lock in Chaster.app.

### Offer the current lock to a keyholder

`POST /offerKeyholder` sends a keyholding offer for the current lock, for
example for a self-lock started without an offer:

```json
{ "keyholder": "username" }
```

The body is optional: without `keyholder`, the one set with `/config` is
used. The box answers `202` and sends the offer in the background: follow
`keyholderOffer` in `/getChasterInfo`. It answers `400` when no keyholder is
given or configured, and `409` when the box is free or a lock creation or an
offer is in progress. The offer fails when the lock already has a keyholder,
or when it was created without allowing session offers (locks started by the
box always allow them). The keyholder still has to accept it in Chaster.app.

### Templates

`GET /getSharedLocks` lists your active shared locks having the tag
`Control` (case ignored):

```json
{
  "updatedAt": 1765000000000,
  "sharedLocks": [
    { "_id": "64f0c2a1b2c3d4e5f6a7b8c9", "name": "Weekend", "minDuration": 3600, "maxDuration": 86400 }
  ]
}
```

The list is fetched at start-up, then every 10 minutes while the box is free
(every minute after a failure). `updatedAt` is the time of the last fetch in
epoch milliseconds, `null` when it has not been fetched yet.
`minDuration`/`maxDuration` are the template durations in seconds (`null`
for a template using dates), only given to pre-fill a duration.

### Configuration

`GET /config` returns the values used when a request does not give them:

```json
{ "keyholder": "username", "permissions": "trusted_keyholder" }
```

`POST /config` changes one or both of them (JSON body, `Content-Type:
application/json`). They are stored in the box preferences. An empty
`keyholder` removes the default keyholder. The default permissions are
`trusted_keyholder`.

### Screen

`GET /screen` describes the current e-paper screen as the list of the drawing
operations done since the last clear of the screen, in order:

```json
{"rev":42,"width":960,"height":540,"ops":[
 {"op":"text","x":10,"y":15,"font":"OpenSans48B","align":"left","text":"Locked"},
 {"op":"text","x":950,"y":8,"font":"OpenSans12","align":"right","fixed":true,"text":"Last updated: 21:00"},
 {"op":"rect","x":10,"y":280,"w":940,"h":250},
 {"op":"battery","x":920,"y":470,"size":50,"pct":87,"volt":"4.05"}]}
```

* `rev`: the `screenRev` of the described screen
* `text`: `x`, `y` and `align` (`left`, `right`, `center`) as given to the
  drawing function, `font` is the name of the font, `text` may contain `\n`.
  With `fixed: true` the baseline is `y` + the font ascender, otherwise `y` +
  the height of the text
* `rect`: outline of a black rectangle
* `battery`: battery icon of height `size` at `x`, `y`, with its charge in
  percent and its voltage

The list is built while drawing and published with `/getChasterInfo`: the
request never touches the e-paper.

### Other changes

`GET /chasterLock` (join someone else's shared lock) now answers `202`
before the lock is created: follow `lockCreation` in `/getChasterInfo`.

The web pages are stored in SPIFFS: after changing the files of `data/`, the
SPIFFS image has to be uploaded again.

## Dependencies

The project is known to build with the versions below. Other versions may
work, but the ones marked as **required** are hard constraints.

### Board and core

| Item | Version | Notes |
|---|---|---|
| Board | LilyGo T5-4.7-S3 (ESP32-S3) | |
| [Arduino ESP32 core](https://github.com/espressif/arduino-esp32) (`esp32:esp32`) | **2.0.17** (required: 2.0.x) | Core 3.x is not supported: the task watchdog API (`esp_task_wdt_init`) changed |
| PSRAM | **OPI PSRAM** (required) | The build stops with an error if PSRAM is not enabled |
| Flash size / partition | **8 MB, `8M with spiffs`** (`default_8MB`) | The firmware is ~1.4 MB, the web files are stored in the SPIFFS partition (offset `0x670000`, size `0x180000`) |

Example FQBN for `arduino-cli`:
`esp32:esp32:esp32s3:PSRAM=opi,FlashSize=8M,PartitionScheme=default_8MB,CDCOnBoot=cdc`

In the Arduino IDE: board "ESP32S3 Dev Module", Flash Size "8MB",
Partition Scheme "8M with spiffs", PSRAM "OPI PSRAM", USB CDC On Boot
"Enabled".

### Libraries

| Library | Tested version | Notes |
|---|---|---|
| [ArduinoJson](https://arduinojson.org/) | **7.4.2** (required: 7.x) | The code uses the v7 API (`JsonDocument`, `add<JsonObject>()`...): ArduinoJson 6 does not compile |
| [ESP Async WebServer](https://github.com/mathieucarbou/ESPAsyncWebServer) (mathieucarbou fork) | 2.10.8 | |
| [AsyncTCP](https://github.com/dvarrel/AsyncTCP) | 1.1.4 | Dependency of ESP Async WebServer |
| [LilyGo-EPD47](https://github.com/Xinyuan-LilyGO/LilyGo-EPD47) | 1.0.1 | e-paper driver (`epd_driver.h`) |
| [SensorLib](https://github.com/lewisxhe/SensorLib) | 0.3.2 | Dependency of LilyGo-EPD47 |
| [Button2](https://github.com/LennartHennigs/Button2) | 2.4.1 | Dependency of LilyGo-EPD47 |
| [RTClib](https://github.com/adafruit/RTClib) | 2.1.4 | DS3231 real time clock |
| [Adafruit BusIO](https://github.com/adafruit/Adafruit_BusIO) | 1.17.4 | Dependency of RTClib |
| [Bounce2](https://github.com/thomasfredericks/Bounce2) | 2.71 | Button and lid debouncing |

`WiFi`, `WiFiClientSecure`, `HTTPClient`, `ESPmDNS`, `Preferences` and `SPIFFS`
come with the ESP32 core.

## Build
 * Copy the file lockbox.h.dist to secrets.h and set your wifi credentials,
   your Chaster.app application id and secret, the lock name and the host name
 * In your Chaster.app developer application, allow the redirect URIs
   `http://<HOSTNAME>.local/callback` and `http://<IP of the box>/callback`
   (the callback is built from the address used to open `/auth`)
 * Compile and upload the code using Arduino IDE, or with arduino-cli:
   `arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=8M,PartitionScheme=default_8MB,CDCOnBoot=cdc" .`
 * Keep `DEBUG` set to `0` in `debug.h` for production builds
 * Build and upload the SPIFFS image with the web files, see below
 * Have fun

### Web files (SPIFFS)

The web pages (`data/`) live in the SPIFFS partition. No Arduino IDE plugin
is needed: the image is built with `mkspiffs` and written with `esptool`,
both installed with the ESP32 core. Upload it again after every change in
`data/`. Uploading the firmware does not erase it.

The tools are in the Arduino15 folder of the ESP32 core:

| OS | Folder |
|---|---|
| macOS | `~/Library/Arduino15/packages/esp32/tools` |
| Linux | `~/.arduino15/packages/esp32/tools` |
| Windows | `%LOCALAPPDATA%\Arduino15\packages\esp32\tools` |

The version folders below are the ones installed with core 2.0.17: check
yours with `ls <tools folder>/mkspiffs <tools folder>/esptool_py`.

1. Build the image from the project folder. The size `0x180000` must match
   the SPIFFS partition of `default_8MB`:

   ```bash
   TOOLS=~/Library/Arduino15/packages/esp32/tools
   $TOOLS/mkspiffs/0.2.3/mkspiffs -c data -b 4096 -p 256 -s 0x180000 LockBox_data_S3.img
   ```

2. Find the serial port of the box (macOS: `ls /dev/tty.usbmodem*`, Linux:
   `/dev/ttyACM0`, Windows: `COM3`...), close the Serial Monitor, then
   write the image at the offset of the SPIFFS partition, `0x670000`:

   ```bash
   $TOOLS/esptool_py/4.5.1/esptool --chip esp32s3 --port /dev/tty.usbmodem101 --baud 115200 write_flash -z 0x670000 LockBox_data_S3.img
   ```

   On Windows and Linux, `esptool` may be `esptool.exe` or `esptool.py`
   in the same folder. `--baud 921600` is faster if the connection is
   stable. If `esptool` cannot connect, hold BOOT, press RST, release BOOT
   and try again, then press RST to restart the box.

With another partition scheme, take the offset and size of the `spiffs`
line of its CSV file
(`<Arduino15>/packages/esp32/hardware/esp32/2.0.17/tools/partitions/`).

## Schema
Here you can find an example of a schema for this.

![LockBox Schema](./renders/schema.png)
