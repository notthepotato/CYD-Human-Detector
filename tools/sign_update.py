#!/usr/bin/env python3
"""Signs updates, so that detectors only install yours. See docs/SIGNING.md.

  sign_update.py new-key [FILE]        makes your secret key and puts its public half in include/update_key.h
  sign_update.py sign FILE.bin ...     signs files in place (key: --key FILE, or the text in $UPDATE_SIGNING_KEY)
  sign_update.py check FILE.bin ...    says if they're signed for include/update_key.h

Needs: pip install cryptography
"""
import argparse
import os
import re
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY_H = os.path.join(ROOT, "include", "update_key.h")
MAGIC = b"CYDHD-SIGNATURE\0"
SIZE = len(MAGIC) + 64
SHA = ec.ECDSA(hashes.SHA256())


def public_hex(key):
    n = key.public_numbers()
    return "%064x%064x" % (n.x, n.y)


def key_in_header():
    return re.search(r'#define UPDATE_KEY "([0-9a-f]*)"', open(KEY_H).read())[1]


def split(data):
    """The app inside a .bin (what the signature is about), and the signature, if it has one."""
    signature = data[-64:] if data[-SIZE:-64] == MAGIC else None
    body = data[:-SIZE] if signature else data
    app = body[0x10000:] if body[:1] == b"\xff" else body  # a full USB image starts with empty flash
    if app[:1] != b"\xe9":
        sys.exit("that isn't firmware")
    return body, app, signature


def new_key(path):
    if os.path.exists(path):
        sys.exit("%s already exists. Not overwriting a key." % path)
    if os.path.abspath(path).startswith(ROOT + os.sep):
        sys.exit("Keep the secret key outside this folder, so that it can't end up on GitHub.")
    if key_in_header():
        sys.exit("include/update_key.h already has a key. Detectors that have it won't accept updates signed with another one.")
    key = ec.generate_private_key(ec.SECP256R1())
    with open(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
        f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    text = open(KEY_H).read()
    with open(KEY_H, "w") as f:
        f.write(text.replace('#define UPDATE_KEY ""', '#define UPDATE_KEY "%s"' % public_hex(key.public_key())))
    print("Your secret key: %s\nMake two copies of it in safe places, and show it to nobody." % path)


def sign(files, path):
    pem = open(path, "rb").read() if path else os.environ.get("UPDATE_SIGNING_KEY", "").encode()
    if not pem.strip():
        sys.exit("no key: use --key FILE or $UPDATE_SIGNING_KEY")
    key = serialization.load_pem_private_key(pem, None)
    if public_hex(key.public_key()) != key_in_header():
        sys.exit("this key isn't the one in include/update_key.h: detectors would refuse the update")
    for name in files:
        with open(name, "rb") as f:
            body, app, _ = split(f.read())
        r, s = decode_dss_signature(key.sign(app, SHA))
        with open(name, "wb") as f:
            f.write(body + MAGIC + r.to_bytes(32, "big") + s.to_bytes(32, "big"))
        print("signed " + name)


def check(files):
    h = key_in_header()
    if not h:
        sys.exit("include/update_key.h has no key: detectors accept any Human Detector firmware")
    key = ec.EllipticCurvePublicNumbers(int(h[:64], 16), int(h[64:], 16), ec.SECP256R1()).public_key()
    bad = 0
    for name in files:
        with open(name, "rb") as f:
            _, app, signature = split(f.read())
        try:
            if signature is None:
                raise InvalidSignature
            key.verify(encode_dss_signature(int.from_bytes(signature[:32], "big"), int.from_bytes(signature[32:], "big")), app, SHA)
            print("good      " + name)
        except InvalidSignature:
            print(("BAD       " if signature else "unsigned  ") + name)
            bad += 1
    sys.exit(1 if bad else 0)


p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("what", choices=["new-key", "sign", "check"])
p.add_argument("files", nargs="*")
p.add_argument("--key")
a = p.parse_args()
if a.what == "new-key":
    new_key(os.path.expanduser(a.files[0] if a.files else "~/heartbeat-update-key.pem"))
elif not a.files:
    p.error("which files?")
elif a.what == "sign":
    sign(a.files, a.key)
else:
    check(a.files)
