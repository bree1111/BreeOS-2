#pragma once
#include <Arduino.h>

// Acts as a USB keyboard, only when asked to type
namespace usbtype {
void begin();
bool connected();                 // a computer is on the other end
void type(const String& s);       // US keyboard layout
void tab();
}
