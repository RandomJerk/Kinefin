# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Small stand-ins for the AppImage and its .zsync file, for build/release/simulate.sh and the tests of the release scripts: an ELF64 file with named sections, whose .upd_info is what uruntime writes, and a zsync header that describes it.

usage: fake_appimage.py DIR CHANNEL
  writes DIR/Kinefin-x86_64.AppImage and DIR/Kinefin-x86_64.AppImage.zsync, the update information of the first following CHANNEL (latest, or the tag of a candidate)
"""

from __future__ import annotations

import hashlib
from pathlib import Path
import struct
import sys


APPIMAGE = "Kinefin-x86_64.AppImage"
ZSYNC = APPIMAGE + ".zsync"
# uruntime reserves 1024 bytes for the update information and pads them with NUL
UPD_INFO_BYTES = 1024


def update_info(channel: str = "latest") -> str:
    return f"gh-releases-zsync|the-beper|Kinefin|{channel}|{ZSYNC}"


def upd_field(text: str | bytes, size: int = UPD_INFO_BYTES) -> bytes:
    raw = text.encode("ascii") if isinstance(text, str) else text
    return raw.ljust(size, b"\0")


def elf_with_sections(sections: list[tuple[str, bytes]], payload: bytes = b"runtime and image\n" * 40) -> bytes:
    """An ELF64 little-endian file: the header, a payload, the data of every section, the section name table and the section header table (a null section first)"""
    body = bytearray(payload)
    names = bytearray(b"\0")
    headers = [bytes(64)]
    contents: list[tuple[int, int, int]] = []
    for name, data in sections:
        contents.append((len(names), 64 + len(body), len(data)))
        names += name.encode("ascii") + b"\0"
        body += data
    strtab_name = len(names)
    names += b".shstrtab\0"
    strtab_offset = 64 + len(body)
    body += names
    for name_offset, offset, size in contents:
        headers.append(struct.pack("<IIQQQQIIQQ", name_offset, 1, 0, 0, offset, size, 0, 0, 1, 0))
    headers.append(struct.pack("<IIQQQQIIQQ", strtab_name, 3, 0, 0, strtab_offset, len(names), 0, 0, 1, 0))
    table_offset = 64 + len(body)
    ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + bytes(8)
    header = ident + struct.pack("<HHIQQQIHHHHHH", 2, 62, 1, 0, 0, table_offset, 0, 64, 0, 0, 64, len(headers), len(headers) - 1)
    return header + bytes(body) + b"".join(headers)


def fake_appimage(info: str | bytes | None = None, payload: bytes = b"runtime and image\n" * 40) -> bytes:
    """An AppImage whose .upd_info says info (the one of a stable release by default)"""
    return elf_with_sections([(".upd_info", upd_field(update_info() if info is None else info))], payload)


def zsync_file(appimage: bytes, **fields: str | None) -> bytes:
    """The .zsync file of appimage; a keyword replaces a header field, None drops it (SHA-1 is written as SHA_1)"""
    header = {
        "zsync": "0.6.2",
        "Filename": APPIMAGE,
        "Blocksize": "4096",
        "Length": str(len(appimage)),
        "Hash-Lengths": "2,2,5",
        "URL": APPIMAGE,
        "SHA-1": hashlib.sha1(appimage).hexdigest(),
    }
    for key, value in fields.items():
        key = key.replace("_", "-")
        if value is None:
            header.pop(key)
        else:
            header[key] = value
    return ("".join(f"{key}: {value}\n" for key, value in header.items()) + "\n").encode("ascii") + b"\x00\xff binary checksums"


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    folder = Path(sys.argv[1])
    data = fake_appimage(update_info(sys.argv[2]))
    (folder / APPIMAGE).write_bytes(data)
    (folder / ZSYNC).write_bytes(zsync_file(data))
    return 0


if __name__ == "__main__":
    sys.exit(main())
