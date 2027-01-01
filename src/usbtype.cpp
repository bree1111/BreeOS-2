// Kept apart from core.h: the USB key names clash with the Cardputer keyboard's
#include "usbtype.h"
#include <USB.h>
#include <USBHIDKeyboard.h>

static USBHIDKeyboard keyboard;

namespace usbtype {
void begin() { keyboard.begin(); USB.begin(); }
bool connected() { return USB; }
void type(const String& s) {
    for (char c : s) { keyboard.write((uint8_t)c); delay(8); }
    keyboard.releaseAll();
}
void tab() { keyboard.write(KEY_TAB); delay(40); }
}
