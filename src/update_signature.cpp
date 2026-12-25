#include "update_signature.h"

#include <mbedtls/ecdsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#include <stdlib.h>
#include <string.h>

#include "update_key.h"

#if MBEDTLS_VERSION_MAJOR < 3  // the tests on a computer: the same functions, by their older names
#define mbedtls_sha256_starts mbedtls_sha256_starts_ret
#define mbedtls_sha256_update mbedtls_sha256_update_ret
#define mbedtls_sha256_finish mbedtls_sha256_finish_ret
#endif

bool signatureValid(const char* hex, const uint8_t hash[32], const uint8_t signature[64]) {
  uint8_t key[65] = {0x04};  // "x and y follow"
  if (strlen(hex) != 128) return false;
  for (int i = 0; i < 64; i++) {
    char digits[3] = {hex[2 * i], hex[2 * i + 1], 0}, *end;
    key[1 + i] = (uint8_t)strtoul(digits, &end, 16);
    if (end != digits + 2) return false;
  }
  mbedtls_ecp_group curve;
  mbedtls_ecp_point point;
  mbedtls_mpi r, s;
  mbedtls_ecp_group_init(&curve);
  mbedtls_ecp_point_init(&point);
  mbedtls_mpi_init(&r);
  mbedtls_mpi_init(&s);
  const bool ok = mbedtls_ecp_group_load(&curve, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
                  mbedtls_ecp_point_read_binary(&curve, &point, key, sizeof(key)) == 0 &&
                  mbedtls_ecp_check_pubkey(&curve, &point) == 0 &&
                  mbedtls_mpi_read_binary(&r, signature, 32) == 0 &&
                  mbedtls_mpi_read_binary(&s, signature + 32, 32) == 0 &&
                  mbedtls_ecdsa_verify(&curve, hash, 32, &point, &r, &s) == 0;
  mbedtls_mpi_free(&s);
  mbedtls_mpi_free(&r);
  mbedtls_ecp_point_free(&point);
  mbedtls_ecp_group_free(&curve);
  return ok;
}

namespace {

class KeyCheck : public SignatureCheck {
 public:
  void begin() override {
    mbedtls_sha256_free(&sha_);  // an earlier upload may have stopped halfway
    mbedtls_sha256_init(&sha_);
    mbedtls_sha256_starts(&sha_, 0);
  }
  void add(const uint8_t* data, size_t len) override { mbedtls_sha256_update(&sha_, data, len); }
  bool valid(const uint8_t signature[64]) override {
    uint8_t hash[32];
    return mbedtls_sha256_finish(&sha_, hash) == 0 && signatureValid(UPDATE_KEY, hash, signature);
  }

 private:
  mbedtls_sha256_context sha_ = {};
};

}  // namespace

SignatureCheck* updateSignatureCheck() {
  static KeyCheck check;
  return UPDATE_KEY[0] ? &check : nullptr;
}
