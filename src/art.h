#pragma once
#include <M5GFX.h>
#include <FS.h>

namespace art {
constexpr int SIZE = 56;
// Draws the track's cover into a SIZE x SIZE canvas. Looks inside MP3/FLAC files, then for an image in the folder.
bool load(fs::FS& fs, const String& track, M5Canvas& out);
}
