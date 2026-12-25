// Checks who made an update (see update_key.h).
#pragma once
#include "firmware_image.h"

// The check for UPDATE_KEY, or nullptr when there's no key: any Human Detector firmware is fine then.
SignatureCheck* updateSignatureCheck();

// The same, for the public key `hex` (x and y of a P-256 point: 128 hex digits).
bool signatureValid(const char* hex, const uint8_t hash[32], const uint8_t signature[64]);
