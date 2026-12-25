#include "ota.h"
#include "event_log.h"

#include <Arduino.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <stdio.h>
#include <string.h>

// The Arduino core marks a new firmware as good as soon as it starts. Returning true here leaves
// that to confirmRunning(), so a firmware that crashes during start-up is rolled back.
extern "C" bool verifyRollbackLater() { return true; }

namespace ota {

bool UpdateSink::begin() { return Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH); }

bool UpdateSink::write(const uint8_t* data, size_t len) {
  return Update.write(const_cast<uint8_t*>(data), len) == len;
}

bool UpdateSink::end() { return Update.end(true); }

void UpdateSink::abort() { Update.abort(); }

const char* UpdateSink::error() { return Update.errorString(); }

void confirmRunning() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (running && esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    event_log::event("New firmware confirmed: it's running fine");
  }
}

bool lastUpdateRolledBack(char* version, size_t len) {
  const esp_partition_t* bad = esp_ota_get_last_invalid_partition();
  if (!bad) return false;
  // The tag sits at a fixed place in the image (see firmware_image.h).
  FirmwareTag tag;
  if (esp_partition_read(bad, kFirmwareTagOffset, &tag, sizeof(tag)) != ESP_OK ||
      memcmp(tag.magic, kFirmwareTagMagic, sizeof(kFirmwareTagMagic)) != 0) {
    snprintf(version, len, "?");
  } else {
    snprintf(version, len, "%.*s", (int)sizeof(tag.version), tag.version);
  }
  return true;
}

}  // namespace ota
