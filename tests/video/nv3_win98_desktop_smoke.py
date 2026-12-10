#!/usr/bin/env python3
"""Check an installed NV3 3.37 PCI Windows 98 guest over the headless socket.

Boot a disposable VM with gfxcard=nv3_pci or nv3_ct6730 and the NVIDIA
display driver active. Configure Windows to start Explorer without a login
prompt or Startup programs such as NFS III. The guest must be running. Requires Pillow. This checks desktop startup and response to
Ctrl+Esc at the standard bottom-left taskbar.
"""
import argparse
from pathlib import Path
import sys
import tempfile

from PIL import Image, ImageChops

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/headless"))
from hl86 import Client


def start_menu_region(client, path):
    client.screenshot(path)
    with Image.open(path) as image:
        width, height = image.size
        return image.convert("RGB").crop((0, height // 2, width // 3, height))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    parser.add_argument("--boot-ms", type=int, default=35000,
                        help="emulated milliseconds to allow for Windows startup")
    args = parser.parse_args()

    with Client(args.socket) as client, tempfile.TemporaryDirectory(prefix="nv3-win98-") as temp:
        client.sleep(args.boot_ms)
        if client.status()["text_mode"]:
            raise SystemExit("FAIL: Windows did not reach graphics mode")
        frame = Path(temp) / "desktop.png"
        before = start_menu_region(client, frame)
        if before.getbbox() is None:
            raise SystemExit("FAIL: desktop/taskbar region is black")
        client.keys(keys=["Ctrl+Esc"])
        client.sleep(1000)
        after = start_menu_region(client, frame)
        changed = ImageChops.difference(before, after).convert("L")
        if sum(changed.histogram()[8:]) < 2048:
            raise SystemExit("FAIL: Ctrl+Esc did not visibly open the Start menu")
        print("PASS: Windows desktop responded to Ctrl+Esc")


if __name__ == "__main__":
    main()
