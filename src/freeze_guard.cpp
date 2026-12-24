#include "freeze_guard.h"

#include <Arduino.h>
#include <esp_rom_sys.h>
#include <esp_system.h>
#include <esp_timer.h>

namespace freeze_guard {
namespace {

constexpr int kCheckS = 5, kFrozenS = 45;  // much longer than anything that's supposed to hold up the loop
constexpr uint32_t kFrozeMark = 0xF2077E17;

volatile uint32_t gBeats = 0;
RTC_NOINIT_ATTR uint32_t gMark;  // kept through a restart, though not through a power cut
bool gFroze = false;
esp_reset_reason_t gReason = ESP_RST_UNKNOWN;

// Runs in the timer task, which has a higher priority than the main loop and can't be held up by it.
void check(void*) {
  static uint32_t seen = 0;
  static int still = 0;
  if (gBeats != seen) {
    seen = gBeats;
    still = 0;
    return;
  }
  still += kCheckS;
  if (still < kFrozenS) return;
  gMark = kFrozeMark;
  esp_rom_printf("\nThe main loop froze: restarting\n");  // not Serial, which the main loop may have locked
  esp_restart();
}

}  // namespace

void begin() {
  gReason = esp_reset_reason();
  gFroze = gReason == ESP_RST_SW && gMark == kFrozeMark;
  gMark = 0;
  esp_timer_create_args_t args = {};
  args.callback = check;
  args.name = "freeze";
  esp_timer_handle_t timer;
  if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_periodic(timer, kCheckS * 1000000ULL);
}

void alive() { gBeats = gBeats + 1; }

const char* startReason() {
  if (gFroze) return "froze, restarted by itself";
  switch (gReason) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "crashed, restarted by itself";
    case ESP_RST_BROWNOUT: return "power dipped: weak supply or cable";
    default: return "reset";
  }
}

const char* startProblem() {
  if (gFroze) return "It froze and restarted by itself";
  switch (gReason) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "It crashed and restarted by itself";
    case ESP_RST_BROWNOUT: return "Power dipped: weak supply or cable?";
    default: return nullptr;
  }
}

}  // namespace freeze_guard
