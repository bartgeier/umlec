# umlec

A small, fast, native UML editor in C. It reads and writes the `.uxf` files of [UMLet](https://www.umlet.com/)
and aims to look and behave like it, without Java.

- One program in C99, built on [raylib](https://www.raylib.com/) and raygui.
- Opens and saves UMLet `.uxf` files, and exports PNG pictures.
- Looks like UMLet: the same box text, state corners, arrow heads and fonts (Sans, Serif and Monospaced are built in).
- Smooth on large diagrams, and almost idle when nothing happens.

umlec is written from UMLet's file format and its visible behaviour. It contains no UMLet source code.
It is **not** made by the UMLet authors.

## Download

Ready-made programs for Linux (x86-64) and Windows are on the [releases page](https://github.com/bartgeier/umlec/releases).
A downloaded Linux file is not executable yet: run `chmod +x umlec-linux-x86_64` once, then start it.

**Install on Linux** (for your user, no `sudo`): `./umlec-linux-x86_64 --install` copies the program to `~/.local/bin/umlec` and adds an entry
to the launcher menu (a standard `.desktop` file in `~/.local/share/applications`, found by GNOME, KDE, Xfce and Hyprland launchers alike).
`umlec --uninstall` removes both (and the icon). The folder is yours, so the **Check for update** button can replace the program there by itself.

## Build and run

**Quick way:** the single file `dist/umlec.c` contains everything. You only need a C compiler.

```
cd dist
./build.sh              # builds ./umlec next to the script
./umlec ../examples/diagrams.uxf
```

On Linux you need the development packages for X11 and OpenGL:

- Arch: `libx11 libxrandr libxinerama libxi libxcursor mesa`
- Debian / Ubuntu: `libx11-dev libxrandr-dev libxinerama-dev libxi-dev libxcursor-dev libgl-dev`

**From the project sources:**

```
./build.sh app          # builds ./umlec
./umlec examples/diagrams.uxf
```

**Where things are:** `src/` is the source (a header and a `.c` file per module, listed in `src/MODULES`, and `main_umlec.c` for the rest); `dist/umlec.c` is the same program as ONE generated file (do not edit it; `tools/make_single.py` makes it); `./umlec` is the built program. `tests/` has the unit tests and reference pictures, `tools/` the generators and test helpers, `examples/` sample diagrams.

`third_party/` and `amalgam/` are not in git. The commands that fetch them are in `./build.sh help`.

**Only Linux (X11 / Xwayland) is tested regularly.** macOS is untried. A Windows build, cross-compiled on Linux, was started once
in a Windows 11 virtual machine (details in [WINDOWS-TEST.md](WINDOWS-TEST.md)); its keyboard, mouse and file handling are not checked yet.

## Windows

Cross-compile on Linux with `mingw-w64`:

```
x86_64-w64-mingw32-gcc -std=gnu99 -O2 -w -static dist/umlec.c -o umlec.exe -lgdi32 -lwinmm -lopengl32
# with the icon of the .exe (optional):
x86_64-w64-mingw32-windres assets/umlec.rc -O coff -o icon-res.o && x86_64-w64-mingw32-gcc -std=gnu99 -O2 -w -static dist/umlec.c icon-res.o -o umlec.exe -lgdi32 -lwinmm -lopengl32
```

Add `-mwindows` for a program without a console window.

**On a normal PC** with a graphics driver (Nvidia, AMD, Intel), just run `umlec.exe`. umlec needs OpenGL 3.3, which these drivers provide.
No other files and no settings are needed.

**In a virtual machine, or in a Remote Desktop session,** Windows often offers only OpenGL 1.1, and umlec then says so and stops.
Put Mesa's software OpenGL next to `umlec.exe`: take `opengl32.dll` and `libgallium_wgl.dll` from the `x64` folder of a release of
[mesa-dist-win](https://github.com/pal1000/mesa-dist-win/releases), and start umlec with the environment variable `GALLIUM_DRIVER=llvmpipe`:

```
set GALLIUM_DRIVER=llvmpipe
umlec.exe --line-width 1 diagram.uxf
```

(`--line-width 1` is optional; thinner lines look better on the low resolution of a virtual machine.) The two DLLs are about 60 MB and
do not belong in this repository.

## Use

```
umlec [file.uxf ...] [--line-width N] [--export out.png [--export-scale S]]
```

| Option | What it does |
|---|---|
| `file.uxf ...` | open one or more diagrams, each in its own tab |
| `--line-width N` | line width on screen, 1 to 6, default 2 (exports are not affected) |
| `--export out.png` | draw the diagram to a picture and quit |
| `--export-scale S` | size of the exported picture, for example `2` |
| `--no-update-check` | do not look for a newer release at start |
| `--install`, `--uninstall` | Linux: copy the program to `~/.local/bin` and add it to the launcher menu, or remove both again |
| `--version`, `--help` | print the version, or this list of options, and quit (an unknown option is an error, exit status 2) |
| `--trace FILE` | record what the program does (`-` prints it) |
| `--check file.uxf ...` | no window: list the arrow ends that do not connect the way UMLet will read them, elements off the grid of 10, arrow points off the grid, and arrows that are almost but not quite horizontal or vertical; exit status 0 = nothing found, 1 = something found, 2 = a file could not be read |
| `--fix file.uxf [--out other.uxf]` | no window: put what `--check` finds right (elements onto the grid, arrow ends onto the borders, a straight arrow stays straight), print every change, write the file back (or to `other.uxf`); the text of elements is never touched; exit status 0 = nothing left, 1 = something is left for a person, 2 = a file could not be read or written |

Press **F1** or use **Help** in the toolbar for the table of keyboard shortcuts and mouse actions. The **Check** button next to Help lists what `--check` finds in the open diagram (click a line to select and show that element) and **Fix all** repairs it in the open diagram as ONE undo step, so Ctrl+Z takes it all back. **Help > Command line** shows the options above (click a line to copy a ready-made command; `umlec --help` prints the same list). **Help > Keywords for elements** lists the lines you can put into the text of an element (`bg=`, `lw=`, `valign=`, `lt=->`, ...); click one to copy it, then paste it with Ctrl+V.

The **Check for update** button at the right of the toolbar (the version you are running, `umlec vX.Y.Z`, is written beside it) says whether a newer umlec is published on GitHub: green = up to date, red = a different release is the current one (normally a newer version), gray = not known (not checked yet, no connection, no release yet). umlec checks by itself at every start and colours the button. A click on the button opens a small wizard that asks again, so what it says is never out of date. It names the latest release and says in a sentence how it compares with yours, with a green edge (up to date) or a red one (a newer or older release is the current one: Download, Cancel), or it says why it could not look (Try again, Close). On Linux and Windows (x86-64) the wizard can also install the update itself: **Download** (with a progress bar and Cancel), a SHA-256 check against the release's `SHA256SUMS`, **Install** (the program file is replaced, it needs a writable program folder) and **Restart now** (it asks about unsaved diagrams first). On other systems (macOS), or when the folder is not writable, it opens the download page instead. On Windows the running program is renamed aside (`umlec.exe.old`, deleted at the next start) and the new one takes its place. The check shows your IP address to GitHub and sends nothing else; to switch it off start umlec with `--no-update-check` (or set `UMLEC_NO_UPDATE_CHECK=1`). It needs `curl` (Linux and macOS have it; Windows 10 and 11 include `curl.exe`). `umlec --version` prints the version.

**File settings:** click an empty spot on the sheet and type into the box on the right, as in UMLet.
For example:

```
fontsize=14
fontfamily=Monospaced
```

`fontfamily` can be `SansSerif`, `Serif` or `Monospaced`. A line only counts if it starts exactly like this.

## Tests

```
./build.sh test         # 63 unit tests
./build.sh release      # the thorough check before a release, about 4 minutes
```

The UI tests drive the program on an invisible display (Xvfb) with events sent to its own window only.
They never touch your real mouse or keyboard. See [tests/README.md](tests/README.md).

## More

- [DESIGN.md](DESIGN.md): decisions and measurements, in the order they happened.
- `examples/`: pictures made by the original UMLet, used to compare the drawing.

## Licence

umlec's own code is under the [MIT licence](LICENSE).

It contains, with their notices kept in the code:

- raylib (zlib licence), raygui (zlib licence) and some stb libraries (public domain or MIT),
- fonts derived from Liberation Sans, Serif and Mono (SIL Open Font License 1.1, see `assets/`).
