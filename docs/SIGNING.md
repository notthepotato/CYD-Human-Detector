# Signed updates

With this on, a detector only installs updates that **you** signed, over Wi-Fi or from an SD card. It's **off** now: any Human Detector firmware installs.

It works with two halves of a key. The public half is in the firmware, and can only check signatures. The secret half makes them, and only you have it.

## What to know first

- **If you lose the secret key, you can't make updates for the detectors that have its public half.** They can then only be updated over USB. Keep two copies in safe places, such as a USB stick in a drawer and a password manager.
- **If someone else gets it, they can make updates that your detectors accept.** Don't send it to anyone, and don't put it in this repository.
- **It doesn't stop someone with a USB cable.** They can still put any firmware on the board they hold.
- An older version you signed still installs, so going back stays possible.

## Switching it on

You need Python, and this repository on your computer.

1. Install what the tool needs: `pip install cryptography`
2. Make the key: `python tools/sign_update.py new-key`
   It puts the secret key in your user folder as `heartbeat-update-key.pem`, and the public half in `include/update_key.h`.
3. Copy the secret key to two safe places.
4. On GitHub, give it to the release builds: the repository's **Settings › Secrets and variables › Actions › New repository secret**, name `UPDATE_SIGNING_KEY`, and paste everything in the `.pem` file. GitHub doesn't show it again, not even to you.
5. Raise `FW_VERSION` in `include/firmware_image.h`, and commit both files.
6. Push to `master`. GitHub tests it, signs both `.bin` files and publishes the release by itself. If the secret is missing or is another key, the release stops instead of publishing files that detectors would refuse.

Detectors start checking once they run that version. After that, use the `.bin` files from the **releases page** for updates: the ones in `prebuilt/` aren't signed. The Windows flasher works over USB, so it isn't affected.

## By hand

```
python tools/sign_update.py sign  --key heartbeat-update-key.pem cyd-human-detector-update.bin
python tools/sign_update.py check cyd-human-detector-update.bin
```

## How it works

The signature is ECDSA P-256 over the SHA-256 of the app, in the last 80 bytes of the file: `CYDHD-SIGNATURE`, then r and s. `src/update_signature.cpp` checks it after the last byte arrives, before the new firmware is made the one to start. `tools/sign_test.py` tests all of it with a throwaway key.
