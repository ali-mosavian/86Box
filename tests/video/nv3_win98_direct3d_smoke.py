#!/usr/bin/env python3
"""Exercise the DxDiag 6.1a hardware cube in a Windows 98 NV3 fixture.

Use a freshly started disposable Windows 98 guest at 640x480 with the NVIDIA
3.37 display driver active, Explorer autologin, and an empty Startup folder.
Requires Pillow. The fixture must provide the Direct3D software and hardware
tests in DxDiag's Display tab.
"""
import argparse
from pathlib import Path
import sys
import tempfile

from PIL import Image, ImageChops

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/headless"))
from hl86 import Client


def capture(client, path):
    client.screenshot(path)
    with Image.open(path) as image:
        return image.convert("RGB")


def shows_cube(image):
    red, green, blue = image.split()
    for main, second, third in [(red, green, blue), (green, red, blue), (blue, red, green)]:
        excess = ImageChops.subtract(main, ImageChops.lighter(second, third))
        if sum(excess.histogram()[36:]) < 500:
            return False
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--socket", required=True)
    parser.add_argument("--boot-ms", type=int, default=39000)
    args = parser.parse_args()

    with Client(args.socket) as client, tempfile.TemporaryDirectory(prefix="nv3-d3d-") as temp:
        client.sleep(args.boot_ms)
        client.keys(keys=["Ctrl+Esc"])
        client.sleep(450)
        client.keys(text="r")
        client.sleep(500)
        client.keys(text="dxdiag", keys=["Enter"])
        client.sleep(6000)
        for _ in range(4):
            client.keys(keys=["Enter"])
            client.sleep(400)
        client.sleep(6000)
        client.keys(keys=["Alt+e"])
        client.sleep(750)

        # Confirm the software test and its result, then launch the hardware test.
        client.keys(keys=["Enter"])
        client.sleep(600)
        client.keys(keys=["Enter"])
        client.sleep(14000)
        client.keys(keys=["Enter"])
        client.sleep(600)
        client.keys(keys=["Enter"])

        # The cube has fewer than three visible faces at some angles.
        # Sample through the animation and compare two frames that both show it.
        first = None
        for _ in range(22):
            client.sleep(325)
            frame = capture(client, Path(temp) / "cube.png")
            if not shows_cube(frame):
                continue
            if first is None:
                first = frame
            elif ImageChops.difference(first, frame).getbbox():
                print("PASS: DxDiag rendered a rotating hardware cube")
                return
        if first is None:
            raise SystemExit("FAIL: DxDiag did not show a colored hardware cube")
        raise SystemExit("FAIL: hardware cube did not rotate")


if __name__ == "__main__":
    main()
