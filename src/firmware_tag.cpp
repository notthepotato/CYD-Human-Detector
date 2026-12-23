// The tag that marks every Human Detector build (see firmware_image.h). ESP-IDF's linker script
// puts .rodata_custom_desc right after its own app description, at offset 0x120 of the image,
// where the updater looks for it.
#include "firmware_image.h"

#if __has_include("build_time.h")
#include "build_time.h"  // written by tools/embed_web.py on every PlatformIO build
#else
#define FW_BUILT __DATE__ " " __TIME__
#endif

__attribute__((section(".rodata_custom_desc"), used)) const FirmwareTag kFirmwareTag = {
    "CYDHD-FIRMWARE", FW_VERSION, FW_BOARD, FW_BUILT, {0, 0},
};
