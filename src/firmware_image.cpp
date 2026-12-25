#include "firmware_image.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr uint8_t kImageMagic = 0xE9;
constexpr uint32_t kAppDescMagic = 0xABCD5432;
constexpr uint32_t kAppDescOffset = 0x20;
constexpr uint32_t kBootloaderOffset = 0x1000;  // in the full image (ESP32)

uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

// Copies a fixed-size, maybe unterminated field, keeping only printable characters.
void copyField(char* dst, size_t dstLen, const char* src, size_t srcLen) {
  size_t n = 0;
  for (size_t i = 0; i < srcLen && src[i] && n + 1 < dstLen; i++) {
    char c = src[i];
    dst[n++] = (c >= 0x20 && c < 0x7F) ? c : '?';
  }
  dst[n] = '\0';
}

}  // namespace

const char* imageCheckMessage(ImageCheck check) {
  switch (check) {
    case ImageCheck::Ok: return "OK";
    case ImageCheck::NotFirmware: return "That file isn't ESP32 firmware";
    case ImageCheck::WrongChip: return "That firmware is for a different ESP32 chip";
    case ImageCheck::OtherProgram: return "That's not Human Detector firmware";
    case ImageCheck::TooSmall: return "That file is too small to be firmware";
  }
  return "Unknown problem";
}

ImageCheck checkAppHeader(const uint8_t* app, size_t len, ImageInfo* info) {
  if (len < kImageHeaderBytes) return ImageCheck::TooSmall;
  if (app[0] != kImageMagic) return ImageCheck::NotFirmware;
  uint16_t chip = (uint16_t)(app[12] | (app[13] << 8));  // esp_image_header_t.chip_id
  if (chip != 0x0000) return ImageCheck::WrongChip;      // 0 = ESP32
  if (le32(app + kAppDescOffset) != kAppDescMagic) return ImageCheck::NotFirmware;
  const FirmwareTag* tag = reinterpret_cast<const FirmwareTag*>(app + kFirmwareTagOffset);
  if (memcmp(tag->magic, kFirmwareTagMagic, sizeof(kFirmwareTagMagic)) != 0) return ImageCheck::OtherProgram;
  if (info) {
    copyField(info->version, sizeof(info->version), tag->version, sizeof(tag->version));
    copyField(info->built, sizeof(info->built), tag->built, sizeof(tag->built));
  }
  return ImageCheck::Ok;
}

ImageCheck inspectFile(const uint8_t* start, size_t len, bool* fullImage, ImageInfo* info) {
  if (len == 0) return ImageCheck::TooSmall;
  bool full = start[0] == 0xFF;
  if (fullImage) *fullImage = full;
  if (!full) return checkAppHeader(start, len, info);
  if (len <= kBootloaderOffset) return ImageCheck::TooSmall;
  if (start[kBootloaderOffset] != kImageMagic) return ImageCheck::NotFirmware;
  if (len < kAppOffsetInFullImage + kImageHeaderBytes) return ImageCheck::TooSmall;
  return checkAppHeader(start + kAppOffsetInFullImage, len - kAppOffsetInFullImage, info);
}

int compareVersions(const char* a, const char* b) {
  for (int part = 0; part < 4; part++) {
    long x = strtol(a, (char**)&a, 10), y = strtol(b, (char**)&b, 10);
    if (x != y) return x < y ? -1 : 1;
    if (*a == '.') a++;
    if (*b == '.') b++;
    if (!*a && !*b) break;
  }
  return 0;
}

void FirmwareStream::fail(const char* message) {
  if (phase_ == Phase::Body) sink_.abort();
  phase_ = Phase::Failed;
  snprintf(message_, sizeof(message_), "%s", message);
}

bool FirmwareStream::install(const uint8_t* data, size_t len) {
  if (!len) return true;
  if (signature_) signature_->add(data, len);
  if (sink_.write(data, len)) return true;
  char why[64];
  snprintf(why, sizeof(why), "Writing failed: %s", sink_.error());
  fail(why);
  return false;
}

bool FirmwareStream::body(const uint8_t* data, size_t len) {
  if (len >= sizeof(end_)) {
    if (!install(end_, endLen_) || !install(data, len - sizeof(end_))) return false;
    memcpy(end_, data + len - sizeof(end_), sizeof(end_));
    endLen_ = sizeof(end_);
    return true;
  }
  size_t out = endLen_ + len > sizeof(end_) ? endLen_ + len - sizeof(end_) : 0;
  if (!install(end_, out)) return false;
  memmove(end_, end_ + out, endLen_ - out);
  memcpy(end_ + endLen_ - out, data, len);
  endLen_ += len - out;
  return true;
}

bool FirmwareStream::write(const uint8_t* data, size_t len) {
  while (len > 0) {
    switch (phase_) {
      case Phase::Failed:
      case Phase::Done:
        return false;

      case Phase::Start:
        if (data[0] == kImageMagic) {
          phase_ = Phase::Header;
        } else if (data[0] == 0xFF) {
          fullImage_ = true;
          phase_ = Phase::Skip;
        } else {
          fail(imageCheckMessage(ImageCheck::NotFirmware));
          return false;
        }
        break;

      case Phase::Skip: {  // the full image's bootloader and partition table: not installed
        if (received_ <= kBootloaderOffset && received_ + len > kBootloaderOffset &&
            data[kBootloaderOffset - received_] != kImageMagic) {
          fail(imageCheckMessage(ImageCheck::NotFirmware));
          return false;
        }
        size_t skip = kAppOffsetInFullImage - received_;
        if (skip > len) skip = len;
        received_ += skip;
        data += skip;
        len -= skip;
        if (received_ == kAppOffsetInFullImage) phase_ = Phase::Header;
        break;
      }

      case Phase::Header: {
        size_t take = kImageHeaderBytes - headerLen_;
        if (take > len) take = len;
        memcpy(header_ + headerLen_, data, take);
        headerLen_ += take;
        received_ += take;
        data += take;
        len -= take;
        if (headerLen_ < kImageHeaderBytes) break;
        ImageCheck check = checkAppHeader(header_, headerLen_, &info_);
        if (check != ImageCheck::Ok) {
          fail(imageCheckMessage(check));
          return false;
        }
        if (!sink_.begin()) {
          phase_ = Phase::Failed;
          snprintf(message_, sizeof(message_), "Can't start the update: %s", sink_.error());
          return false;
        }
        phase_ = Phase::Body;
        if (signature_) signature_->begin();
        if (!body(header_, headerLen_)) return false;
        break;
      }

      case Phase::Body:
        if (!body(data, len)) return false;
        received_ += len;
        len = 0;
        break;
    }
  }
  return true;
}

bool FirmwareStream::finish() {
  if (phase_ == Phase::Failed) return false;
  if (phase_ != Phase::Body) {
    fail(imageCheckMessage(ImageCheck::TooSmall));
    return false;
  }
  const FirmwareSignature* s = reinterpret_cast<const FirmwareSignature*>(end_);
  const bool isSigned = endLen_ == sizeof(end_) && !memcmp(s->magic, kSignatureMagic, sizeof(kSignatureMagic));
  if (!isSigned && !install(end_, endLen_)) return false;
  if (signature_ && !(isSigned && signature_->valid(s->value))) {
    fail(isSigned ? "This update's signature is wrong" : "This update isn't signed by the maker");
    return false;
  }
  if (!sink_.end()) {
    phase_ = Phase::Failed;
    snprintf(message_, sizeof(message_), "The firmware didn't check out: %s", sink_.error());
    return false;
  }
  phase_ = Phase::Done;
  return true;
}

void FirmwareStream::abort() {
  if (phase_ == Phase::Body) sink_.abort();
  if (phase_ != Phase::Done && phase_ != Phase::Failed) {
    phase_ = Phase::Failed;
    snprintf(message_, sizeof(message_), "Update cancelled");
  }
}
