# BreeOS 2

A pocket operating system for the **M5Stack Cardputer ADV**: music, notes, planning, books, encrypted logins and more
on a 240x135 screen and a thumb keyboard, with animated transitions and a dim, black-first look.

> **Status: v0.6, early.** It builds, and several parts have been tested in an emulator. Many screens have had
> little or no testing on real hardware. Keep backups of anything you care about.

## Contents
- [Features](#features)
- [Hardware](#hardware)
- [Install](#install)
- [microSD card](#microsd-card)
- [Controls](#controls)
- [Apps](#apps)
- [Security](#security)
- [Power and sleep](#power-and-sleep)
- [Troubleshooting](#troubleshooting)
- [Project layout](#project-layout)
- [Credits and licensing](#credits-and-licensing)

## Features
| Area | What's included |
|---|---|
| Audio | MP3, FLAC, Ogg Vorbis, WAV, AAC; favorites, playlists, resume, cover art, sleep timer, shake to skip; voice recorder |
| Organizing | Notes, to-do with reminders, calendar, contacts, quick search |
| Time | Clock, timer, 5 alarms, 12 or 24-hour |
| Tools | Calculator, unit converter, file manager, book reader, QR codes, IR TV remote |
| Security | Lock screen password, encrypted private files, password vault that types logins over USB |
| Network | Wi-Fi time sync, weather, browser file upload |
| Looks | 5 themes, 5 accent colors, 3 lock screen styles |

## Hardware
- M5Stack Cardputer ADV (ESP32-S3, 8 MB flash, no PSRAM)
- microSD card, FAT32
- 2.4 GHz Wi-Fi (optional)

The original Cardputer is not a supported target.

## Install
You need [PlatformIO](https://platformio.org/) and a USB-C data cable.

```sh
cd breeos2          # the folder containing platformio.ini
pio run -t upload
```

The first build downloads the toolchain and libraries, so it takes a while. Library versions are pinned in
`platformio.ini`; newer releases of some of them do not compile with this project.

**If the device isn't found:** unplug it, hold **G0**, plug it in, release, then upload again. Unplug and replug afterwards.

**On Linux**, if you get a permissions or protocol error, install
[PlatformIO's udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html).

### Prebuilt files
| File | Use with |
|---|---|
| `BreeOS2-M5Burner.bin` | M5Burner or a web flasher, written at `0x0` |
| `BreeOS2-Launcher.bin` | Launcher: copy to the SD card and install from its menu |

**Flashing the M5Burner file erases the password and settings.** If you have encrypted files, remove the password first.
Installing through Launcher has not been tested.

### First run
1. If the picture is sideways, press **Tab** on the lock screen until it's upright.
2. In **Settings**, choose your Wi-Fi network, time zone and city, then **Sync now**.
3. Optional: set a password (there is no recovery, see [Security](#security)).

## microSD card
Folders are created automatically.

| Folder | Contents |
|---|---|
| `/music` | Songs (up to 150, two folder levels) |
| `/music/playlists` | `.m3u` playlists |
| `/recordings` | Voice recordings |
| `/books` | `.epub` and `.txt` books |
| `/screenshots` | Screenshots (they are not encrypted) |
| `/bree` | Notes, to-dos, contacts, events, saved logins |

## Controls
| Key | Action |
|---|---|
| `;` `.` `,` `/` | Up, down, left, right |
| Enter | Open or select |
| `` ` `` | Back (also saves in editors) |
| Del, twice | Delete the selected item |
| G0 | Sleep or wake |
| Ctrl + P | Screenshot, saved to `/screenshots` as BMP |
| Ctrl + Space | Pause or resume music, from any screen |
| Ctrl + X | Stop music, from any screen |
| Ctrl + M | Memory report, saved to `/memory.txt` (also written when a song fails) |

- On the home screen, start typing to search apps, songs, contacts, to-dos and notes.
- While typing text, hold **Fn** with `;` `.` `,` `/` to move the cursor.

## Apps

### Music
Menu: Resume, All songs, Favorites, Playlists.

| Where | Keys |
|---|---|
| Now playing | Space pause, `x` stop, `,` `/` previous/next, `;` `.` volume, `s` shuffle, `r` repeat, `t` sleep timer |
| Now playing or a song list | `f` favorite, `a` add to playlist |
| Playlists | `n` new, Del twice to remove |

- The resume position is saved every 15 seconds.
- Cover art comes from MP3 (ID3v2.3/2.4) or FLAC tags, or from `cover.jpg`, `folder.jpg`, `front.jpg` or `cover.png`
  beside the songs. JPEGs must be baseline, not progressive. For Ogg, AAC and WAV, use a folder image.

### Recorder
`r` records, Enter stops. A short slice at each end is trimmed to remove key clicks, so pause briefly before speaking.

### Notes, To-do, Contacts
`n` creates a new item. In To-do, Enter or Space ticks a task, `e` edits it and `d` sets a due time
(`18:30`, `6:30pm`, or `12-31 18:30`). Reminders appear while the device is on and unlocked.

### Calendar
Arrows move between days, Enter opens a day, `n` adds an event, Tab jumps to today. To-do due dates show as dots.

### Clock
Timer and up to 5 alarms. `e` edits an alarm, Enter switches it on or off. When ringing, `s` snoozes and any other key stops.
Alarms can wake the device from sleep but **cannot ring with the power switch off**, and timing can drift during a
long sleep. Don't rely on them for anything critical.

### Calculator
Supports `+ - * x / % ^ ( )`; Enter solves. Tab opens the unit converter (`c` category, `u` unit).

### Files
Enter opens folders and plays audio, `r` renames, Del twice deletes. Folders must be empty to be deleted.
`/bree` is protected from renaming and deleting.

### Books
Reads `.txt` and `.epub` from `/books`. An EPUB is converted once, the first time you open it.
Turn pages with `,` `.` `/` `;` or Space; `f` changes the text size. Your page is remembered.
Text only: no pictures, no DRM-protected books, and non-Latin scripts show as `?`.

### QR code
Shows a code for your Wi-Fi network, a contact, or any text or link. The Wi-Fi code **contains your password**.

### Passwords
Requires a device password. Open a login, then:

| Key | Action |
|---|---|
| Enter | Edit the selected field |
| `s` | Show or hide the password |
| `g` | Generate a 16-character password |
| `u` | Type the username on the connected computer |
| `p` | Type the password |
| `b` | Type username, Tab, password |

Click the input box on the computer first. Typing assumes a **US keyboard layout** and never presses Enter.

### Weather
Set a city in Settings (`Portland` or `Portland, Oregon`). `r` refreshes. Data from [Open-Meteo](https://open-meteo.com),
fetched over plain HTTP.

### Remote
Samsung, LG and Sony TVs. Tab changes brand. `p` power, `=` `-` volume, `]` `[` channel, `m` mute,
`i` input, `h` home, `o` OK.

### File drop
Upload music and books from a browser on the same network. Open the address shown and sign in with user `bree`
and the on-screen code. It uses plain HTTP, so use it only on a network you trust.

### Settings
Brightness, volume, accent, theme, lock screen style, sleep and hibernate times, password, Wi-Fi, time zone,
clock format, city, temperature unit, shake to skip, **Set aside locked files** and **Reset device**.

**Wi-Fi** lists nearby networks (`r` rescans). Pick one and type its password; it is saved once the connection works.
"Other network..." is for hidden networks.

**Reset device** clears the password and all settings (screen rotation is kept). Type `reset` to confirm.
- *Keep my files:* notes, to-dos, contacts and events are saved unencrypted. **Saved logins are deleted.**
- *Erase my files:* also deletes everything in `/bree`. Music, books and recordings stay.

There is no reset from the lock screen. If you forget the password, reinstalling after `pio run -t erase`
removes it, but the encrypted files stay unreadable.

## Security
With a password set:
- It is asked on boot and on every wake. Repeated wrong attempts add a growing delay.
- Notes, to-dos, contacts, calendar events and saved logins are encrypted with AES-256-GCM.
- Music, recordings, books, favorites, playlists and Wi-Fi settings are **not** encrypted.

Limits to understand:
- **The encryption key is stored on the device.** Erasing the flash (`pio run -t erase`), flashing a merged image at
  `0x0`, or installing firmware that wipes settings makes encrypted files unreadable for good. Before doing any of
  these, remove the password (save an empty new password) to turn files back into plain text.
- Saved logins must be deleted before the password can be removed.
- A 4-character password is the minimum; a longer one is much harder to guess.
- The lock does not stop someone with a USB cable from reflashing the device.
- Text saved before encryption may still be recoverable from the card with forensic tools.
- This project has not had a security audit. Don't keep your most important passwords only here.

## Power and sleep
- After the idle time, or a G0 press, the device sleeps. G0 wakes it.
- Light sleep resumes where you were. After the hibernate time it enters deep sleep, and G0 restarts it.
- While music plays, only the screen turns off.
- The clock is lost when the power switch is off, until the next Wi-Fi sync.

## Troubleshooting
| Problem | What to try |
|---|---|
| Screen sideways | Tab on the lock screen |
| `old password key` | The file was encrypted under an earlier key. **Settings > Set aside locked files** renames it to `*.locked` and lets you start fresh. The old contents stay locked. |
| `needs password` | The file is encrypted and no password is unlocked |
| `card read error` | Reseat the card and restart |
| `Can't play, free RAM` | The board has no extra RAM. Try MP3, the lightest format |
| Upload can't connect | Hold G0 while plugging in |
| Computer doesn't see the keyboard after sleep | Unplug and replug USB |

## Project layout
```
platformio.ini     build settings and pinned libraries
src/main.cpp       startup, home screen, themes, sleep
src/core.h         shared types and app framework
src/apps.cpp       notes, to-do, contacts, calendar, search, settings
src/media.cpp      music player and recorder
src/audio.*        audio decoding
src/lock.cpp       lock screen
src/vault.*        encryption
src/passwords.cpp  saved logins
src/usbtype.*      USB keyboard output
src/reader.cpp     book reader
src/epub.h         EPUB to text
src/qr.cpp         QR codes
src/tools.cpp      calculator and file manager
src/alarms.*       clock, timer, alarms
src/extras.*       Wi-Fi, time, remote, file drop
src/weather.*      weather
src/art.*          cover art
```
To add an app, subclass `App` (see `core.h`), then register its name, icon and factory in `src/main.cpp`.

## Credits and licensing
Built on [M5Cardputer](https://github.com/m5stack/M5Cardputer), [M5Unified](https://github.com/m5stack/M5Unified),
[M5GFX](https://github.com/m5stack/M5GFX), [ESP8266Audio](https://github.com/earlephilhower/ESP8266Audio),
[codec-ogg](https://github.com/pschatzmann/codec-ogg),
[arduino-libvorbis-tremor](https://github.com/pschatzmann/arduino-libvorbis-tremor),
[ArduinoJson](https://arduinojson.org) and [IRremote](https://github.com/Arduino-IRremote/Arduino-IRremote).

No license has been chosen for this project yet. ESP8266Audio is GPL-3.0, so if you distribute BreeOS 2,
a GPL-3.0-compatible license is the natural choice. Check each library's terms.
