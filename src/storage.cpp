#include "storage.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <ctype.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "detector.h"
#include "pins.h"

namespace storage {
namespace {

SPIClass gSdSpi(VSPI);
Status gStatus = Status::NoCard;
SemaphoreHandle_t gLock = nullptr;
bool gLogChecked = false;  // log.csv's header checked this session
bool gHadCard = false;     // a card worked at some point since the start
uint32_t gLastRetryMs = 0;
uint32_t gLastCheckMs = 0;
constexpr uint32_t kCheckMs = 10000;  // a card that's in is checked this often
constexpr uint32_t kRetryMs = 60000;  // a card that's gone is looked for this often, at most

const char* kDir = "/detector";
const char* kConfigPath = "/detector/config.txt";
const char* kConfigNewPath = "/detector/config.new";
const char* kConfigTooBigPath = "/detector/config-too-big.txt";
const char* kLogPath = "/detector/log.csv";
const char* kOldLogPath = "/detector/log-old.csv";
const char* kDebugPath = "/detector/debug.txt";
const char* kOldDebugPath = "/detector/debug-old.txt";
constexpr size_t kMaxLogBytes = 4 * 1024 * 1024;  // then log.csv becomes log-old.csv

struct Guard {
  Guard() {
    if (!gLock) gLock = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(gLock, portMAX_DELAY);
  }
  ~Guard() { xSemaphoreGiveRecursive(gLock); }
};

Status mount() {
  gLogChecked = false;
  if (!SD.begin(Pin::SdCs, gSdSpi, 4000000) || SD.cardType() == CARD_NONE) return Status::NoCard;
  if (!SD.exists(kDir) && !SD.mkdir(kDir)) return Status::Error;
  gHadCard = true;
  return Status::Ready;
}

bool endsWithNoCase(const char* s, const char* suffix) {
  size_t n = strlen(s), m = strlen(suffix);
  if (m > n) return false;
  for (size_t i = 0; i < m; i++) {
    if (tolower((unsigned char)s[n - m + i]) != tolower((unsigned char)suffix[i])) return false;
  }
  return true;
}

// Reads `len` bytes at `offset`; false if the file is shorter.
bool readAt(File& f, uint32_t offset, uint8_t* buf, size_t len) {
  if (!f.seek(offset)) return false;
  return f.read(buf, len) == (int)len;
}

uint32_t sizeOf(const char* path) {
  File f = SD.open(path, FILE_READ);
  if (!f) return 0;
  uint32_t n = f.size();
  f.close();
  return n;
}

// Adds to the end of a file, and looks if it got there: on a full card, writing and closing seem to work.
bool append(const char* path, const char* text, size_t len) {
  const uint32_t before = SD.exists(path) ? sizeOf(path) : 0;
  File f = SD.open(path, FILE_APPEND);
  if (!f) return false;
  f.write((const uint8_t*)text, len);
  f.close();  // close every time so pulling the power loses at most this
  return sizeOf(path) >= before + len;
}

// The debug log mustn't cost anyone their visit log or settings: its older half goes first when the card is full.
bool makeRoom() {
  if (!SD.exists(kOldDebugPath)) return false;
  Serial.println("SD card full: deleting debug-old.txt");
  return SD.remove(kOldDebugPath);
}

void inspect(const char* path, UpdateFile& out) {
  File f = SD.open(path, FILE_READ);
  if (!f) return;
  out.size = f.size();
  static uint8_t header[kImageHeaderBytes];  // static: keep 512 bytes off the stack
  uint8_t first = 0, boot = 0;
  out.check = ImageCheck::TooSmall;
  if (readAt(f, 0, &first, 1)) {
    if (first == 0xFF) {
      out.fullImage = true;
      if (!readAt(f, 0x1000, &boot, 1) || boot != 0xE9) {
        out.check = ImageCheck::NotFirmware;
      } else if (readAt(f, kAppOffsetInFullImage, header, sizeof(header))) {
        out.check = checkAppHeader(header, sizeof(header), &out.info);
      }
    } else if (readAt(f, 0, header, sizeof(header))) {
      out.check = checkAppHeader(header, sizeof(header), &out.info);
    }
  }
  f.close();
}

void scanFolder(const char* folder, UpdateFile& best) {
  File dir = SD.open(folder);
  if (!dir || !dir.isDirectory()) return;
  for (File entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    if (entry.isDirectory()) continue;
    const char* name = entry.name();
    const char* slash = strrchr(name, '/');
    if (slash) name = slash + 1;
    if (name[0] == '.' || !endsWithNoCase(name, ".bin")) continue;
    UpdateFile f;
    if (snprintf(f.path, sizeof(f.path), "%s%s%s", folder, strcmp(folder, "/") ? "/" : "", name) >= (int)sizeof(f.path)) {
      continue;  // a name this long can't be opened
    }
    snprintf(f.name, sizeof(f.name), "%s", name);
    entry.close();
    inspect(f.path, f);
    if (f.check == ImageCheck::Ok) {
      f.found = true;
      if (!best.found || compareVersions(f.info.version, best.info.version) > 0) best = f;
    } else if (!best.found && !best.problem) {
      f.problem = true;
      best = f;
    }
  }
  dir.close();
}

}  // namespace

Status begin() {
  Guard g;
  gSdSpi.begin(Pin::SdSck, Pin::SdMiso, Pin::SdMosi, Pin::SdCs);
  gStatus = mount();
  return gStatus;
}

Status remount() {
  Guard g;
  SD.end();
  gStatus = mount();
  return gStatus;
}

Status status() { return gStatus; }

bool readConfig(char* out, size_t outLen, size_t& len, bool& tooBig) {
  Guard g;
  len = 0;
  tooBig = false;
  if (gStatus != Status::Ready) return false;
  File f = SD.open(kConfigPath, FILE_READ);
  if (!f) return false;
  size_t size = f.size();
  if (size >= outLen) {
    f.close();
    Serial.printf("config.txt is too big (%u bytes): renamed config-too-big.txt\n", (unsigned)size);
    tooBig = true;
    SD.remove(kConfigTooBigPath);
    SD.rename(kConfigPath, kConfigTooBigPath);
    return false;
  }
  len = f.read((uint8_t*)out, size);
  out[len] = '\0';
  f.close();
  return true;
}

bool writeConfig(const char* text) {
  Guard g;
  if (gStatus != Status::Ready) return false;
  File f = SD.open(kConfigNewPath, FILE_WRITE);
  if (!f) return false;
  size_t n = strlen(text);
  bool ok = f.write((const uint8_t*)text, n) == n;
  f.close();
  // On a full card only part of it is there, and nothing said so. That mustn't replace the good one.
  if (!ok || sizeOf(kConfigNewPath) != n) {
    SD.remove(kConfigNewPath);
    return false;
  }
  // FAT can't rename over a file: remove the old one first. A power cut in between leaves
  // config.new, which still has everything.
  SD.remove(kConfigPath);
  return SD.rename(kConfigNewPath, kConfigPath);
}

static bool addRow(const char* row) {
  bool isNew = !SD.exists(kLogPath);
  if (!isNew) {
    File existing = SD.open(kLogPath, FILE_READ);
    bool rotate = false;
    if (existing) {
      rotate = existing.size() > kMaxLogBytes;
      if (!gLogChecked) {  // written by an older version, with other columns?
        char first[96] = "";
        size_t n = existing.readBytesUntil('\n', first, sizeof(first) - 1);
        first[n] = '\0';
        char header[96];
        snprintf(header, sizeof(header), "%s", logHeader());
        header[strcspn(header, "\n")] = '\0';
        if (n > 0 && first[n - 1] == '\r') first[n - 1] = '\0';
        rotate |= strcmp(first, header) != 0;
      }
      existing.close();
    }
    if (rotate) {
      SD.remove(kOldLogPath);
      SD.rename(kLogPath, kOldLogPath);
      isNew = true;
    }
  }
  gLogChecked = true;

  if (isNew && !append(kLogPath, logHeader(), strlen(logHeader()))) {
    SD.remove(kLogPath);  // half a header would look like another version's log
    return false;
  }
  // A row that was cut off, by a full card or a power cut, mustn't swallow this one.
  uint8_t last = '\n';
  if (File f = SD.open(kLogPath, FILE_READ)) {
    if (f.size() && f.seek(f.size() - 1)) f.read(&last, 1);
    f.close();
  }
  if (last != '\n' && !append(kLogPath, "\n", 1)) return false;
  return append(kLogPath, row, strlen(row));
}

bool appendLog(const char* row) {
  Guard g;
  if (gStatus == Status::Ready) {
    if (addRow(row) || (makeRoom() && addRow(row))) return true;
  } else if (!gHadCard || millis() - gLastRetryMs < kRetryMs) {
    return false;
  }
  // The card stumbled, or was taken out (and maybe put back): start it again, once.
  gLastRetryMs = millis();
  Serial.println("SD card: starting it again");
  if (remount() == Status::Ready) {
    if (addRow(row)) return true;
    gStatus = Status::Error;
  }
  return false;
}

bool appendDebug(const char* text, size_t len) {
  Guard g;
  if (gStatus != Status::Ready) return false;
  if (SD.exists(kDebugPath) && sizeOf(kDebugPath) > kMaxLogBytes) {
    SD.remove(kOldDebugPath);
    SD.rename(kDebugPath, kOldDebugPath);
  }
  return append(kDebugPath, text, len) || (makeRoom() && append(kDebugPath, text, len));
}

void poll(uint32_t nowMs) {
  if (gStatus != Status::Ready || nowMs - gLastCheckMs < kCheckMs) return;
  Guard g;
  gLastCheckMs = nowMs;
  static uint8_t sector[512];
  if (SD.readRAW(sector, 0)) return;
  // It may have been put back in already, or only stumbled.
  if (remount() != Status::Ready) Serial.println("SD card: gone");
}

bool logSize(uint32_t& size, bool debug) {
  Guard g;
  size = 0;
  if (gStatus != Status::Ready) return false;
  File f = SD.open(debug ? kDebugPath : kLogPath, FILE_READ);
  if (!f) return false;
  size = f.size();
  f.close();
  return true;
}

int readLog(uint32_t offset, uint8_t* buf, size_t len, bool debug) {
  Guard g;
  if (gStatus != Status::Ready) return -1;
  File f = SD.open(debug ? kDebugPath : kLogPath, FILE_READ);
  if (!f) return -1;
  int n = f.seek(offset) ? f.read(buf, len) : -1;
  f.close();
  return n;
}

UpdateFile findUpdate() {
  Guard g;
  UpdateFile best;
  if (gStatus != Status::Ready) return best;
  scanFolder("/", best);
  scanFolder(kDir, best);
  return best;
}

bool streamFile(const char* path, bool (*sink)(const uint8_t*, size_t, void*), void* ctx,
                void (*progress)(int, void*)) {
  Guard g;
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  uint32_t size = f.size(), done = 0;
  static uint8_t buf[4096];
  int lastPercent = -1;
  bool ok = true;
  while (done < size) {
    int n = f.read(buf, sizeof(buf));
    if (n <= 0) {
      ok = false;
      break;
    }
    done += n;
    if (!sink(buf, n, ctx)) break;  // the sink says why
    int percent = (int)(done * 100ULL / size);
    if (progress && percent != lastPercent) {
      lastPercent = percent;
      progress(percent, ctx);
    }
  }
  f.close();
  return ok;
}

bool markInstalled(const char* path) {
  Guard g;
  char to[sizeof(UpdateFile::path) + 12];
  snprintf(to, sizeof(to), "%s.installed", path);
  SD.remove(to);
  return SD.rename(path, to);
}

}  // namespace storage
