// A pretend SD card, in memory, that can be pulled out, put back, or lose power at any step.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Arduino.h"
#include "SPI.h"
#define FILE_READ "r"
#define FILE_WRITE "w"
#define FILE_APPEND "a"
#define CARD_NONE 0
#define CARD_SDHC 3

struct PowerCut {};

struct FakeCard {
  std::map<std::string, std::string> files;
  std::map<std::string, bool> folders;
  bool inserted = true;
  bool started = false;    // since it was put in: a card needs starting again after losing power
  int writesUntilCut = -1;  // the power goes at this change to the card (-1: never)
  int starts = 0;
  size_t space = (size_t)-1;  // bytes that fit on it
  size_t used(const std::string& but) const {
    size_t n = 0;
    for (auto& f : files) n += f.first == but ? 0 : f.second.size();
    return n;
  }

  bool works() const { return inserted && started; }
  void change() {
    if (writesUntilCut == 0) throw PowerCut();
    if (writesUntilCut > 0) writesUntilCut--;
  }
  void pullOut() { inserted = started = false; }
  void putIn() { inserted = true; }
};
extern FakeCard card;

class File {
 public:
  File() {}
  File(const std::string& path, char mode) : h_(std::make_shared<Handle>()) {
    h_->path = path;
    h_->mode = mode;
    h_->folder = card.folders.count(path) || path == "/";
    if (mode == 'r' && !h_->folder) h_->data = card.files[path];
    if (mode == 'a') h_->data = card.files.count(path) ? card.files[path] : "";
    if (h_->folder) {
      std::string prefix = path == "/" ? "/" : path + "/";
      for (auto& f : card.files) {
        if (!f.first.compare(0, prefix.size(), prefix) && f.first.find('/', prefix.size()) == std::string::npos) h_->entries.push_back(f.first);
      }
      for (auto& f : card.folders) {
        if (path == "/") h_->entries.push_back(f.first);
      }
    }
  }
  explicit operator bool() const { return h_ != nullptr; }
  bool isDirectory() const { return h_ && h_->folder; }
  File openNextFile() {
    if (!h_ || h_->next >= h_->entries.size()) return File();
    return File(h_->entries[h_->next++], 'r');
  }
  const char* name() const { return h_ ? strrchr(h_->path.c_str(), '/') + 1 : ""; }
  size_t size() const { return h_ ? h_->data.size() : 0; }
  bool seek(uint32_t at) {
    if (!h_ || at > h_->data.size()) return false;
    h_->at = at;
    return true;
  }
  int read(uint8_t* out, size_t len) {
    if (!h_ || !card.works()) return 0;
    size_t n = std::min(len, h_->data.size() - h_->at);
    memcpy(out, h_->data.data() + h_->at, n);
    h_->at += n;
    return (int)n;
  }
  size_t readBytesUntil(char end, char* out, size_t len) {
    size_t n = 0;
    uint8_t c;
    while (n < len && read(&c, 1) == 1 && c != (uint8_t)end) out[n++] = (char)c;
    return n;
  }
  size_t write(const uint8_t* data, size_t len) {
    if (!h_ || !card.works()) return 0;
    h_->data.append((const char*)data, len);
    return len;
  }
  size_t print(const char* s) { return write((const uint8_t*)s, strlen(s)); }
  void close() {  // what was written only counts now, like on a real card
    if (h_ && h_->mode != 'r' && card.works()) {
      card.change();
      const size_t room = card.space - std::min(card.space, card.used(h_->path));  // full: cut off, without an error
      card.files[h_->path] = h_->data.substr(0, room);
    }
    h_.reset();
  }

 private:
  struct Handle {
    std::string path, data;
    char mode = 'r';
    size_t at = 0, next = 0;
    bool folder = false;
    std::vector<std::string> entries;
  };
  std::shared_ptr<Handle> h_;
};

struct FakeSD {
  bool begin(int, SPIClass&, int) {
    card.starts++;
    card.started = card.inserted;
    return card.started;
  }
  bool readRAW(uint8_t*, uint32_t) { return card.works(); }
  void end() { card.started = false; }
  int cardType() { return card.works() ? CARD_SDHC : CARD_NONE; }
  bool exists(const char* p) { return card.works() && (card.files.count(p) || card.folders.count(p)); }
  bool mkdir(const char* p) {
    if (!card.works()) return false;
    card.change();
    card.folders[p] = true;
    return true;
  }
  bool remove(const char* p) {
    if (!exists(p)) return false;
    card.change();
    return card.files.erase(p) > 0;
  }
  bool rename(const char* from, const char* to) {  // like FAT: not over a file that's there
    if (!exists(from) || exists(to)) return false;
    card.change();
    card.files[to] = card.files[from];
    card.files.erase(from);
    return true;
  }
  File open(const char* p, const char* mode = FILE_READ) {
    if (!card.works()) return File();
    if (*mode == 'r' && strcmp(p, "/") && !exists(p)) return File();
    if (*mode == 'w') {  // starts empty right away
      card.change();
      card.files[p] = "";
    }
    return File(p, *mode);
  }
};
extern FakeSD SD;
