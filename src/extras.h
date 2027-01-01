#pragma once
#include "core.h"
#include <time.h>

// password lock
namespace lock {
void begin();              // read stored hash
void engage();             // show the lock screen
bool locked();
bool hasPassword();
void key(const Ev& e);
void update(float dt);
void draw();
void change();             // open the set / change / remove screen
}
// Wi-Fi and time
namespace net {
bool timeValid();
String clockText();        // "--:--" until synced
const char* ampm();        // "AM"/"PM" in 12-hour mode, else ""
String dateText();
void requestSync(bool force = false);
void update();             // non-blocking sync state machine
void stopSync();
bool syncing();
void yieldMemory();        // stop Wi-Fi so a decoder has room
const char* zoneName();
void cycleZone(int d);
String ssid();
String pass();
void setSsid(const String& s);
void setPass(const String& s);
}
void shakeUpdate();
App* remoteApp();
App* dropApp();
