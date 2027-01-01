#pragma once
#include "core.h"

namespace alarms {
void begin();
void update();                   // fires timers/alarms; call every frame
bool ringing();
void dismiss(bool snooze);
void draw();                     // overlay while ringing
int32_t secondsToNext();         // -1 if nothing is scheduled
void reschedule();               // after a time zone change
}
App* clockApp();
