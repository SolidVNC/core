# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Calculate a fingerprint and a catchphrase without the code of SolidVNC.

docs/encryption.md gives the method. The test program has the result.

Usage: python catchphrase.py TEXT

TEXT takes the place of the bytes of the certificate.
"""
import hashlib
import pathlib
import re
import sys

words_file = pathlib.Path(__file__).parents[2] / "src/tls/words.inc"
words = re.findall(r'"([a-z-]+)"', words_file.read_text())
fingerprint = hashlib.sha256(sys.argv[1].encode()).digest()
value = hashlib.sha256(b"SolidVNC catchphrase 1" + fingerprint).digest()
for _ in range(4095):
    value = hashlib.sha256(value).digest()
print(fingerprint.hex(":").upper())
print(*(words[int.from_bytes(value[i:i + 4], "big") % len(words)] for i in range(0, 20, 4)))
