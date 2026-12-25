#!/usr/bin/env python3
"""Signed updates from end to end: a key and signatures made by sign_update.py, checked by the firmware's own
code. Works on a copy, with a throwaway key. Needs: pip install cryptography, apt install libmbedtls-dev."""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HARNESS = r"""
#include <cstdio>
#include <string>
#include "update_signature.h"
struct Sink : FirmwareSink {
  bool ended = false;
  bool begin() override { return true; }
  bool write(const uint8_t*, size_t) override { return true; }
  bool end() override { return ended = true; }
  void abort() override {}
  const char* error() override { return ""; }
};
int main(int, char** a) {
  FILE* f = fopen(a[1], "rb");
  Sink sink;
  FirmwareStream fs(sink, updateSignatureCheck());
  uint8_t b[1436];
  for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) if (!fs.write(b, n)) break;
  bool ok = fs.finish();
  puts(ok && sink.ended ? "installed" : fs.message());
}
"""


def main():
    d = tempfile.mkdtemp()
    repo = os.path.join(d, "repo")
    for sub in ("tools", "include", "src"):
        shutil.copytree(os.path.join(ROOT, sub), os.path.join(repo, sub))
    header = os.path.join(repo, "include", "update_key.h")
    with open(header, "w") as f:
        f.write('#pragma once\n#define UPDATE_KEY ""\n')
    tool = [sys.executable, os.path.join(repo, "tools", "sign_update.py")]
    with open(os.path.join(d, "harness.cpp"), "w") as f:
        f.write(HARNESS)

    def build(name):
        subprocess.check_call(["g++", "-std=c++17", "-fsanitize=address,undefined", "-I" + repo + "/include", d + "/harness.cpp",
                               repo + "/src/update_signature.cpp", repo + "/src/firmware_image.cpp", "-lmbedcrypto", "-o", d + "/" + name])
        return lambda path: subprocess.run([d + "/" + name, path], capture_output=True, text=True, check=True).stdout.strip()

    failed = 0

    def check(ok, what):
        nonlocal failed
        print(("ok    " if ok else "FAIL  ") + what)
        failed += not ok

    def damaged(path, at):
        data = bytearray(open(path, "rb").read())
        data[at] ^= 1
        with open(path + ".bad", "wb") as f:
            f.write(data)
        return path + ".bad"

    plain = [os.path.join(ROOT, "prebuilt", "cyd-human-detector-%s.bin" % k) for k in ("update", "full")]
    files = [shutil.copy(p, d) for p in plain]
    off = build("off")
    check(all(off(f) == "installed" for f in files), "without a key, unsigned firmware installs")

    subprocess.check_call(tool + ["new-key", d + "/key.pem"], stdout=subprocess.DEVNULL)
    check(subprocess.run(tool + ["new-key", d + "/key2.pem"], capture_output=True).returncode != 0, "a second key isn't made by accident")
    on = build("on")
    subprocess.check_call(tool + ["sign", "--key", d + "/key.pem"] + files, stdout=subprocess.DEVNULL)
    subprocess.check_call(tool + ["sign", "--key", d + "/key.pem"] + files, stdout=subprocess.DEVNULL)  # again: still one signature
    check(all(os.path.getsize(f) == os.path.getsize(p) + 80 for f, p in zip(files, plain)), "signing adds 80 bytes, also the second time")
    check(subprocess.run(tool + ["check"] + files, capture_output=True).returncode == 0, "the tool finds the signatures good")
    check(all(on(f) == "installed" for f in files), "signed firmware installs")
    check(all(off(f) == "installed" for f in files), "... also on a detector without a key")
    check(all("isn't signed" in on(p) for p in plain), "unsigned firmware is refused")
    check(all("wrong" in on(damaged(f, at)) for f in files for at in (-1, -64, -40, -81, 0x20000)), "a changed byte anywhere is refused")

    with open(header, "w") as f:
        f.write('#pragma once\n#define UPDATE_KEY ""\n')
    subprocess.check_call(tool + ["new-key", d + "/other.pem"], stdout=subprocess.DEVNULL)
    check(all("wrong" in build("other")(f) for f in files), "someone else's signature is refused")
    check(subprocess.run(tool + ["sign", "--key", d + "/key.pem", files[0]], capture_output=True).returncode != 0, "signing with the wrong key is refused")
    shutil.rmtree(d)
    if failed:
        sys.exit("%d signing checks failed" % failed)
    print("All signing checks passed")


main()
