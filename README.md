# NVIDIA end gate screenshots

One frame per chip, OS image and test from the end gate on one build (Windows 98 SE, Windows XP SP3 and XP with the June 2010 DirectX, Linux). A missing cell is a test the driver does not run there (see the compatibility matrix). Frames are scaled to 512 pixels wide.

## NV3 (RIVA 128, PCI)

| Image | Desktop | DxDiag | 3DMark2000 | NFS III | Quake III |
|---|---|---|---|---|---|
| nv3-win98-nv337 | ![desktop](nv3-pci/nv3-win98-nv337-desktop.jpg)<br>pass | ![dxdiag](nv3-pci/nv3-win98-nv337-dxdiag.jpg)<br>pass | ![3dmark](nv3-pci/nv3-win98-nv337-3dmark.jpg)<br>879 3D marks | ![nfs3](nv3-pci/nv3-win98-nv337-nfs3.jpg)<br>full lap | ![quake3](nv3-pci/nv3-win98-nv337-quake3.jpg)<br>23.1 fps |
| nv3-xp-inbox | ![desktop](nv3-pci/nv3-xp-inbox-desktop.jpg)<br>pass | ![dxdiag](nv3-pci/nv3-xp-inbox-dxdiag.jpg)<br>DirectDraw pass; Direct3D not available (driver) |  |  | ![quake3](nv3-pci/nv3-xp-inbox-quake3.jpg)<br>N/A (driver) |
| nv3-xp-inbox-dxjun2010 | ![desktop](nv3-pci/nv3-xp-inbox-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv3-pci/nv3-xp-inbox-dxjun2010-dxdiag.jpg)<br>DirectDraw pass; Direct3D not available (driver) |  |  | ![quake3](nv3-pci/nv3-xp-inbox-dxjun2010-quake3.jpg)<br>N/A (driver) |

| Linux image | Job | Frame | Result |
|---|---|---|---|
| linux-squeeze-open | open-nv3 | ![open-nv3](nv3-pci/linux-squeeze-open-open-nv3.jpg) | pass |
| linux-squeeze-open | open-nv3-lowdepth | ![open-nv3-lowdepth](nv3-pci/linux-squeeze-open-open-nv3-lowdepth.jpg) | pass |
| linux-woody-utahglx | g-woody | ![g-woody](nv3-pci/linux-woody-utahglx-g-woody.jpg) | q3 6.8 fps |
| linux-woody-utahglx | woody-fb | ![woody-fb](nv3-pci/linux-woody-utahglx-woody-fb.jpg) | pass |
| linux-woody-utahglx | woody-gltrace | ![woody-gltrace](nv3-pci/linux-woody-utahglx-woody-gltrace.jpg) | glxgears 340 fps |
| linux-woody-utahglx | woody-x | ![woody-x](nv3-pci/linux-woody-utahglx-woody-x.jpg) | glxgears 360 fps |

## NV3 (RIVA 128, CT6730 AGP)

| Image | Desktop | DxDiag | 3DMark2000 | NFS III | Quake III |
|---|---|---|---|---|---|
| nv3-win98-nv337 | ![desktop](nv3-ct6730/nv3-win98-nv337-desktop.jpg)<br>pass | ![dxdiag](nv3-ct6730/nv3-win98-nv337-dxdiag.jpg)<br>pass | ![3dmark](nv3-ct6730/nv3-win98-nv337-3dmark.jpg)<br>687 3D marks | ![nfs3](nv3-ct6730/nv3-win98-nv337-nfs3.jpg)<br>full lap | ![quake3](nv3-ct6730/nv3-win98-nv337-quake3.jpg)<br>23.1 fps |
| nv3-xp-inbox | ![desktop](nv3-ct6730/nv3-xp-inbox-desktop.jpg)<br>pass | ![dxdiag](nv3-ct6730/nv3-xp-inbox-dxdiag.jpg)<br>DirectDraw pass; Direct3D not available (driver) |  |  | ![quake3](nv3-ct6730/nv3-xp-inbox-quake3.jpg)<br>N/A (driver) |
| nv3-xp-inbox-dxjun2010 | ![desktop](nv3-ct6730/nv3-xp-inbox-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv3-ct6730/nv3-xp-inbox-dxjun2010-dxdiag.jpg)<br>DirectDraw pass; Direct3D not available (driver) |  |  | ![quake3](nv3-ct6730/nv3-xp-inbox-dxjun2010-quake3.jpg)<br>N/A (driver) |

| Linux image | Job | Frame | Result |
|---|---|---|---|
| linux-squeeze-open | open-nv3 | ![open-nv3](nv3-ct6730/linux-squeeze-open-open-nv3.jpg) | pass |
| linux-squeeze-open | open-nv3-lowdepth | ![open-nv3-lowdepth](nv3-ct6730/linux-squeeze-open-open-nv3-lowdepth.jpg) | pass |
| linux-woody-utahglx | g-woody | ![g-woody](nv3-ct6730/linux-woody-utahglx-g-woody.jpg) | q3 16.2 fps |
| linux-woody-utahglx | woody-fb | ![woody-fb](nv3-ct6730/linux-woody-utahglx-woody-fb.jpg) | pass |
| linux-woody-utahglx | woody-gltrace | ![woody-gltrace](nv3-ct6730/linux-woody-utahglx-woody-gltrace.jpg) | glxgears 320 fps |
| linux-woody-utahglx | woody-x | ![woody-x](nv3-ct6730/linux-woody-utahglx-woody-x.jpg) | glxgears 340 fps |

## NV4 (TNT)

| Image | Desktop | DxDiag | 3DMark2000 | NFS III | Quake III |
|---|---|---|---|---|---|
| nv4-win98-7184 | ![desktop](nv4/nv4-win98-7184-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-win98-7184-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-win98-7184-3dmark.jpg)<br>N/A (driver) | ![nfs3](nv4/nv4-win98-7184-nfs3.jpg)<br>N/A (driver) | ![quake3](nv4/nv4-win98-7184-quake3.jpg)<br>32.7 fps |
| nv4-win98-det368 | ![desktop](nv4/nv4-win98-det368-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-win98-det368-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-win98-det368-3dmark.jpg)<br>1166 3D marks | ![nfs3](nv4/nv4-win98-det368-nfs3.jpg)<br>full lap | ![quake3](nv4/nv4-win98-det368-quake3.jpg)<br>41.8 fps |
| nv4-xp-2957 | ![desktop](nv4/nv4-xp-2957-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-2957-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-2957-3dmark.jpg)<br>1127 3D marks | ![nfs3](nv4/nv4-xp-2957-nfs3.jpg)<br>full lap | ![quake3](nv4/nv4-xp-2957-quake3.jpg)<br>43.5 fps |
| nv4-xp-2957-dxjun2010 | ![desktop](nv4/nv4-xp-2957-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-2957-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-2957-dxjun2010-3dmark.jpg)<br>1128 3D marks |  | ![quake3](nv4/nv4-xp-2957-dxjun2010-quake3.jpg)<br>43.5 fps |
| nv4-xp-6177 | ![desktop](nv4/nv4-xp-6177-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-6177-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-6177-3dmark.jpg)<br>1117 3D marks | ![nfs3](nv4/nv4-xp-6177-nfs3.jpg)<br>full lap | ![quake3](nv4/nv4-xp-6177-quake3.jpg)<br>33.0 fps |
| nv4-xp-6177-dxjun2010 | ![desktop](nv4/nv4-xp-6177-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-6177-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-6177-dxjun2010-3dmark.jpg)<br>1117 3D marks |  | ![quake3](nv4/nv4-xp-6177-dxjun2010-quake3.jpg)<br>33.0 fps |
| nv4-xp-650 | ![desktop](nv4/nv4-xp-650-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-650-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-650-3dmark.jpg)<br>1139 3D marks | ![nfs3](nv4/nv4-xp-650-nfs3.jpg)<br>full lap | ![quake3](nv4/nv4-xp-650-quake3.jpg)<br>41.4 fps |
| nv4-xp-650-dxjun2010 | ![desktop](nv4/nv4-xp-650-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-650-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-650-dxjun2010-3dmark.jpg)<br>1139 3D marks |  | ![quake3](nv4/nv4-xp-650-dxjun2010-quake3.jpg)<br>41.4 fps |
| nv4-xp-7214 | ![desktop](nv4/nv4-xp-7214-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-7214-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-7214-3dmark.jpg)<br>1116 3D marks |  | ![quake3](nv4/nv4-xp-7214-quake3.jpg)<br>32.5 fps |
| nv4-xp-7214-dxjun2010 | ![desktop](nv4/nv4-xp-7214-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-7214-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-7214-dxjun2010-3dmark.jpg)<br>1117 3D marks |  | ![quake3](nv4/nv4-xp-7214-dxjun2010-quake3.jpg)<br>32.6 fps |
| nv4-xp-inbox | ![desktop](nv4/nv4-xp-inbox-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-inbox-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-inbox-3dmark.jpg)<br>1122 3D marks | ![nfs3](nv4/nv4-xp-inbox-nfs3.jpg)<br>full lap | ![quake3](nv4/nv4-xp-inbox-quake3.jpg)<br>N/A (driver) |
| nv4-xp-inbox-dxjun2010 | ![desktop](nv4/nv4-xp-inbox-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv4/nv4-xp-inbox-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv4/nv4-xp-inbox-dxjun2010-3dmark.jpg)<br>1122 3D marks |  | ![quake3](nv4/nv4-xp-inbox-dxjun2010-quake3.jpg)<br>N/A (driver) |

| Linux image | Job | Frame | Result |
|---|---|---|---|
| linux-lenny-nv71 | g-lenny | ![g-lenny](nv4/linux-lenny-nv71-g-lenny.jpg) | q3 45.7 fps |
| linux-lenny-nv71 | g-lenny-et | ![g-lenny-et](nv4/linux-lenny-nv71-g-lenny-et.jpg) | et 23.2 fps |
| linux-lenny-nv71 | nv5-xv-lenny | ![nv5-xv-lenny](nv4/linux-lenny-nv71-nv5-xv-lenny.jpg) | Xv YUY2 56.5 fps, Xv YV12 44.9 fps |
| linux-lenny-nv71 | nvidia-lenny | ![nvidia-lenny](nv4/linux-lenny-nv71-nvidia-lenny.jpg) | pass |
| linux-squeeze-open | nouveau | ![nouveau](nv4/linux-squeeze-open-nouveau.jpg) | N/A (driver) |
| linux-squeeze-open | nv4-nv | ![nv4-nv](nv4/linux-squeeze-open-nv4-nv.jpg) | pass |
| linux-squeeze-open | nv4-vesa | ![nv4-vesa](nv4/linux-squeeze-open-nv4-vesa.jpg) | pass |
| linux-squeeze-open | nv5-xv-squeeze | ![nv5-xv-squeeze](nv4/linux-squeeze-open-nv5-xv-squeeze.jpg) | Xv YUY2 55.1 fps, Xv YV12 44.3 fps |
| linux-squeeze-open | nvidiafb | ![nvidiafb](nv4/linux-squeeze-open-nvidiafb.jpg) | pass |
| linux-squeeze-open | open-nv4 | ![open-nv4](nv4/linux-squeeze-open-open-nv4.jpg) | pass |
| linux-wheezy-nouveau | g-wheezy | ![g-wheezy](nv4/linux-wheezy-nouveau-g-wheezy.jpg) | q3 28.3 fps |
| linux-wheezy-nouveau | g-wheezy-et | ![g-wheezy-et](nv4/linux-wheezy-nouveau-g-wheezy-et.jpg) | et 14.3 fps |
| linux-wheezy-nouveau | nv5-xv-wheezy | ![nv5-xv-wheezy](nv4/linux-wheezy-nouveau-nv5-xv-wheezy.jpg) | Xv YUY2 54.5 fps, Xv YV12 42.9 fps |
| linux-wheezy-nouveau | wheezy-nouveau | ![wheezy-nouveau](nv4/linux-wheezy-nouveau-wheezy-nouveau.jpg) | pass |
| linux-woody-utahglx | g-woody | ![g-woody](nv4/linux-woody-utahglx-g-woody.jpg) | q3 22.2 fps |
| linux-woody-utahglx | woody-fb | ![woody-fb](nv4/linux-woody-utahglx-woody-fb.jpg) | pass |
| linux-woody-utahglx | woody-gltrace | ![woody-gltrace](nv4/linux-woody-utahglx-woody-gltrace.jpg) | glxgears 740 fps |
| linux-woody-utahglx | woody-x | ![woody-x](nv4/linux-woody-utahglx-woody-x.jpg) | glxgears 760 / 60 fps |

## NV5 (TNT2 Ultra)

| Image | Desktop | DxDiag | 3DMark2000 | NFS III | Quake III |
|---|---|---|---|---|---|
| nv5-win98-3082 | ![desktop](nv5/nv5-win98-3082-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-win98-3082-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-win98-3082-3dmark.jpg)<br>1152 3D marks | ![nfs3](nv5/nv5-win98-3082-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-win98-3082-quake3.jpg)<br>43.8 fps |
| nv5-win98-7184 | ![desktop](nv5/nv5-win98-7184-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-win98-7184-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-win98-7184-3dmark.jpg)<br>N/A (driver) | ![nfs3](nv5/nv5-win98-7184-nfs3.jpg)<br>N/A (driver) | ![quake3](nv5/nv5-win98-7184-quake3.jpg)<br>33.2 fps |
| nv5-win98-det368 | ![desktop](nv5/nv5-win98-det368-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-win98-det368-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-win98-det368-3dmark.jpg)<br>1165 3D marks | ![nfs3](nv5/nv5-win98-det368-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-win98-det368-quake3.jpg)<br>42.8 fps |
| nv5-xp-2957 | ![desktop](nv5/nv5-xp-2957-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-2957-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-2957-3dmark.jpg)<br>1129 3D marks | ![nfs3](nv5/nv5-xp-2957-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-2957-quake3.jpg)<br>43.6 fps |
| nv5-xp-2957-dxjun2010 | ![desktop](nv5/nv5-xp-2957-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-2957-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-2957-dxjun2010-3dmark.jpg)<br>1129 3D marks | ![nfs3](nv5/nv5-xp-2957-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-2957-dxjun2010-quake3.jpg)<br>43.6 fps |
| nv5-xp-4523 | ![desktop](nv5/nv5-xp-4523-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-4523-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-4523-3dmark.jpg)<br>1125 3D marks | ![nfs3](nv5/nv5-xp-4523-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-4523-quake3.jpg)<br>43.0 fps |
| nv5-xp-650 | ![desktop](nv5/nv5-xp-650-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-650-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-650-3dmark.jpg)<br>1138 3D marks | ![nfs3](nv5/nv5-xp-650-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-650-quake3.jpg)<br>41.4 fps |
| nv5-xp-650-dxjun2010 | ![desktop](nv5/nv5-xp-650-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-650-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-650-dxjun2010-3dmark.jpg)<br>1130 3D marks; crashed 1 of 3 full sessions (open) | ![nfs3](nv5/nv5-xp-650-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-650-dxjun2010-quake3.jpg)<br>41.4 fps |
| nv5-xp-7214 | ![desktop](nv5/nv5-xp-7214-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-7214-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-7214-3dmark.jpg)<br>1117 3D marks |  | ![quake3](nv5/nv5-xp-7214-quake3.jpg)<br>32.9 fps |
| nv5-xp-7214-dxjun2010 | ![desktop](nv5/nv5-xp-7214-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-7214-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-7214-dxjun2010-3dmark.jpg)<br>1119 3D marks |  | ![quake3](nv5/nv5-xp-7214-dxjun2010-quake3.jpg)<br>32.9 fps |
| nv5-xp-inbox | ![desktop](nv5/nv5-xp-inbox-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-inbox-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-inbox-3dmark.jpg)<br>1122 3D marks | ![nfs3](nv5/nv5-xp-inbox-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-inbox-quake3.jpg)<br>N/A (driver) |
| nv5-xp-inbox-dxjun2010 | ![desktop](nv5/nv5-xp-inbox-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv5/nv5-xp-inbox-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv5/nv5-xp-inbox-dxjun2010-3dmark.jpg)<br>1121 3D marks | ![nfs3](nv5/nv5-xp-inbox-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv5/nv5-xp-inbox-dxjun2010-quake3.jpg)<br>N/A (driver) |

| Linux image | Job | Frame | Result |
|---|---|---|---|
| linux-lenny-nv71 | g-lenny | ![g-lenny](nv5/linux-lenny-nv71-g-lenny.jpg) | q3 46.1 fps |
| linux-lenny-nv71 | g-lenny-et | ![g-lenny-et](nv5/linux-lenny-nv71-g-lenny-et.jpg) | et 23.3 fps |
| linux-lenny-nv71 | nv5-xv-lenny | ![nv5-xv-lenny](nv5/linux-lenny-nv71-nv5-xv-lenny.jpg) | Xv YUY2 56.9 fps, Xv YV12 45.3 fps |
| linux-lenny-nv71 | nvidia-lenny | ![nvidia-lenny](nv5/linux-lenny-nv71-nvidia-lenny.jpg) | pass |
| linux-squeeze-open | nouveau | ![nouveau](nv5/linux-squeeze-open-nouveau.jpg) | pass |
| linux-squeeze-open | nv5-xv-squeeze | ![nv5-xv-squeeze](nv5/linux-squeeze-open-nv5-xv-squeeze.jpg) | Xv YUY2 54.7 fps, Xv YV12 44.0 fps |
| linux-squeeze-open | nvidiafb | ![nvidiafb](nv5/linux-squeeze-open-nvidiafb.jpg) | pass |
| linux-squeeze-open | open-nv5 | ![open-nv5](nv5/linux-squeeze-open-open-nv5.jpg) | pass |
| linux-wheezy-nouveau | g-wheezy | ![g-wheezy](nv5/linux-wheezy-nouveau-g-wheezy.jpg) | q3 28.3 fps |
| linux-wheezy-nouveau | g-wheezy-et | ![g-wheezy-et](nv5/linux-wheezy-nouveau-g-wheezy-et.jpg) | et 14.4 fps |
| linux-wheezy-nouveau | nv5-xv-wheezy | ![nv5-xv-wheezy](nv5/linux-wheezy-nouveau-nv5-xv-wheezy.jpg) | Xv YUY2 54.4 fps, Xv YV12 42.9 fps |
| linux-wheezy-nouveau | wheezy-nouveau | ![wheezy-nouveau](nv5/linux-wheezy-nouveau-wheezy-nouveau.jpg) | pass |
| linux-woody-utahglx | g-woody | ![g-woody](nv5/linux-woody-utahglx-g-woody.jpg) | q3 22.2 fps |
| linux-woody-utahglx | woody-fb | ![woody-fb](nv5/linux-woody-utahglx-woody-fb.jpg) | pass |
| linux-woody-utahglx | woody-gltrace | ![woody-gltrace](nv5/linux-woody-utahglx-woody-gltrace.jpg) | glxgears 740 fps |
| linux-woody-utahglx | woody-x | ![woody-x](nv5/linux-woody-utahglx-woody-x.jpg) | glxgears 760 / 60 fps |

## NV10 (GeForce 256)

| Image | Desktop | DxDiag | 3DMark2000 | NFS III | Quake III |
|---|---|---|---|---|---|
| nv10-win98-4523 | ![desktop](nv10/nv10-win98-4523-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-win98-4523-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-win98-4523-3dmark.jpg)<br>3199 3D marks | ![nfs3](nv10/nv10-win98-4523-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-win98-4523-quake3.jpg)<br>73.6 fps |
| nv10-win98-7184 | ![desktop](nv10/nv10-win98-7184-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-win98-7184-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-win98-7184-3dmark.jpg)<br>N/A (driver) | ![nfs3](nv10/nv10-win98-7184-nfs3.jpg)<br>N/A (driver) | ![quake3](nv10/nv10-win98-7184-quake3.jpg)<br>75.7 fps |
| nv10-win98-det368 | ![desktop](nv10/nv10-win98-det368-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-win98-det368-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-win98-det368-3dmark.jpg)<br>3483 3D marks | ![nfs3](nv10/nv10-win98-det368-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-win98-det368-quake3.jpg)<br>67.8 fps |
| nv10-xp-4523 | ![desktop](nv10/nv10-xp-4523-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-4523-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-4523-3dmark.jpg)<br>2898 3D marks | ![nfs3](nv10/nv10-xp-4523-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-4523-quake3.jpg)<br>70.3 fps |
| nv10-xp-4523-dxjun2010 | ![desktop](nv10/nv10-xp-4523-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-4523-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-4523-dxjun2010-3dmark.jpg)<br>2898 3D marks | ![nfs3](nv10/nv10-xp-4523-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-4523-dxjun2010-quake3.jpg)<br>70.3 fps |
| nv10-xp-650 | ![desktop](nv10/nv10-xp-650-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-650-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-650-3dmark.jpg)<br>3227 3D marks | ![nfs3](nv10/nv10-xp-650-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-650-quake3.jpg)<br>61.6 fps |
| nv10-xp-650-dxjun2010 | ![desktop](nv10/nv10-xp-650-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-650-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-650-dxjun2010-3dmark.jpg)<br>3223 3D marks | ![nfs3](nv10/nv10-xp-650-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-650-dxjun2010-quake3.jpg)<br>61.6 fps |
| nv10-xp-7189 | ![desktop](nv10/nv10-xp-7189-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-7189-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-7189-3dmark.jpg)<br>2789 3D marks | ![nfs3](nv10/nv10-xp-7189-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-7189-quake3.jpg)<br>71.4 fps |
| nv10-xp-7189-dxjun2010 | ![desktop](nv10/nv10-xp-7189-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-7189-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-7189-dxjun2010-3dmark.jpg)<br>2789 3D marks | ![nfs3](nv10/nv10-xp-7189-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-7189-dxjun2010-quake3.jpg)<br>71.5 fps |
| nv10-xp-inbox | ![desktop](nv10/nv10-xp-inbox-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-inbox-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-inbox-3dmark.jpg)<br>2854 3D marks | ![nfs3](nv10/nv10-xp-inbox-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-inbox-quake3.jpg)<br>N/A (driver) |
| nv10-xp-inbox-dxjun2010 | ![desktop](nv10/nv10-xp-inbox-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv10/nv10-xp-inbox-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv10/nv10-xp-inbox-dxjun2010-3dmark.jpg)<br>2855 3D marks | ![nfs3](nv10/nv10-xp-inbox-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv10/nv10-xp-inbox-dxjun2010-quake3.jpg)<br>N/A (driver) |

| Linux image | Job | Frame | Result |
|---|---|---|---|
| linux-lenny-nv71 | g-lenny | ![g-lenny](nv10/linux-lenny-nv71-g-lenny.jpg) | q3 103.7 fps |
| linux-lenny-nv71 | g-lenny-et | ![g-lenny-et](nv10/linux-lenny-nv71-g-lenny-et.jpg) | et 86.3 fps |
| linux-lenny-nv71 | nv5-xv-lenny | ![nv5-xv-lenny](nv10/linux-lenny-nv71-nv5-xv-lenny.jpg) | Xv YUY2 56.3 fps, Xv YV12 44.8 fps |
| linux-lenny-nv71 | nvidia-lenny | ![nvidia-lenny](nv10/linux-lenny-nv71-nvidia-lenny.jpg) | pass |
| linux-squeeze-open | n10-nouveau-oops | ![n10-nouveau-oops](nv10/linux-squeeze-open-n10-nouveau-oops.jpg) | pass |
| linux-squeeze-open | n10-xv-squeeze-nouveau | ![n10-xv-squeeze-nouveau](nv10/linux-squeeze-open-n10-xv-squeeze-nouveau.jpg) | Xv YUY2 54.0 fps, Xv YV12 41.1 fps |
| linux-squeeze-open | nv5-xv-squeeze | ![nv5-xv-squeeze](nv10/linux-squeeze-open-nv5-xv-squeeze.jpg) | Xv YUY2 54.6 fps, Xv YV12 44.0 fps |
| linux-squeeze-open | nvidiafb | ![nvidiafb](nv10/linux-squeeze-open-nvidiafb.jpg) | pass |
| linux-squeeze-open | open-nv5 | ![open-nv5](nv10/linux-squeeze-open-open-nv5.jpg) | pass |
| linux-wheezy-nouveau | n10-g-wheezy-d24 | ![n10-g-wheezy-d24](nv10/linux-wheezy-nouveau-n10-g-wheezy-d24.jpg) | q3 52.8 fps |
| linux-wheezy-nouveau | n10-g-wheezy-et-d24 | ![n10-g-wheezy-et-d24](nv10/linux-wheezy-nouveau-n10-g-wheezy-et-d24.jpg) | et 31.9 fps |
| linux-wheezy-nouveau | nv5-xv-wheezy | ![nv5-xv-wheezy](nv10/linux-wheezy-nouveau-nv5-xv-wheezy.jpg) | Xv YUY2 54.5 fps, Xv YV12 42.9 fps |
| linux-wheezy-nouveau | wheezy-nouveau | ![wheezy-nouveau](nv10/linux-wheezy-nouveau-wheezy-nouveau.jpg) | pass |
| linux-woody-utahglx | g-woody | ![g-woody](nv10/linux-woody-utahglx-g-woody.jpg) | q3 22.3 fps |
| linux-woody-utahglx | g-woody-et | ![g-woody-et](nv10/linux-woody-utahglx-g-woody-et.jpg) | N/A (driver) |
| linux-woody-utahglx | woody-fb | ![woody-fb](nv10/linux-woody-utahglx-woody-fb.jpg) | pass |
| linux-woody-utahglx | woody-x | ![woody-x](nv10/linux-woody-utahglx-woody-x.jpg) | glxgears 740 / 60 fps |

## NV15 (GeForce2 GTS)

| Image | Desktop | DxDiag | 3DMark2000 | NFS III | Quake III |
|---|---|---|---|---|---|
| nv15-win98-4523 | ![desktop](nv15/nv15-win98-4523-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-win98-4523-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-win98-4523-3dmark.jpg)<br>3196 3D marks | ![nfs3](nv15/nv15-win98-4523-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-win98-4523-quake3.jpg)<br>73.4 fps |
| nv15-win98-7184 | ![desktop](nv15/nv15-win98-7184-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-win98-7184-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-win98-7184-3dmark.jpg)<br>N/A (driver) | ![nfs3](nv15/nv15-win98-7184-nfs3.jpg)<br>N/A (driver) | ![quake3](nv15/nv15-win98-7184-quake3.jpg)<br>75.6 fps |
| nv15-win98-det532 | ![desktop](nv15/nv15-win98-det532-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-win98-det532-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-win98-det532-3dmark.jpg)<br>3542 3D marks | ![nfs3](nv15/nv15-win98-det532-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-win98-det532-quake3.jpg)<br>73.8 fps |
| nv15-xp-4523 | ![desktop](nv15/nv15-xp-4523-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-4523-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-4523-3dmark.jpg)<br>2892 3D marks | ![nfs3](nv15/nv15-xp-4523-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-4523-quake3.jpg)<br>70.7 fps |
| nv15-xp-4523-dxjun2010 | ![desktop](nv15/nv15-xp-4523-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-4523-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-4523-dxjun2010-3dmark.jpg)<br>2888 3D marks | ![nfs3](nv15/nv15-xp-4523-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-4523-dxjun2010-quake3.jpg)<br>70.7 fps |
| nv15-xp-650 | ![desktop](nv15/nv15-xp-650-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-650-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-650-3dmark.jpg)<br>3226 3D marks | ![nfs3](nv15/nv15-xp-650-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-650-quake3.jpg)<br>61.8 fps; desktop froze after quitting, 1 of 2 sessions (open) |
| nv15-xp-650-dxjun2010 | ![desktop](nv15/nv15-xp-650-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-650-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-650-dxjun2010-3dmark.jpg)<br>3222 3D marks | ![nfs3](nv15/nv15-xp-650-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-650-dxjun2010-quake3.jpg)<br>61.8 fps |
| nv15-xp-7189 | ![desktop](nv15/nv15-xp-7189-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-7189-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-7189-3dmark.jpg)<br>2781 3D marks | ![nfs3](nv15/nv15-xp-7189-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-7189-quake3.jpg)<br>71.6 fps |
| nv15-xp-7189-dxjun2010 | ![desktop](nv15/nv15-xp-7189-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-7189-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-7189-dxjun2010-3dmark.jpg)<br>2781 3D marks | ![nfs3](nv15/nv15-xp-7189-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-7189-dxjun2010-quake3.jpg)<br>71.5 fps |
| nv15-xp-inbox | ![desktop](nv15/nv15-xp-inbox-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-inbox-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-inbox-3dmark.jpg)<br>2851 3D marks | ![nfs3](nv15/nv15-xp-inbox-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-inbox-quake3.jpg)<br>N/A (driver) |
| nv15-xp-inbox-dxjun2010 | ![desktop](nv15/nv15-xp-inbox-dxjun2010-desktop.jpg)<br>pass | ![dxdiag](nv15/nv15-xp-inbox-dxjun2010-dxdiag.jpg)<br>pass | ![3dmark](nv15/nv15-xp-inbox-dxjun2010-3dmark.jpg)<br>2853 3D marks | ![nfs3](nv15/nv15-xp-inbox-dxjun2010-nfs3.jpg)<br>full lap | ![quake3](nv15/nv15-xp-inbox-dxjun2010-quake3.jpg)<br>N/A (driver) |

| Linux image | Job | Frame | Result |
|---|---|---|---|
| linux-lenny-nv71 | g-lenny | ![g-lenny](nv15/linux-lenny-nv71-g-lenny.jpg) | q3 103.7 fps |
| linux-lenny-nv71 | g-lenny-et | ![g-lenny-et](nv15/linux-lenny-nv71-g-lenny-et.jpg) | et 85.3 fps |
| linux-lenny-nv71 | nv5-xv-lenny | ![nv5-xv-lenny](nv15/linux-lenny-nv71-nv5-xv-lenny.jpg) | Xv YUY2 56.3 fps, Xv YV12 44.8 fps |
| linux-lenny-nv71 | nvidia-lenny | ![nvidia-lenny](nv15/linux-lenny-nv71-nvidia-lenny.jpg) | pass |
| linux-squeeze-open | n10-nouveau-oops | ![n10-nouveau-oops](nv15/linux-squeeze-open-n10-nouveau-oops.jpg) | pass |
| linux-squeeze-open | n10-xv-squeeze-nouveau | ![n10-xv-squeeze-nouveau](nv15/linux-squeeze-open-n10-xv-squeeze-nouveau.jpg) | Xv YUY2 54.0 fps, Xv YV12 41.1 fps |
| linux-squeeze-open | nv5-xv-squeeze | ![nv5-xv-squeeze](nv15/linux-squeeze-open-nv5-xv-squeeze.jpg) | Xv YUY2 54.9 fps, Xv YV12 43.9 fps |
| linux-squeeze-open | nvidiafb | ![nvidiafb](nv15/linux-squeeze-open-nvidiafb.jpg) | pass |
| linux-squeeze-open | open-nv5 | ![open-nv5](nv15/linux-squeeze-open-open-nv5.jpg) | pass |
| linux-wheezy-nouveau | n10-g-wheezy-d24 | ![n10-g-wheezy-d24](nv15/linux-wheezy-nouveau-n10-g-wheezy-d24.jpg) | q3 52.9 fps |
| linux-wheezy-nouveau | n10-g-wheezy-et-d24 | ![n10-g-wheezy-et-d24](nv15/linux-wheezy-nouveau-n10-g-wheezy-et-d24.jpg) | et 31.9 fps |
| linux-wheezy-nouveau | nv5-xv-wheezy | ![nv5-xv-wheezy](nv15/linux-wheezy-nouveau-nv5-xv-wheezy.jpg) | Xv YUY2 54.4 fps, Xv YV12 42.9 fps |
| linux-wheezy-nouveau | wheezy-nouveau | ![wheezy-nouveau](nv15/linux-wheezy-nouveau-wheezy-nouveau.jpg) | pass |
| linux-woody-utahglx | g-woody | ![g-woody](nv15/linux-woody-utahglx-g-woody.jpg) | N/A (driver) |
| linux-woody-utahglx | woody-fb | ![woody-fb](nv15/linux-woody-utahglx-woody-fb.jpg) | pass |
| linux-woody-utahglx | woody-x | ![woody-x](nv15/linux-woody-utahglx-woody-x.jpg) | glxgears 60 / 60 fps |
