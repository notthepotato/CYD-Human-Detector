// SD card: the settings file (detector/config.txt), the log (detector/log.csv) and firmware
// update files. Everything works without a card. Safe to call from both the main loop and the
// web server (they take turns).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "firmware_image.h"

namespace storage {

enum class Status { NoCard, Ready, Error };

Status begin();    // at start-up
Status remount();  // after a card might have been put in or swapped
Status status();
// Call every loop: now and then it checks that the card is still there, so it's never just assumed.
void poll(uint32_t nowMs);

// config.txt. readConfig: false if there's none, or it's too big to be one: that sets tooBig, and
// it's renamed config-too-big.txt so writing a new one doesn't lose it.
bool readConfig(char* out, size_t outLen, size_t& len, bool& tooBig);
bool writeConfig(const char* text);

// Adds a row (logHeader() format) to log.csv. An old-format log is renamed log-old.csv first. If
// the card was pulled out and put back, or stumbled, it's started again and the row still gets in.
bool appendLog(const char* row);
// Adds text to debug.txt. A big one is renamed debug-old.txt first.
bool appendDebug(const char* text, size_t len);
// For the web app's downloads: log.csv, or debug.txt.
bool logSize(uint32_t& size, bool debug = false);
int readLog(uint32_t offset, uint8_t* buf, size_t len, bool debug = false);  // bytes read, -1 on error

// An update .bin in the card's top folder or in detector/ (not one already installed).
struct UpdateFile {
  bool found = false;      // a file that can be installed
  bool problem = false;    // a .bin that can't (see check)
  char path[160] = "";
  char name[40] = "";
  uint32_t size = 0;
  bool fullImage = false;
  ImageCheck check = ImageCheck::NotFirmware;
  ImageInfo info;
};
UpdateFile findUpdate();

// Streams a file to `sink` in pieces; `progress` (0..100) is called as it goes.
// Returns false if the file couldn't be read.
bool streamFile(const char* path, bool (*sink)(const uint8_t* data, size_t len, void* ctx), void* ctx,
                void (*progress)(int percent, void* ctx));
// Renames an installed update to "<name>.installed", so it isn't offered again.
bool markInstalled(const char* path);

}  // namespace storage
