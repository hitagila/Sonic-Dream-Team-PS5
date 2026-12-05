# Sonic Dream Team for PS5 (prospero-win wrapper)

A home-screen app for jailbroken PS5 consoles that runs **Project Dream**, the Windows build of
Sonic Dream Team made by [BeatzYT3](https://x.com/BeatzYT3), through [prospero-win](https://github.com/mpereiraesaa/prospero-win) v0.3.0
(Wine for the PS5). It has its own tile, title ID **PPSA99977**, and goes straight into the game.

**No game files are included.** You need your own copy of the Project Dream PC files from
its author, [BeatzYT3](https://x.com/BeatzYT3). Use them
exactly as they are: nothing needs patching or converting.

> **Note:** the game starts at a **0.5 resolution scale** by default, which looks blurry.
> Change it in the game's **graphics settings** after the first start.

## What this project adds to prospero-win

| Part | What it does |
|---|---|
| `eboot.bin` | prospero-win v0.3.0 built as a single-program title: ID PPSA99977, name "Sonic Dream Team", data in `/data/homebrew/PPSA99977/resources`, always starts the `sonic-dream-team` profile, no loading animation (`title/0001-no-loading-spinner.patch`) |
| `lapy.elf` | prospero-win's `/data` access helper ([PS5-Lapy-JB-Daemon](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon) v0.3.2-experimental) built for title PPSA99977 |
| **sdtfix** (`version.dll`) | Crash fix. Project Dream's `GameAssembly.dll` loads code with its own loader, which breaks on the PS5's 16 KB memory pages. When the DLL loads, sdtfix changes 2 bytes **in memory** so the loader maps those pages read-write. It checks the surrounding bytes first and leaves any other file alone. The file on disk never changes. |
| **mfdecoder** (`mfdecoder.dll`) | Movie decoder. prospero-win's Wine can't decode H.264, so the splash and the opening movie would not play. mfdecoder is a Media Foundation media source that decodes them with FFmpeg (H.264, HEVC, AAC). |
| Wine prefix | A trimmed 64-bit prefix (78 MB): the Wine DLLs the game uses, DXVK 2.6.2 for Direct3D 11, and both DLLs above, registered. |
| 64-bit only | prospero-win's 32-bit Wine (`win/wine/lib/wine/i386-windows`, 181 MB) is left out: the game is 64-bit and never uses it. See [Antivirus warnings](#antivirus-warnings-false-positives). |
| Profile | `-force-d3d11`, 2560×1440 full screen, XInput controller, `version=n,b` so the crash fix loads. |

## Repository layout

```
build.sh                    builds everything into out/
mfdecoder/                  movie decoder: mfdecoder.c, build-ffmpeg.sh, build.sh
sdtfix/                     crash fix: version.c, build.sh
title/                      build-title.sh, the no-spinner patch, tile art, make_bc7_dds.py
prefix/
    build-prefix.sh         assembles resources/ from host Wine, DXVK and the two DLLs
    manifest.tsv            every file of drive_c: path, where it comes from, tested SHA-256
    template/               registry files and the few drive_c files Wine doesn't install
    profiles/               sonic-dream-team.profile, profiles.lst
tools/                      how the prefix was trimmed (FTP scripts, keep rules)
LICENSE                     LGPL-2.1 (this project's licence)
LICENSES/                   FFmpeg and DXVK licence texts, added to the app's LICENSES/
```

## Installing (built release)

1. Copy the `PPSA99977` folder to the console as **`/data/homebrew/PPSA99977`** (FTP works).
2. Copy your **unmodified** Project Dream PC files into **`/data/homebrew/PPSA99977/game/`**:

   ```
   /data/homebrew/PPSA99977/game/
       ProjectDream.exe
       UnityPlayer.dll
       UnityCrashHandler64.exe
       baselib.dll
       GameAssembly.dll
       GameAssembly.dylib
       ProjectDream_Data/          (the whole folder)
   ```

3. Register the app the way you install other homebrew from `/data/homebrew` (prospero-win's
   own install works the same way). A "Sonic Dream Team" tile appears.
4. Start it. The first start takes longer while Wine sets up. Saves go to `game/PCSaveData/`.
5. In the game's graphics settings, raise the resolution scale from 0.5 (see the note at the top).

### Files to leave out

If your copy of the game has **MelonLoader** (a mod loader), do **not** copy these:

- `version.dll` (**most important**: Wine looks in the game folder first, so MelonLoader's
  `version.dll` would load instead of the crash fix and the game would crash at start)
- `MelonLoader/`
- `Mods/`
- `Plugins/`
- `UserData/`
- `UserLibs/`

Also leave out anything else that isn't the game itself: other mods, `.bak` files and installers.

### Antivirus warnings (false positives)

Windows Defender may report some of the app's Wine files as **`Trojan:Win32/SuspExecRep.A!cl`**
(seen on files such as `win/wine/lib/wine/x86_64-windows/devenum.dll` and, in prospero-win's
32-bit Wine, `dpnhpast.dll`), and quarantine them while you unpack or copy the release.

This is a false positive:

- The files are **Wine's own DLLs, unmodified** from the official prospero-win v0.3.0 release
  (`prospero-win-v0.3.0.zip`, which matches the release's published SHA-256). This project
  doesn't change or add any of them. You can check them against that release yourself.
- `!cl` means the alert comes from Defender's **cloud heuristics**, not from a known malware
  signature. Wine's DLLs are re-implementations of Windows system DLLs that carry the same names
  but no Microsoft signature, which those heuristics often treat as suspicious.
- They are Windows DLLs that only run inside Wine on the PS5. Nothing in the folder runs on your PC.

**Don't delete the flagged files.** The 64-bit ones are part of the Wine that runs the game,
so a missing file can break the app. (The 32-bit Wine folder, `i386-windows`, was left out of
this release for that reason and because the game is 64-bit.) Instead:

1. Add an exclusion for the folder you unpack to, in Windows Security → Virus & threat
   protection → Manage settings → Exclusions, or in an administrator PowerShell:

   ```powershell
   Add-MpPreference -ExclusionPath "D:\SonicDreamTeam-PS5\PPSA99977"
   ```

2. Restore anything already quarantined (Windows Security → Protection history → Restore), or
   unpack the release again after adding the exclusion.
3. Optionally, report the false positive to Microsoft at
   <https://www.microsoft.com/wdsi/filesubmission>.

Remove the exclusion once the folder is on your console if you like.

### Settings

- **Output resolution:** 2560×1440. To use 1920×1080, change `-screen-width`/`-screen-height`
  and `desktop =` in `resources/profiles/sonic-dream-team.profile`.
- **Logs:** `resources/logs/`. To get Wine debug output, change `winedebug = -all` in the
  profile (for example to `err+all`).

## Building

Everything builds on Linux (tested on Ubuntu 24.04 under WSL2) with:

- `mingw-w64` (`x86_64-w64-mingw32-gcc`), `nasm`, `git`, `make`, `curl`, `python3` with
  `numpy` and `pillow`
- a checkout of **prospero-win at tag v0.3.0** (commit `404cac6`) with its build requirements,
  including the PS5 payload SDK (`/opt/ps5-payload-sdk`), and its host Wine built with
  `tools/build_host_wine.sh`
- a checkout of **PS5-Lapy-JB-Daemon** (the script checks out `v0.3.2-experimental`)
- the **prospero-win v0.3.0 release** (`prospero-win-v0.3.0.zip`), extracted: the
  `PPSA99995` folder is the base the app is built on

```sh
export PW=~/prospero-win                 # v0.3.0 checkout, host Wine built
export LAPY=~/PS5-Lapy-JB-Daemon
export PW_RELEASE=~/prospero-win-v0.3.0/PPSA99995
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
./build.sh            # result: out/PPSA99977
```

Steps can also be run alone:

| Command | Builds | Needs |
|---|---|---|
| `./build.sh dlls` | `mfdecoder/mfdecoder.dll`, `sdtfix/version.dll`. FFmpeg n7.1.1 is fetched and built first, LGPL-only and static (`mfdecoder/build-ffmpeg.sh`) | mingw-w64, nasm |
| `./build.sh prefix` | the DLLs, then `out/resources` (profile and Wine prefix). DXVK 2.6.2 is downloaded from its GitHub release and checked by SHA-256 | `PW` with host Wine built |
| `./build.sh title` | `out/title`: `eboot.bin`, `lapy.elf`, `sce_sys/` | `PW`, `LAPY`, payload SDK |

`build-title.sh` applies the no-spinner patch to the prospero-win checkout and puts the
checkout back afterwards. `build-prefix.sh` warns about any file that differs from the tested
build (`prefix/manifest.tsv` holds the tested hashes). With the versions above, the build
reproduces the tested release byte for byte.

`tools/` records how the prefix was trimmed: `trim_plan.py` decides what `drive_c` keeps
from a Wine `+loaddll` log of a play session plus a safety list, and the FTP scripts apply it on
a console. You don't need them to build.

### Debug logs for the two DLLs

Set `MFDECODER_LOG=<file>` or `SDTFIX_LOG=<file>` in Wine's environment to get a log from
mfdecoder or sdtfix.

## Licences

### This project

Copyright (C) 2026 the SonicDreamTeam-PS5 contributors.

mfdecoder, sdtfix, the build and prefix scripts, the tools, `title/make_bc7_dds.py` and
`title/0001-no-loading-spinner.patch` are free software under the **GNU Lesser General Public
License, version 2.1 or (at your option) any later version** (`LICENSE`). Each source file
carries an `SPDX-License-Identifier: LGPL-2.1-or-later` line. They come with no warranty.

### Third-party software in the built app

| Component | Where | Licence | Text (in the app folder) |
|---|---|---|---|
| [prospero-win](https://github.com/mpereiraesaa/prospero-win) v0.3.0 | `eboot.bin`, `win/` | LGPL-2.1-or-later | `LICENSE` |
| `eboot.bin` as a whole: prospero-win linked with the [PS5 Native App Boilerplate](https://github.com/mpereiraesaa/ps5-native-app-boilerplate) and the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk); `sce_module/libc.prx` | `eboot.bin`, `sce_module/` | GPL-3.0-or-later | `LICENSES/GPL-3.0.txt` |
| [Wine](https://gitlab.winehq.org/wine/wine) with prospero-win's patches, and the libraries Wine bundles | `win/wine/`, the prefix's Wine DLLs | LGPL-2.1-or-later (bundled libraries: their own licences) | `LICENSES/wine/` |
| [FFmpeg](https://ffmpeg.org) n7.1.1, linked statically into `mfdecoder.dll` (LGPL-only build) | prefix `system32/mfdecoder.dll` | LGPL-2.1-or-later | `LICENSES/ffmpeg/` |
| [DXVK](https://github.com/doitsujin/dxvk) 2.6.2, unmodified release | prefix `system32/d3d8,d3d9,d3d10core,d3d11,dxgi.dll` | zlib | `LICENSES/dxvk/LICENSE` |
| [PS5-Lapy-JB-Daemon](https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon) v0.3.2-experimental | `lapy.elf` | MIT | `LICENSES/Lapy-MIT.txt` |
| RADV, Mesa's Vulkan driver ([PS5_Mesa](https://github.com/mpereiraesaa/PS5_Mesa)), linked by [PS5_Vulkan](https://github.com/mpereiraesaa/PS5_Vulkan) with the [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK) platform layer and [PS5 MihawkGen](https://github.com/mihawk-99/PS5_MihawkGen) | `libvulkan.prx` | GPL-3.0-or-later as a whole (Mesa's own code: MIT) | `LICENSES/GPL-3.0.txt`, `LICENSES/Mesa-MIT.txt` |
| Mesa WGL/Zink (OpenGL) | `win/mesa-zink/` | MIT (some files: other permissive terms) | `LICENSES/Mesa-MIT.txt`, `LICENSES/mesa/` |
| llvm-mingw runtime, LLVM libunwind, compiler-rt, libc++ | PS5 modules, Mesa DLLs | Apache-2.0 WITH LLVM-exception; MinGW-w64 runtime notices | `LICENSES/Apache-2.0-WITH-LLVM-exception.txt`, `LICENSES/llvm-mingw/` |
| [FreeType](https://freetype.org) 2.13.3 (with zlib and BDF code) | `libfreetype.prx` | FreeType License | `LICENSES/freetype/`, `THIRD_PARTY.md` |
| [GnuTLS](https://gnutls.org) 3.8.13 with libtasn1 and parts of libunistring | `libgnutls.prx` | LGPL-2.1-or-later (libunistring tables: LGPL-3.0-or-later or GPL-2.0-or-later) | `LICENSES/gnutls/` |
| inih (in GnuTLS) | `libgnutls.prx` | BSD-3-Clause | `LICENSES/gnutls/lib-inih-LICENSE.txt` |
| [GNU Nettle](https://www.lysator.liu.se/~nisse/nettle/) 3.10.2 with mini-gmp | `libgnutls.prx` | LGPL-3.0-or-later or GPL-2.0-or-later (used under the LGPL) | `LICENSES/nettle/` |
| Mozilla root certificates (curl's extract) | `win/wine/share/wine/ca-certificates.crt` | MPL-2.0 | `LICENSES/MPL-2.0.txt` |

`THIRD_PARTY.md` (from prospero-win) gives the full notices and `SOURCES.txt` the exact source
revision of every part. mfdecoder and sdtfix are built with mingw-w64 GCC; the parts of its
runtime they contain (libgcc, the MinGW-w64 CRT startup) are under the GCC Runtime Library
Exception and the MinGW-w64 runtime licence, which put no conditions on the DLLs.

### Corresponding source

The built app is offered together with its source:

- **This project** (mfdecoder, sdtfix, the patch and the build): this repository, and a copy in
  the app's `SONIC-BUILD/source/`.
- **FFmpeg** n7.1.1, which `mfdecoder.dll` contains: `SONIC-BUILD/source/ffmpeg-7.1.1.tar.xz`
  in the app (the official release tarball), built with `mfdecoder/build-ffmpeg.sh`. To use a
  different FFmpeg, rebuild `mfdecoder.dll` with `mfdecoder/build.sh` and replace it in the
  prefix's `system32`.
- **`eboot.bin`**: prospero-win at tag v0.3.0 (commit `404cac6`) plus
  `title/0001-no-loading-spinner.patch`, built by `title/build-title.sh`; the boilerplate and
  SDK revisions are in `SOURCES.txt`.
- **Everything else** (Wine, Mesa, RADV, GnuTLS, Nettle, FreeType, Lapy, DXVK) is unmodified from
  the prospero-win v0.3.0 and DXVK 2.6.2 releases; `SOURCES.txt` names each repository and
  revision.

### Not included, and not covered by these licences

- **The game.** Sonic Dream Team, its code and its data belong to SEGA. Project Dream, the
  Windows build, is the work of [BeatzYT3](https://x.com/BeatzYT3); its files are covered by its author's terms. This project ships none of them, and the crash fix changes
  `GameAssembly.dll` only in memory on your console.
- **The tile art** (`title/icon0.png`, `title/pic0.png`, and `icon0.png`/`pic0.dds` in the
  app) is SEGA artwork, used for the home-screen tile only. It is not covered by the LGPL or
  any licence above. You can swap it for your own: `icon0.png` is 512×512, and
  `python3 title/make_bc7_dds.py image.png pic0.dds` makes the background.
- "Sonic", "Sonic Dream Team" and "SEGA" are trademarks of SEGA. This is an unofficial fan
  project, not affiliated with or endorsed by SEGA, Apple, Sony or the Project Dream authors.

## Credits

- **Project Dream**, the Windows build of Sonic Dream Team that this app runs: [BeatzYT3](https://x.com/BeatzYT3). All
  credit for bringing the game to Windows goes to them; this project only makes their build run
  on the PS5. Please support their work.
- **Sonic Dream Team**: SEGA / Sonic Team.
- **prospero-win**, **PS5-Lapy-JB-Daemon**, **PS5_Mesa**, **PS5_Vulkan**: mpereiraesaa and
  contributors; PS5 Native App Boilerplate: BlackBearReloaded; PS5_PayloadSDK and PS5 MihawkGen:
  Mihawk; the PS5 payload SDK: ps5-payload-dev; Lapy: Arksama (Team PHU).
- **Wine**, **DXVK**, **FFmpeg**, **Mesa**, **FreeType**, **GnuTLS**, **Nettle**: their authors.
