// Where did the RAM go? Records free memory at key moments and maps the large blocks.
#pragma once
#include <FS.h>

namespace mem {
void mark(const char* label);     // remember free and largest-piece right now
void snapshot();                  // map the large blocks right now (allocates nothing)
bool write(fs::FS& fs);           // save both to /memory.txt
}
