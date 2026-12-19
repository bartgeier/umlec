# Testing umlec on Windows (Omarchy Windows VM)

How umlec is cross-compiled on Linux and tested in the Windows 11 VM of Omarchy.
Tested 2026-12-19: the cross-compiled `umlec.exe` opens `diagrams.uxf` in the VM.
Still to check by hand in the VM: mouse and keyboard, saving, the file dialog, clipboard, PNG export, umlauts and dead keys, file drop.

## Overview

1. Build `umlec.exe` on Linux with `mingw-w64-gcc` (cross-compiler).
2. Put it, together with the two Mesa DLLs, in the folder shared with the VM.
3. Start the VM, open PowerShell in Windows, run umlec from the shared folder.

## 1. Build umlec.exe (on Linux)

Install the cross-compiler once: `sudo pacman -S mingw-w64-gcc`

```
cd ~/projects/umlec
x86_64-w64-mingw32-gcc -std=gnu99 -O2 -w -static dist/umlec.c -o ~/Windows/mesa-test/umlec.exe -lgdi32 -lwinmm -lopengl32
```

`dist/umlec.c` is the single-file version. Regenerate it first with `./build.sh single`
if the sources changed. `-static` makes the exe independent of the mingw DLLs (it only needs the system DLLs of Windows 10/11).
`-mwindows` builds a program without a console window (used for `umlec.exe`). Without it, the program opens a terminal and
its messages are visible: that copy is kept as `umlec-console.exe` for debugging.

## 2. The shared folder

| Linux | Windows |
|---|---|
| `~/Windows` | `\\host.lan\Data` (also the "Shared" folder on the Windows desktop) |

Copy `umlec.exe` and the test diagram there, for example into `~/Windows/mesa-test/`.

## 3. Mesa OpenGL DLLs (required in the VM)

umlec needs OpenGL 3.3 (raylib). The VM has no graphics driver and offers only OpenGL 1.1,
so without Mesa umlec closes immediately without any message.

- Download from https://github.com/pal1000/mesa-dist-win/releases (used: 26.3.2, `mesa3d-26.3.2-release-msvc.7z`)
- Take from the archive's `x64/` folder **only**: `opengl32.dll` and `libgallium_wgl.dll`
- Put both **next to `umlec.exe`** (in the same folder). They are about 60 MB, so keep them
  out of the project; they live in `~/Windows/mesa-test/`.

**The VM may show an old view of the shared folder:** a file that was just copied is sometimes missing in
`C:\Users\docker\Desktop\Shared`. Look through `\\host.lan\Data\...` (the same folder), wait a little, or restart the VM.

## 4. Start the VM

Use the launcher entry **Windows (wait)** (Super+Space, type "Windows (wait)").
It starts the VM, waits until Windows is ready, opens the window, and stops the VM when
you close the window with the X. Do not use the plain "Windows" entry: it connects too
early and stops the VM while Windows is still booting.

Window too small after start: press **Ctrl+Alt+Enter**.
Keyboard layout: **Win+Space** (Deutsch (Schweiz) is installed).

## 5. Run umlec in Windows (PowerShell)

```
cd \\host.lan\Data\mesa-test
$env:GALLIUM_DRIVER = "llvmpipe"
.\umlec.exe --line-width 1 diagrams.uxf
```

- `GALLIUM_DRIVER=llvmpipe` makes Mesa render on the CPU (software OpenGL 4.6).
- `--line-width 1` looks better in the VM; the default (2) looks too bold.
- Run it from the shared folder so the DLLs and the diagram are found.
- Windows needs `.\` in front of programs in the current folder.

**Double-click:** `umlec.exe` itself does not start by double-click, because `GALLIUM_DRIVER` is only set in the PowerShell
window. Use `umlec.bat` in the same folder: it sets the variable and starts `umlec.exe --line-width 1` (it waits for the program and stops with a pause if the program fails). A `.uxf` file can be
dropped onto it. (Or set the variable once for good: `setx GALLIUM_DRIVER llvmpipe`, then start a new session.)

## Troubleshooting

- **Window opens and closes at once, no message:** the Mesa DLLs are missing or not next to
  the exe, or `GALLIUM_DRIVER` is not set. Check the exit code with `$LASTEXITCODE`.
- **Message "umlec cannot open its window ... OpenGL 3.3":** the VM offers only OpenGL 1.1. Put the Mesa DLLs next to
  the exe and set `GALLIUM_DRIVER=llvmpipe` (see 3 and 5). (Before 2026-12-19 umlec crashed silently here.)
- **VM is slow:** it has 4 GB RAM and 4 cores of the host (7.6 GB RAM total). Right after boot
  Windows is busy for 20-30 minutes.
- **Windows not activated:** the PC has an OEM key in its firmware
  (`sudo strings /sys/firmware/acpi/tables/MSDM`); enter it in Windows under
  Settings > System > Activation if the edition matches.
