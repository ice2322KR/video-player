#!/usr/bin/env python3
"""Verify the NSIS installer integrity CRC the same way the installer stub does.

The stub scans the file in 512-byte chunks until it finds the first header,
then CRC32s the scanned bytes, starting after the first 512-byte chunk, through length_of_all_following_data - 4, and
compares the result with the 4-byte CRC stored immediately after.
Exit status is non-zero when the check fails.
"""
import struct
import sys
import zlib

FH_SIG = 0xDEADBEEF
SIG = b"NullsoftInst"


def check(path):
    data = open(path, "rb").read()
    pos = 0
    left = len(data)
    header_at = 0
    found = False
    crc = 0
    while left > 0:
        chunk = min(left, 32768 if found else 512)
        temp = data[pos:pos + chunk]
        if len(temp) < chunk:
            return False, "truncated read"
        if not found and len(temp) >= 28:
            flags, sig = struct.unpack_from("<II", temp, 0)
            if (flags & ~15) == 0 and sig == FH_SIG and temp[8:20] == SIG:
                header_at = pos
                found = True
                following = struct.unpack_from("<I", temp, 24)[0]
                if following > left:
                    return False, "declared length exceeds file"
                if flags & 4 and not (flags & 8):
                    return True, "CRC disabled"
                left = following - 4
                if chunk > left:
                    chunk = left
        if left < len(data):
            crc = zlib.crc32(temp[:chunk], crc) & 0xFFFFFFFF
        pos += chunk
        left -= chunk
    if not found:
        return False, "NSIS header not found"
    if pos + 4 > len(data):
        return False, "CRC missing"
    stored = struct.unpack_from("<I", data, pos)[0]
    if crc != stored:
        return False, "CRC mismatch: computed %08x stored %08x" % (crc, stored)
    return True, "CRC ok %08x header@%d size %d" % (crc, header_at, len(data))


def main():
    if len(sys.argv) != 2:
        print("usage: check_nsis_crc.py <installer.exe>")
        return 2
    ok, msg = check(sys.argv[1])
    print("%s: %s" % (sys.argv[1], msg))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
