#!/usr/bin/env python3
"""Check that the NVIDIA Direct3D path renders and drives an NFS III race.

Use a disposable NV3 Windows 98 guest at the Hometown starting grid,
with the NVIDIA display driver active and DX5 in RGB555 mode. The
standard chase view and keyboard controls are required. Requires Pillow.
Use --image with a prepared disk to verify the two RGB555 mode fixes (requires mtools).
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/headless"))
from hl86 import Client, dos_get


def world(client, path):
    client.screenshot(path)
    with Image.open(path) as frame:
        if frame.size != (640, 480):
            raise SystemExit("FAIL: expected a 640x480 race")
        return frame.convert("RGB").crop((140, 76, 500, 360))


def check_world(frame):
    luminance = frame.convert("L").histogram()
    if sum(luminance[24:]) < frame.width * frame.height // 2:
        raise SystemExit("FAIL: the race world is mostly black")
    if sum(count > 0 for count in luminance) < 16:
        raise SystemExit("FAIL: the race world lacks visible detail")


def check_dx5_modes(disk):
    try:
        renderer = dos_get(disk, "NFS3/DRIVERS/DX5/DX5A.DLL")
    except (OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"FAIL: cannot read NFS III DX5A.DLL from {disk}") from error
    checks = (
        (0x0C25, bytes.fromhex("90 90 90 90 90"), "mode table changes RGB555 from 16 to 15 bits"),
        (0x1A96, bytes.fromhex("31 C0 90 90 90"), "mode enumeration still accepts 32-bit surfaces"),
    )
    failures = [f"  0x{offset:04x} {reason}"
                for offset, expected, reason in checks
                if renderer[offset:offset + len(expected)] != expected]
    if failures:
        raise SystemExit("FAIL: NFS III DX5 RGB555 fixture checks\n" + "\n".join(failures))
    print("PASS: DX5 keeps RGB555 at 16 bits and skips 32-bit surfaces")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    scope = parser.add_mutually_exclusive_group(required=True)
    scope.add_argument("--socket", help="check the race on a running guest")
    scope.add_argument("--image", type=Path, help="check DX5 mode selection on a prepared disk")
    args = parser.parse_args()
    if args.image:
        check_dx5_modes(args.image)
        return

    with Client(args.socket, timeout=240) as client, tempfile.TemporaryDirectory(prefix="nv3-nfs3-") as temp:
        path = Path(temp) / "race.png"
        before = world(client, path)
        check_world(before)
        client.resume()
        try:
            client.keys(keys=["Up"], delay_ms=4800)
            client.sleep(300)
            after = world(client, path)
        finally:
            client.keys(delay_ms=10)
            client.pause()
        check_world(after)
        changed = ImageChops.difference(before, after).convert("L").histogram()
        if sum(changed[12:]) < 5000:
            raise SystemExit("FAIL: the race world did not move after accelerating")
        print("PASS: the race rendered and responded to acceleration")


if __name__ == "__main__":
    main()
