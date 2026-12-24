// Finds which parts of the image changed since the last frame, so only those go to the display.
//
// Each row is split into blocks, and what every block looked like is remembered as a 32-bit hash
// (keeping the last frame itself would take another 75 KB). Neighboring rows are sent together as
// one rectangle as long as that doesn't mean sending many unchanged pixels along with them.
//
// Plain C++ (no Arduino headers), unit-tested on a computer (host_tests/).
#pragma once
#include <stdint.h>
#include <string.h>

template <int W, int H>
class ChangedAreas {
 public:
  static constexpr int kBlocks = 4, kBlockW = W / kBlocks;
  static_assert(W % kBlocks == 0 && kBlockW % 4 == 0, "blocks are whole 32-bit words");

  // `row(y)`: the pixels of row y (one byte each, 4-byte aligned). `send(x, y, w, h)`: a rectangle to
  // send. `everything`: all of it, after the colors or the rotation changed.
  template <typename Row, typename Send>
  void update(bool everything, Row row, Send send) {
    int x0 = 0, x1 = 0, top = -1;  // the rectangle so far: columns x0..x1, from row `top`
    for (int y = 0; y < H; y++) {
      const uint8_t* p = row(y);
      int first = kBlocks, last = -1;
      for (int b = 0; b < kBlocks; b++) {
        uint32_t h = hash(p + b * kBlockW);
        if (everything || h != hash_[y][b]) {
          if (first == kBlocks) first = b;
          last = b;
        }
        hash_[y][b] = h;
      }
      if (last < 0) {
        if (top >= 0) send(x0, top, x1 - x0, y - top);
        top = -1;
        continue;
      }
      int a0 = first * kBlockW, a1 = (last + 1) * kBlockW;
      if (top >= 0) {
        int u0 = a0 < x0 ? a0 : x0, u1 = a1 > x1 ? a1 : x1, rows = y - top;
        int extra = (u1 - u0) * (rows + 1) - (x1 - x0) * rows - (a1 - a0);
        if (extra <= kRectCost) {
          x0 = u0;
          x1 = u1;
          continue;
        }
        send(x0, top, x1 - x0, rows);
      }
      x0 = a0;
      x1 = a1;
      top = y;
    }
    if (top >= 0) send(x0, top, x1 - x0, H - top);
  }

 private:
  static constexpr int kRectCost = 160;  // starting another rectangle takes about as long as this many pixels

  static uint32_t hash(const uint8_t* p) {
    const uint8_t* q = static_cast<const uint8_t*>(__builtin_assume_aligned(p, 4));
    uint32_t h = 2166136261u;
    for (int i = 0; i < kBlockW; i += 4) {  // 4 pixels at a time
      uint32_t v;
      memcpy(&v, q + i, 4);
      h = (h ^ v) * 16777619u;
      h ^= h >> 15;  // or changes in the 4th pixel would only ever reach the top bits
    }
    return h;
  }

  uint32_t hash_[H][kBlocks] = {};
};
