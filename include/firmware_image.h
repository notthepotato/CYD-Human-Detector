// Checking a firmware .bin before it's installed (web upload or SD card).
//
// Two kinds of file are accepted:
//   - the update file (cyd-human-detector-update.bin): just the app, as PlatformIO builds it
//   - the full USB image (cyd-human-detector-full.bin): bootloader, partition table and app,
//     flashed at 0x0. Only its app part (from 0x10000) is installed.
//
// Every Human Detector build carries a FirmwareTag right after ESP-IDF's app description, at a
// fixed place in the app image. A file without it is some other program, and is refused before
// anything is written.
//
// Plain C++ (no Arduino headers), unit-tested on a computer (host_tests/).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define FW_VERSION "2.13.0"
#define FW_BOARD "ESP32-2432S028R"

struct FirmwareTag {
  char magic[16];    // kFirmwareTagMagic
  char version[16];  // "2.0.0"
  char board[16];    // "ESP32-2432S028R"
  char built[24];    // "Dec 23 2026 21:05:00"
  uint32_t reserved[2];
};
static_assert(sizeof(FirmwareTag) == 80, "FirmwareTag layout is part of the file format");

constexpr char kFirmwareTagMagic[16] = "CYDHD-FIRMWARE";
constexpr uint32_t kFirmwareTagOffset = 0x120;     // ESP-IDF puts custom app info here (after 0x20 + 256)
constexpr uint32_t kAppOffsetInFullImage = 0x10000;
constexpr size_t kImageHeaderBytes = 0x200;        // enough to check everything

// The tag compiled into this firmware (firmware_tag.cpp; only on the board).
extern const FirmwareTag kFirmwareTag;

enum class ImageCheck : uint8_t {
  Ok,
  NotFirmware,     // not an ESP32 program at all
  WrongChip,       // for a different ESP32 (S3, C3, ...)
  OtherProgram,    // an ESP32 program, but not Human Detector
  TooSmall,
};
const char* imageCheckMessage(ImageCheck check);

struct ImageInfo {
  char version[16] = "";
  char built[24] = "";
};

// `app`: the first bytes of an app image (at least kImageHeaderBytes).
ImageCheck checkAppHeader(const uint8_t* app, size_t len, ImageInfo* info);

// Quick look at the start of a .bin file (first 0x10000 + kImageHeaderBytes bytes, or all of it
// if shorter): is it something we can install, and which version?
ImageCheck inspectFile(const uint8_t* start, size_t len, bool* fullImage, ImageInfo* info);

// "2.0.1" vs "2.0.0": < 0, 0 or > 0.
int compareVersions(const char* a, const char* b);

// A signed update has this after the app: who made it, checked before it's made the one to start.
// It's left out of what's installed. Made by tools/sign_update.py.
struct FirmwareSignature {
  char magic[16];     // kSignatureMagic
  uint8_t value[64];  // ECDSA P-256 over the app's SHA-256: r, then s
};
static_assert(sizeof(FirmwareSignature) == 80, "FirmwareSignature layout is part of the file format");
constexpr char kSignatureMagic[16] = "CYDHD-SIGNATURE";

// Checks a signature. The real one is in update_signature.cpp.
class SignatureCheck {
 public:
  virtual ~SignatureCheck() {}
  virtual void begin() = 0;
  virtual void add(const uint8_t* data, size_t len) = 0;  // the app, in pieces
  virtual bool valid(const uint8_t signature[64]) = 0;
};

// Where the app goes. On the board this wraps Arduino's Update.
class FirmwareSink {
 public:
  virtual ~FirmwareSink() {}
  virtual bool begin() = 0;
  virtual bool write(const uint8_t* data, size_t len) = 0;
  virtual bool end() = 0;    // checks the image and makes it the one to start
  virtual void abort() = 0;
  virtual const char* error() = 0;
};

// Feeds a .bin, a piece at a time, into a sink: skips the bootloader part of a full image,
// checks the header before writing anything, then streams the rest. With a SignatureCheck, only an update
// with a valid signature is made the one to start; without one (nullptr), any Human Detector firmware is.
class FirmwareStream {
 public:
  explicit FirmwareStream(FirmwareSink& sink, SignatureCheck* signature = nullptr) : sink_(sink), signature_(signature) {}

  bool write(const uint8_t* data, size_t len);  // false: failed (see message())
  bool finish();                                // after the last byte; true = installed
  void abort();

  bool failed() const { return phase_ == Phase::Failed; }
  bool started() const { return phase_ == Phase::Body || phase_ == Phase::Done; }
  const char* message() const { return message_; }
  const ImageInfo& info() const { return info_; }
  bool fullImage() const { return fullImage_; }
  size_t received() const { return received_; }

 private:
  enum class Phase : uint8_t { Start, Skip, Header, Body, Done, Failed };
  void fail(const char* message);
  bool body(const uint8_t* data, size_t len);     // keeps back the end, which may be a signature
  bool install(const uint8_t* data, size_t len);

  FirmwareSink& sink_;
  SignatureCheck* signature_;
  uint8_t end_[sizeof(FirmwareSignature)];
  size_t endLen_ = 0;
  Phase phase_ = Phase::Start;
  bool fullImage_ = false;
  size_t received_ = 0;
  uint8_t header_[kImageHeaderBytes];
  size_t headerLen_ = 0;
  ImageInfo info_;
  char message_[64] = "";
};
