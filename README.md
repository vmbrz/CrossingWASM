# CrossingWASM

Animal Crossing: Let's Go to the City (City Folk) running in your web browser. CrossingWASM
statically recompiles the game's PowerPC code (the main program and all 187 REL modules) to C++,
compiles it to WebAssembly and draws it with WebGPU. You build it from your own copy of the game,
then play it in a desktop browser at 16:9 and 60 FPS.
Disclaimer, this project uses the assistance of AI tools, if that is not your thing, fair enough, you do not have to use this project

> [!IMPORTANT]
> **CrossingWASM does not include or use any Nintendo assets.** This repository has no game code,
> graphics, models, sounds, music, text or other data from the game, and no disc images. Everything
> the game needs is read from your own copy at build time, and the built site stays on your
> computer. You need your own **European disc, `RUUP01`** (revision 1). The build checks the disc
> and stops on any other version.
> Currently, disks that are not PAL/RUUP01 such as **RUUE01**, **RUUJ01** and **RUUK01** are not supported but are planned to be coming soon

> [!WARNING]
> Work in progress. Expect rendering glitches and untested areas later in the game.

## Requirements

- Windows 10 or 11, 64-bit
- About 20 GB of free disk space and 8 GB of RAM or more
- A desktop browser with WebGPU and WebAssembly JSPI: current Chrome or Edge. Firefox is unsupported as of now

Nothing else needs installing. The build downloads its own pinned toolchain into `tools\`: portable
Python, .NET 8, Emscripten, CMake, Ninja and the disc extractor. Nothing is installed system-wide.

## Build

1. Download or clone this repository to a short path, such as `C:\CrossingWASM`.
2. Put your disc in **`web\game`**: a `.rvz`, `.wbfs`, `.iso`, `.wia`, `.ciso` or `.gcz` image,
   or an extracted disc folder (the one that contains `sys\main.dol`). Put only one disc there.
3. Double-click **`build-crossingwasm.bat`**. You can also drag a disc image onto it instead of
   step 2.

The first build takes a while: it downloads the toolchain, extracts the disc, translates the game
to C++ and compiles it. Later builds only redo what changed. The finished site is written to
`build\acwii\dist`.

From a terminal:

```powershell
powershell -ExecutionPolicy Bypass -File projects\acwii\build_all.ps1
```

`-Disc <image or folder>` builds from a disc somewhere else. `-Symbols none` builds without the
bundled function symbols and uses a heuristic function map instead.

## Play and host

Double-click **`play-crossingwasm.bat`**. It serves the site on <http://localhost:3000> and opens
it in your browser. To let other devices on your network connect, run it with `--lan` (HTTPS
with a self-signed certificate). Use `--port N` for another port.

To host it elsewhere, serve `build\acwii\dist` as static files over HTTPS (or on `localhost`).
WebGPU and JSPI need a secure context, and the server should send the `.wasm` file as
`application/wasm`. The site contains your translated game, so keep it private.

## Controls

The mouse is the Wii Remote pointer. **Controls** (top right of the page) maps every Wii Remote
and Nunchuk button to keys, mouse buttons or gamepad buttons, and **Reset to default** restores
these:

| Wii Remote / Nunchuk | Default |
|---|---|
| A | Left click, Space |
| B | Right click, Left Shift |
| 1 / 2 | 1 / 2 |
| + / − | Enter / - |
| HOME | H |
| D-pad | Arrow keys |
| Nunchuk stick | W A S D (or a gamepad's left stick) |
| C / Z | Q or C / E or Z |
| Shake | F, middle click |

## Settings and saves

**Settings** has resolution, frame interpolation, the copy filter, shader-compile behaviour, the
FPS counter, keyboard and gamepad options, vibration, volume and mute (with a shortcut key).
Settings are kept in the browser.

Save in the game as usual. The save is the game's real Wii save files (`rvforest.dat`,
`banner.bin` and the WiiConnect24 files) in `/title/00010000/52555550/data`, the same files a Wii
or Dolphin keeps. They are stored in the browser for the site's address, so `localhost:3000` and
another port or host each have their own save. **Settings › Export save** downloads
`rvforest.dat` and `banner.bin` in one zip, and **Import save** takes that zip (or the two files),
so a save can move between browsers, addresses, Dolphin and a Wii
(`Wii/title/00010000/52555550/data`). The in-game clock follows your computer's clock.

## How it works

- `translator/` turns PowerPC machine code into C++.
- `runtime/` runs the translated game: the Wii's OS, graphics, audio, input and storage,
  reimplemented for the browser.
- `aurora-main/` draws the game's GX graphics with WebGPU.
- `projects/acwii/` holds everything specific to City Folk: linking the RELs at fixed addresses,
  the function symbols, the address maps that point the runtime at City Folk's SDK functions and
  data, City Folk-only runtime code, and the web page. Its [README](projects/acwii/README.md)
  has the details.
- `web/` holds the toolchain installer, the local web server and the shared browser glue.

## Credits

CrossingWASM is built on these projects:

- [WebCompiled](https://github.com/dynamiteswag81/webcompiled): the static recompiler, runtime and
  browser port that CrossingWASM is based on.
- [city-folk-recompiled](https://github.com/rob646464/city-folk-recompiled) by rob646464: the City
  Folk PC recompilation. CrossingWASM uses its function symbols (`projects/acwii/symbols`), and audio.
- [aurora](https://github.com/encounter/aurora): the GX-to-WebGPU renderer.
- [nod](https://github.com/encounter/nod): disc image extraction.
- [Emscripten](https://emscripten.org) and Dawn's WebGPU bindings for the browser build.
- [Dolphin](https://dolphin-emu.org), as the reference for the Wii's behaviour and save layout.

Other bundled libraries and their licences are listed in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Licence

GPL-3.0. See [LICENSE](LICENSE). Animal Crossing is a trademark of Nintendo. This project is not
affiliated with or endorsed by Nintendo.
