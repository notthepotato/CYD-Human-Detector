// Installing firmware (web upload or SD card) and keeping a bad update from sticking.
//
// After an update the new firmware runs "on trial": if it crashes or restarts before it has been
// running properly for a few seconds, the board goes back to the previous version by itself.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "firmware_image.h"

namespace ota {

// Arduino's Update, as somewhere for a FirmwareStream to write.
class UpdateSink : public FirmwareSink {
 public:
  bool begin() override;
  bool write(const uint8_t* data, size_t len) override;
  bool end() override;
  void abort() override;
  const char* error() override;
};

// Call once the new firmware has run for a while: no going back after this.
void confirmRunning();
// The firmware that was tried last time and didn't start (its version), or false.
bool lastUpdateRolledBack(char* version, size_t len);

}  // namespace ota
