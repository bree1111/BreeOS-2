#pragma once
#include <Arduino.h>

// Playback engine: decodes on the second core so animations never stall it.
// provided by the UI: gives up screen memory before a hungry decoder starts
void freeMemoryFor(const String& ext);

namespace audio {
void begin();
bool play(const String& path, uint32_t fromByte = 0, uint32_t fromSec = 0);   // stops anything playing first
uint32_t position();             // byte offset in the file, for resuming
void stop();                     // returns once the decoder is released
void togglePause();
bool playing();                  // a file is loaded (possibly paused)
bool paused();
bool takeFinished();             // true once after a track ends by itself
String why();                  // reason for the last takeError()
bool takeError();                // true once if a file could not be decoded
float progress();                // 0..1, by file position
uint32_t elapsedSec();
uint8_t level(int i);            // recent peak levels, 0..31, i = 0..31
bool supported(const String& name);
void speakerOff();
void speakerOn();
}
