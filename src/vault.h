#pragma once
#include <Arduino.h>
#include <FS.h>

// Password check and file encryption. Files are AES-256-GCM under a random data key;
// the data key is stored wrapped by a key derived from the password.
namespace vault {
void begin();
bool hasPassword();
bool unlocked();
bool check(const String& pw);                    // true = correct; loads the data key
bool setPassword(const String& pw);              // new, or change (keeps the data key)
void clear();                                    // forget password and key
void lock();                                     // wipe the key from RAM
bool read(fs::FS& fs, const String& path, String& out);   // false = exists but unreadable
int setAside(fs::FS& fs);                         // rename unopenable files, returns how many
const char* why();                               // reason the last read failed
bool write(fs::FS& fs, const String& path, const String& data, bool encrypt = true);
bool sweep(fs::FS& fs, bool encrypt);            // convert every private file; false if any failed
}
