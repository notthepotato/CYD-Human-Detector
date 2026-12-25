// The SD card code against a pretend card that's pulled out, put back, swapped, or loses power at
// every possible step. From the cyd-human-detector folder:
//
//   g++ -std=c++17 -Iinclude -Itools/host_stubs/sd host_tests/storage_tests.cpp src/storage.cpp
//       src/firmware_image.cpp src/detector.cpp -o host_tests/storage_run
//   host_tests/storage_run
#include <SD.h>

#include "detector.h"
#include "storage.h"

FakeCard card;
FakeSD SD;
FakeSerial Serial;
static uint32_t gNow = 1000;
uint32_t millis() { return gNow; }

static int failures = 0, checks = 0;
#define CHECK(cond)                                          \
  do {                                                       \
    checks++;                                                \
    if (!(cond)) {                                           \
      printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                            \
    }                                                        \
  } while (0)

using storage::Status;
static const char* kLog = "/detector/log.csv";
static const char* kConfig = "/detector/config.txt";
static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

static void testNeverHadACard() {
  card = FakeCard();
  card.pullOut();
  CHECK(storage::begin() == Status::NoCard);
  int starts = card.starts;
  for (int i = 0; i < 50; i++, gNow += 60000) CHECK(!storage::appendLog("row\n"));
  CHECK(card.starts == starts);  // doesn't keep looking for a card nobody ever used
}

static void testPulledOutAndPutBack() {
  card = FakeCard();
  CHECK(storage::begin() == Status::Ready);
  CHECK(storage::appendLog("one\n"));
  // Out and back in between two visits: the next row must not be lost.
  card.pullOut();
  card.putIn();
  CHECK(storage::appendLog("two\n") && storage::status() == Status::Ready);
  // Out for a while: says so, doesn't stall the detector by looking all the time, then recovers.
  card.pullOut();
  gNow += 100000;
  CHECK(!storage::appendLog("lost\n") && storage::status() != Status::Ready);
  int starts = card.starts;
  for (int i = 0; i < 20; i++, gNow += 1000) CHECK(!storage::appendLog("lost\n"));
  CHECK(card.starts == starts);
  card.putIn();
  gNow += 60000;
  CHECK(storage::appendLog("three\n") && storage::status() == Status::Ready);
  CHECK(card.files[kLog] == std::string(logHeader()) + "one\ntwo\nthree\n");
}

static void testLog() {
  card = FakeCard();
  storage::begin();
  // A log from an older version, with other columns, is kept beside the new one.
  card.files[kLog] = "time,distance\n1,2\n";
  CHECK(storage::remount() == Status::Ready && storage::appendLog("new\n"));
  CHECK(card.files["/detector/log-old.csv"] == "time,distance\n1,2\n");
  CHECK(card.files[kLog] == std::string(logHeader()) + "new\n");
  // A full one too.
  card.files[kLog] += std::string(4 * 1024 * 1024, 'x') + "\n";
  CHECK(storage::appendLog("after\n") && card.files[kLog] == std::string(logHeader()) + "after\n");
  CHECK(card.files["/detector/log-old.csv"].size() > 4 * 1024 * 1024);
  uint32_t size = 0;
  uint8_t buf[2000];
  CHECK(storage::logSize(size) && size == card.files[kLog].size());
  CHECK(storage::readLog(0, buf, sizeof(buf)) == (int)size && storage::readLog(size, buf, sizeof(buf)) == 0);
  CHECK(storage::readLog(size + 10, buf, sizeof(buf)) == -1);
}

// Pulls the power at every change to the card in turn: what was there before must survive.
static void testPowerCuts() {
  char text[2048];
  size_t len;
  bool tooBig;
  for (int cut = 0; cut < 8; cut++) {
    card = FakeCard();
    storage::begin();
    CHECK(storage::writeConfig("brightness = 40\n") && storage::appendLog("one\n"));
    card.writesUntilCut = cut;
    bool finished = false;
    try {
      storage::writeConfig("brightness = 70\n");
      storage::appendLog("two\n");
      finished = true;
    } catch (const PowerCut&) {
    }
    card.writesUntilCut = -1;
    card.started = false;
    CHECK(storage::begin() == Status::Ready);
    bool there = storage::readConfig(text, sizeof(text), len, tooBig);
    // Never half a file: the old one, the new one, or (cut at the worst moment) none, when the
    // settings in flash are used and it's written again.
    CHECK(!tooBig && (!there || !strcmp(text, "brightness = 40\n") || !strcmp(text, "brightness = 70\n")));
    if (!there) CHECK(card.files["/detector/config.new"] == "brightness = 70\n");
    CHECK(has(card.files[kLog], "one\n"));
    if (finished) CHECK(has(card.files[kLog], "two\n") && !strcmp(text, "brightness = 70\n"));
    CHECK(storage::writeConfig("brightness = 55\n") && card.files[kConfig] == "brightness = 55\n");
    CHECK(!card.files.count("/detector/config.new"));
  }
}

static void testConfig() {
  char text[256];
  size_t len;
  bool tooBig;
  card = FakeCard();
  storage::begin();
  CHECK(!storage::readConfig(text, sizeof(text), len, tooBig) && !tooBig);
  std::string big(400, '#');
  card.files[kConfig] = big;  // too big to read: kept, under another name
  CHECK(!storage::readConfig(text, sizeof(text), len, tooBig) && tooBig);
  CHECK(card.files["/detector/config-too-big.txt"] == big && !card.files.count(kConfig));
  card.files[kConfig] = std::string(255, '#');  // just fits
  CHECK(storage::readConfig(text, sizeof(text), len, tooBig) && len == 255 && strlen(text) == 255);
}

static std::string firmware(const char* version) {
  FILE* f = fopen("prebuilt/cyd-human-detector-update.bin", "rb");
  std::string s(4096, '\0');
  if (!f || fread(&s[0], 1, s.size(), f) != s.size()) printf("needs prebuilt/cyd-human-detector-update.bin\n");
  if (f) fclose(f);
  size_t at = kFirmwareTagOffset + offsetof(FirmwareTag, version);
  memset(&s[at], 0, sizeof(FirmwareTag::version));
  memcpy(&s[at], version, strlen(version));
  return s;
}

static void testUpdates() {
  card = FakeCard();
  storage::begin();
  CHECK(!storage::findUpdate().found && !storage::findUpdate().problem);
  card.files["/holiday.bin"] = std::string(5000, 'x');
  storage::UpdateFile u = storage::findUpdate();
  CHECK(!u.found && u.problem && !strcmp(u.name, "holiday.bin"));
  card.files["/old.bin"] = firmware("2.0.0");
  card.files["/detector/new.BIN"] = firmware("9.1.0");
  card.files["/.hidden.bin"] = firmware("9.9.9");
  card.files["/done.bin.installed"] = firmware("9.9.9");
  u = storage::findUpdate();
  CHECK(u.found && !strcmp(u.info.version, "9.1.0") && !strcmp(u.path, "/detector/new.BIN"));
  // A browser's idea of a file name, longer than fits on the screen, still installs.
  std::string name = "/cyd-human-detector-update-" + std::string(60, 'v') + " (1).bin";
  card.files[name] = firmware("9.2.0");
  u = storage::findUpdate();
  CHECK(u.found && u.path == name && !strcmp(u.info.version, "9.2.0"));
  std::string got;
  int last = -1;
  struct Ctx {
    std::string* got;
    int* last;
  } ctx = {&got, &last};
  CHECK(storage::streamFile(
      u.path, [](const uint8_t* d, size_t n, void* c) { ((Ctx*)c)->got->append((const char*)d, n); return true; }, &ctx,
      [](int percent, void* c) { *((Ctx*)c)->last = percent; }));
  CHECK(got == card.files[name] && last == 100);
  CHECK(storage::markInstalled(u.path) && card.files.count(name + ".installed"));
  CHECK(!strcmp(storage::findUpdate().info.version, "9.1.0"));  // not offered again
  card.files["/" + std::string(200, 'n') + ".bin"] = firmware("9.9.9");  // too long: skipped, no harm
  CHECK(!strcmp(storage::findUpdate().info.version, "9.1.0"));
}

static void testNoticesItsGone() {
  card = FakeCard();
  storage::begin();
  CHECK(storage::status() == storage::Status::Ready);
  uint32_t now = 1000000;
  storage::poll(now);
  CHECK(storage::status() == storage::Status::Ready);
  card.pullOut();
  storage::poll(now += 5000);  // not looked at yet
  CHECK(storage::status() == storage::Status::Ready);
  storage::poll(now += 6000);
  CHECK(storage::status() == storage::Status::NoCard);
  CHECK(!storage::appendDebug("x\n", 2));
}

static void testDebugLog() {
  card = FakeCard();
  storage::begin();
  uint32_t size = 0;
  CHECK(!storage::logSize(size, true));
  CHECK(storage::appendDebug("one\n", 4) && storage::appendDebug("two\n", 4));
  CHECK(card.files["/detector/debug.txt"] == "one\ntwo\n");
  CHECK(storage::logSize(size, true) && size == 8);
  uint8_t buf[8];
  CHECK(storage::readLog(4, buf, 8, true) == 4 && !memcmp(buf, "two\n", 4));
  card.files["/detector/debug.txt"] = std::string(5 * 1024 * 1024, 'x');
  CHECK(storage::appendDebug("new\n", 4));
  CHECK(card.files["/detector/debug.txt"] == "new\n" && card.files["/detector/debug-old.txt"].size() == 5 * 1024 * 1024);
}

static void testFullCard() {
  card = FakeCard();
  storage::begin();
  const std::string good(3000, 'g'), better(3100, 'b');
  CHECK(storage::writeConfig(good.c_str()));
  card.space = card.used("") + 1000;
  CHECK(!storage::writeConfig(better.c_str()));  // doesn't fit next to the old one
  CHECK(card.files[kConfig] == good && !card.files.count("/detector/config.new"));

  // The debug log makes room for the visits.
  card = FakeCard();
  storage::begin();
  CHECK(storage::appendLog("one\n"));
  card.files["/detector/debug-old.txt"] = std::string(5000, 'x');
  card.space = card.used("") + 2;
  CHECK(storage::appendLog("two\n"));
  CHECK(has(card.files[kLog], "one\n") && has(card.files[kLog], "\ntwo\n") && !card.files.count("/detector/debug-old.txt"));
  card.space = card.used("");  // nothing left to delete
  CHECK(!storage::appendLog("three\n") && !storage::appendDebug("x\n", 2));
  CHECK(has(card.files[kLog], "\ntwo\n"));
}

int main() {
  testNeverHadACard();
  testPulledOutAndPutBack();
  testLog();
  testPowerCuts();
  testConfig();
  testUpdates();
  testNoticesItsGone();
  testDebugLog();
  testFullCard();
  if (failures) {
    printf("%d of %d storage checks failed\n", failures, checks);
    return 1;
  }
  printf("All %d storage checks passed\n", checks);
  return 0;
}
