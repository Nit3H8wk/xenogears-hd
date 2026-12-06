#!/usr/bin/env python3
"""Put the HD pack folder into ONE zip the game reads in place (no 385,000 files to copy to a phone).

    py make_pack_zip.py <pack folder> [<pack.zip>]

The zip is made with the Store method (no compression): the pictures are already compressed, and a stored entry is read
with one seek. It is zip64 (the pack is over 4 GB and 65535 files); only the pictures (.png, .bc7) go in.

On the phone, put the zip as XenogearsHD/pack.zip (beside Games/): the game reads it in place and prefers it to a
pack/ folder. With a folder of pictures elsewhere: args.txt "pack=<path>.zip".
"""
import os
import sys
import zipfile


def main() -> int:
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help"):
        print(__doc__)
        return 2
    folder = sys.argv[1]
    target = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(folder)), "pack.zip")
    if not os.path.isdir(folder):
        print("no such folder:", folder)
        return 1
    names = sorted(name for name in os.listdir(folder) if name.lower().endswith((".png", ".bc7")))
    if not names:
        print("no .png or .bc7 in", folder)
        return 1
    done = 0
    with zipfile.ZipFile(target, "w", zipfile.ZIP_STORED, allowZip64=True) as archive:
        for name in names:
            archive.write(os.path.join(folder, name), name)
            done += 1
            if done % 10000 == 0:
                print("%d / %d" % (done, len(names)), flush=True)
    print("%d pictures -> %s (%.2f GB)" % (done, target, os.path.getsize(target) / 1e9))
    return 0


if __name__ == "__main__":
    sys.exit(main())
