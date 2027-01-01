#pragma once
#include "core.h"
#include <time.h>

namespace weather {
void begin();                   // load the cached forecast
String city();
void setCity(const String& s);
bool stale();                   // needs a fetch (false if no city set)
void startFetch();              // needs Wi-Fi already connected
bool fetching();
void stopFetch();               // waits for the fetch task to end
bool current();                 // have a forecast under 6 hours old
const char* place();
void icon(int cx, int cy, int r, int code, uint16_t bg);
void statusLine();              // icon + conditions in the top bar
}
App* weatherApp();
