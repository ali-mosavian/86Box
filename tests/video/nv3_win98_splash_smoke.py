#!/usr/bin/env python3
"""Verify the Windows 98 boot splash on a freshly launched NV3 guest.

Run against a headless instance with the Creative CT6730 BIOS and the stock
Windows 98 boot logo enabled. Requires Pillow.
"""
import argparse
from pathlib import Path
import sys
import tempfile

from PIL import Image, ImageStat

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/headless"))
from hl86 import Client, Error


def shows_splash(image):
    width, height = image.size
    sky = image.crop((width // 16, height // 8, width // 4, height // 3))
    red, green, blue = ImageStat.Stat(sky).mean
    return red > 90 and blue > green > red and blue - red > 25


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    parser.add_argument("--boot-timeout-ms", type=int, default=30000)
    parser.add_argument("--capture", type=Path, help="Save the verified boot splash")
    args = parser.parse_args()

    with Client(args.socket) as client, tempfile.TemporaryDirectory(prefix="nv3-splash-") as temp:
        frame = Path(temp) / "splash.png"
        while client.status()["emu_ms"] < args.boot_timeout_ms:
            client.sleep(500)
            try:
                client.screenshot(frame)
            except Error as error:
                if str(error) != "no frame yet":
                    raise
                continue
            with Image.open(frame) as screenshot:
                image = screenshot.convert("RGB")
            if not shows_splash(image):
                continue
            if image.size != (640, 400):
                width, height = image.size
                raise SystemExit(f"FAIL: boot splash is {width}x{height}, expected 640x400")
            if args.capture:
                image.save(args.capture)
            print("PASS: Windows 98 splash displayed at 640x400")
            return

        raise SystemExit("FAIL: Windows 98 boot splash was never visible")


if __name__ == "__main__":
    main()
