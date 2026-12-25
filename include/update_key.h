// Whose updates the detector accepts, over Wi-Fi or from the SD card.
//
// Empty: any Human Detector firmware. To accept only your own, make a key with
//   python3 tools/sign_update.py new-key
// which puts the public half here. docs/SIGNING.md explains it, and what happens if you lose the key.
#pragma once

#define UPDATE_KEY ""
