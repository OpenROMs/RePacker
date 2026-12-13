# OpenROM RePacker

**OpenROM RePacker** is a standalone C++17 toolkit for ROM hackers and modders. It
fingerprints unpacked console folders, unpacks disc images and classic cartridge ROMs
into editable trees, and packs them back into clean, bootable images.

`v1.2.0` adds Game Boy / Game Boy Color, Game Boy Advance and SNES cartridges, native
GameCube ISO support, raw PlayStation Mode2/2352 BIN/CUE images, and native Nintendo
3DS ExeFS / RomFS (IVFC) containers on top of the v1.0.0 disc, Nintendo DS, NES, N64 and
Mega Drive foundation.

- **Language:** C++17
- **License:** GPL-3.0
- **Build:** CMake + Catch2 + CTest
- **Outputs:** `librepacker` and the `repacker` CLI (`repacker.exe` on Windows)

---

## Supported formats

### Disc folders (fingerprint + pack)

| Console | Fingerprint | Pack behaviour |
| --- | --- | --- |
| PlayStation (PS1) | `SYSTEM.CNF` with `BOOT =` | Rebuilds ISO9660 |
| PlayStation 2 (PS2) | `SYSTEM.CNF` with `BOOT2 =` | Rebuilds ISO9660 |
| PlayStation Portable (PSP) | `PSP_GAME/PARAM.SFO` + `UMD_DATA.BIN` | Rebuilds ISO9660 |
| PlayStation 3 (PS3) | `PS3_GAME/PARAM.SFO` + `PS3_DISC.SFB` | Delegates to `pstools` |
| Xbox | `default.xbe` | Rebuilds XDVDFS (`.xiso`) |
| Xbox 360 | `default.xex` | Delegates (Xbox 360 image tools) |
| GameCube | `sys/boot.bin` + `sys/main.dol` + `files/`, magic `0xC2339F3D` | Rebuilds native GameCube ISO |
| Wii | same layout, magic `0x5D1C9EA3` | Delegates to `wit` |
| Wii U (Loadiine) | `code/*.rpx` + `content/` + `meta/` | Delegates to `wudtool` |
| Nintendo 3DS (ExeFS) | `header.json` format `exefs` + `files/` | Rebuilds ExeFS |
| Nintendo 3DS (RomFS) | `header.json` format `romfs` + `files/` | Rebuilds RomFS + IVFC |
| Nintendo 3DS (CCI/CIA) | `exefs/` + `romfs/` + `exheader.bin` | Delegates to `d3dse` |
| Dreamcast | `IP.BIN` (`SEGA SEGAKATANA`) or `1ST_READ.BIN` | Delegates to `gditools` |
| Sega Saturn | boot header containing `SEGA SEGASATURN` | Delegates to `gditools` |
| Nintendo DS | `header.bin` + `arm9.bin` + `arm7.bin` + `data/` | Rebuilds `.nds` |

### Packed images

| Format | Detection | Unpack | Pack |
| --- | --- | --- | --- |
| ISO9660 (`.iso`) | `CD001` primary volume descriptor | Yes | Yes |
| Xbox XDVDFS (`.iso`, `.xiso`) | `MICROSOFT*XBOX*MEDIA` at `0x10000` | Yes | Yes |
| Nintendo DS (`.nds`, `.srl`) | consistent NDS header offsets | Yes | Yes |
| NES (`.nes`) | `NES\x1A` iNES / NES 2.0 header | Yes | Yes |
| Nintendo 64 (`.z64`, `.n64`, `.v64`) | N64 byte-order magic | Yes | Yes |
| Mega Drive / Genesis (`.md`, `.gen`, `.bin`) | `SEGA` header at `0x100` | Yes | Yes |
| Game Boy / GBC (`.gb`, `.gbc`) | Nintendo logo / header checksum | Yes | Yes |
| Game Boy Advance (`.gba`) | Nintendo logo / complement checksum | Yes | Yes |
| SNES (`.sfc`, `.smc`) | LoROM/HiROM header at `0x7FC0`/`0xFFC0` | Yes | Yes |
| GameCube (`.iso`, `.gcm`) | `0xC2339F3D` at `0x1C` | Yes | Yes |
| PS1/PS2 Mode2 (`.bin`, `.cue`) | raw 2352-byte Mode 2 sectors | Yes | Yes |
| 3DS ExeFS (`.exefs`) | ExeFS entry table | Yes | Yes |
| 3DS RomFS (`.romfs`) | `IVFC` + `0x10000` type ID | Yes | Yes |

PS1/PS2/PSP folders can be packed directly to ISO9660. Xbox folders can be packed
directly to XDVDFS, GameCube folders to native GameCube ISO, and Mode2/2352 folders
back to BIN+CUE. Consoles that need keys, signatures or proprietary encryption are
intentionally delegated instead of guessed at (see below).

---

## Folder fingerprints

`repacker detect` checks each marker and reports the strongest match, a confidence
percentage, and the evidence it used.

| Marker | Result |
| --- | --- |
| `SYSTEM.CNF` contains `BOOT2 =` | PS2 |
| `SYSTEM.CNF` contains `BOOT =` | PS1 |
| `PSP_GAME/PARAM.SFO` + `UMD_DATA.BIN` | PSP |
| `PS3_GAME/PARAM.SFO` + `PS3_DISC.SFB` | PS3 |
| `default.xbe` | Xbox |
| `default.xex` | Xbox 360 |
| `sys/boot.bin` magic `0xC2339F3D` | GameCube |
| `sys/boot.bin` magic `0x5D1C9EA3` | Wii |
| `code/*.rpx` + `content/` + `meta/` | Wii U Loadiine |
| `exefs/` + `romfs/` + `exheader.bin` | Nintendo 3DS |
| `IP.BIN` containing `SEGA SEGAKATANA` | Dreamcast |
| Boot header containing `SEGA SEGASATURN` | Saturn |
| `header.bin` + `arm9.bin` + `arm7.bin` + `data/` | Nintendo DS |
| `header.json` + `prg.bin` + `chr.bin` | NES |
| `header.json` + `ipl3.bin` + `rom.bin` | Nintendo 64 |
| `header.json` + `rom.bin` with a `SEGA` console name | Mega Drive / Genesis |
| `header.json` + `rom.bin` (format `gb`, `gba`, `snes`) | Game Boy / GBA / SNES cartridge |
| `header.json` format `exefs` + `files/` | 3DS ExeFS |
| `header.json` format `romfs` + `files/` | 3DS RomFS |
| `repacker.json` format `mode2` | Raw PS1/PS2 Mode2/2352 disc |
| `repacker.json` / `header.json` | Unpacked folder metadata |

---

## CLI

```
repacker [options] detect <path>
repacker [options] unpack <input> <output-dir>
repacker [options] pack <input-dir> <output>
repacker --version | --help
```

Options:

| Option | Meaning |
| --- | --- |
| `--json` | Machine-readable JSON on stdout |
| `--force`, `-f` | Replace an existing output directory/file |
| `--verbose`, `-v` | Extra diagnostics |
| `--quiet`, `-q` | Suppress human-readable output |
| `--order <name>` | N64 output byte order: `z64`, `v64`, or `n64` (default preserves the input order) |
| `--help`, `-h` | Usage |
| `--version`, `-V` | Version |

### Detect

```console
$ repacker detect ./MyPS2Game
Path:       ./MyPS2Game
Console:    PlayStation 2 (PS2)
Code:       PS2
Kind:       disc-folder
Format:     ps2
Confidence: 97%
Evidence:
  - SYSTEM.CNF contains BOOT2 =
```

```console
$ repacker detect ./game.iso --json
{
  "confidence": 97,
  "console": "PS2",
  "console_name": "PlayStation 2 (PS2)",
  "evidence": [
    "ISO9660 primary volume descriptor",
    "SYSTEM.CNF contains BOOT2 ="
  ],
  "format": "iso9660",
  "kind": "disc-image",
  "path": "./game.iso"
}
```

### Unpack and pack

```console
$ repacker unpack game.iso ./game-folder
$ repacker unpack game.nds ./nds-folder
$ repacker unpack game.nes ./nes-folder
$ repacker unpack game.z64 ./n64-folder
$ repacker unpack game.md ./md-folder
$ repacker unpack game.gb ./gb-folder
$ repacker unpack game.gba ./gba-folder
$ repacker unpack game.sfc ./snes-folder
$ repacker unpack game.gcm ./gamecube-folder
$ repacker unpack game.cue ./ps1-folder
$ repacker unpack game.exefs ./exefs-folder
$ repacker unpack game.romfs ./romfs-folder
$ repacker pack ./game-folder rebuilt.iso
$ repacker pack ./nds-folder rebuilt.nds
$ repacker pack ./nes-folder rebuilt.nes
$ repacker pack ./n64-folder rebuilt.z64 --order v64
$ repacker pack ./md-folder rebuilt.md
$ repacker pack ./gb-folder rebuilt.gb
$ repacker pack ./gba-folder rebuilt.gba
$ repacker pack ./snes-folder rebuilt.sfc
$ repacker pack ./gamecube-folder rebuilt.gcm
$ repacker pack ./ps1-folder rebuilt.bin
$ repacker pack ./exefs-folder rebuilt.exefs
$ repacker pack ./romfs-folder rebuilt.romfs
```

Progress is written to **stderr** as whole-percent lines:

```
Progress: 0%
Progress: 12%
...
Progress: 100%
```

Use `--json` for clean machine output (progress lines are suppressed). JSON results
contain `command`, `input`, `output`, `console`, `kind`, `format`, `bytes`, `progress`
and the written `files`.

### Exit codes

| Code | Meaning |
| --- | --- |
| `0` | Success |
| `1` | Usage error |
| `2` | Detection failed / unsupported input |
| `3` | External tool required (delegation) |
| `4` | I/O or format error |

---

## NES (`.nes`)

`repacker unpack game.nes out/` writes:

```
out/
  header.json      # mapper, submapper, mirroring, battery, trainer, TV system, RAM
  prg.bin          # PRG-ROM
  chr.bin          # CHR-ROM (zero-length when the cartridge uses CHR-RAM)
  trainer.bin      # optional 512-byte trainer
  misc.bin         # optional trailing miscellaneous ROM data
```

`header.json` includes `ines_version` (1 or 2), `mapper`, `submapper`, `mirroring`,
`battery`, `trainer`, `four_screen`, `console_type`, `tv_system`, PRG/CHR sizes,
PRG/CHR RAM and NVRAM sizes/shifts, miscellaneous ROM count, and the original 16-byte
`header_hex`.

`repacker pack out/ rebuilt.nes` reads the actual `prg.bin` and `chr.bin` sizes and
updates the header automatically. NES 2.0 supports both the normal 16 KiB / 8 KiB unit
notation and the exponent-multiplier notation. Unknown header bits are preserved
through `header_hex`.

---

## Game Boy / Game Boy Color (`.gb`, `.gbc`)

`repacker unpack game.gb out/` writes:

```
out/
  header.json      # title, CGB flag, cartridge type, ROM/RAM size codes, region
  rom.bin          # full ROM image
```

On repack RePacker recalculates the **header checksum** at `0x14D`, the **global
checksum** at `0x14E-0x14F`, and the **ROM size code** at `0x148` from the actual
`rom.bin` length. The Nintendo logo and all other header bytes are preserved.

---

## Game Boy Advance (`.gba`)

`repacker unpack game.gba out/` writes `header.json` and `rom.bin`. On repack the
**complement checksum** at `0xBD` and the **header checksum** at `0xBE` are rebuilt
from the ROM header, so edited ROMs pass the BIOS checks.

---

## SNES (`.sfc`, `.smc`)

`repacker unpack game.sfc out/` writes:

```
out/
  header.json      # mapping, title, ROM size, RAM size, region, checksum fields
  rom.bin          # ROM without a 512-byte copier header
  copier_header.bin # optional 512-byte copier header
```

LoROM, HiROM, Ex-LoROM and Ex-HiROM are detected from the internal header. The 512-byte
copier header used by `.smc` files is preserved separately. On repack RePacker writes
the **checksum** and **complement** at `0xDC-0xDF` using the standard SNES sum, so
modified ROMs verify cleanly.

---

## Nintendo 64 (`.z64`, `.n64`, `.v64`)

Byte order is detected from the ROM magic and normalized to big-endian for editing:

| Extension | Magic | Layout |
| --- | --- | --- |
| `.z64` | `80 37 12 40` | big-endian |
| `.v64` | `37 80 40 12` | byte-swapped (16-bit) |
| `.n64` | `40 12 37 80` | little-endian (32-bit words) |

`repacker unpack game.z64 out/` writes:

```
out/
  header.json      # header fields, original byte order, detected CIC
  ipl3.bin         # 0xFC0-byte IPL3 boot code
  rom.bin          # ROM payload after 0x1000, normalized big-endian
```

On repack, `rom.bin` and `ipl3.bin` are combined with the header, CRC1/CRC2 are
recalculated for the detected CIC, and the result is written in the original byte
order. Use `--order z64|v64|n64` to override the output order. Supported CIC chips are
**6101, 6102, 6103, 6105 and 6106**; CIC is detected from the IPL3 CRC32 and can be
overridden with the `cic` field in `header.json`.

N64 CRC calculation requires at least **1 MiB + 4 KiB** of ROM data, which is the
region the IPL3 checksum routine covers.

---

## Sega Mega Drive / Genesis (`.md`, `.gen`, `.bin`)

`repacker unpack game.md out/` writes:

```
out/
  header.json      # console, titles, serial, region, SRAM and checksum metadata
  rom.bin          # full ROM image
```

`header.json` exposes `console_name`, `copyright`, `title_domestic`, `title_overseas`,
`serial`, `region`, an `sram` object (`present`, `type`, `start`, `end`), `rom_start`,
`rom_end` and the original `checksum`. Edits to these fields are applied to the ROM
header on repack.

`repacker pack out/ rebuilt.md` always updates:

- **ROM end address** at `0x1A4` to `size - 1`
- **16-bit checksum** at `0x18E` by summing all big-endian words from `0x200` to the end

`.bin` files are only fingerprinted as Mega Drive when the `SEGA` header is present at
`0x100`; `.md` and `.gen` files also use the extension as a hint.

---

## GameCube (`.iso`, `.gcm`)

GameCube discs use Nintendo's proprietary filesystem, not ISO9660. RePacker parses it
natively:

```
out/
  sys/boot.bin       # 0x440-byte boot header
  sys/bi2.bin        # 0x2000-byte BI2 region
  sys/apploader.img  # apploader header + code + trailer
  sys/main.dol       # boot DOL
  sys/fst.bin        # original file string table
  files/             # game files, directory tree preserved
```

On repack RePacker rebuilds the FST, places every file at an aligned offset, and
patches the boot header's DOL/FST/user-area offsets. `files/` edits are therefore
reflected in a bootable `.iso`/`.gcm` without an external `wit` install.

---

## PlayStation Mode2/2352 (`.bin`, `.cue`)

`repacker unpack game.cue out/` (or a raw `.bin`) writes the ISO9660 tree plus:

```
out/
  system_area.bin   # 16-sector ISO9660 system area
  sectors.bin       # 32-byte metadata per raw sector (sync, header, subheader, form)
  raw_form2.bin     # original Form 2 sectors (XA audio/video) preserved byte-for-byte
  mode2.json        # sector count, Form 2 count, user-data offsets
  repacker.json     # format: mode2
```

On repack RePacker rebuilds the 2048-byte ISO payload, wraps every sector in the
2352-byte Mode 2 layout, preserves the original sector headers/subheaders, and
recalculates the Yellow Book **EDC** and **ECC P/Q** fields for Form 1 sectors. A
matching `.cue` sheet (`TRACK 01 MODE2/2352`) is written next to the output `.bin`.

---

## Nintendo 3DS ExeFS and RomFS

Standalone ExeFS and RomFS containers are handled natively; CCI/CIA packaging still
needs `d3dse`/`makerom`.

**ExeFS** (`.exefs`) unpacks to `header.json` plus `files/code.bin`, `files/banner.bin`,
`files/icon.bin`, and so on. Repacking rebuilds the 0x200-byte entry table and aligns
each entry to 0x200.

**RomFS** (`.romfs`) unpacks the IVFC-wrapped tree to `header.json` plus `files/`, with
UTF-16LE names converted to UTF-8 paths. Repacking rebuilds:

- the RomFS directory/file metadata and both hash tables
- UTF-16LE names and parent/sibling/child links
- the three-level **IVFC SHA-256 hash tree** (master hash, level 1, level 2)

so edited RomFS trees remain readable by 3DS tools and the console.

---

## Nintendo DS (`.nds`)

`repacker unpack game.nds out/` produces:

```
out/
  header.bin                  # 0x4000 header region (header + padding)
  header.json                 # parsed metadata and original offsets
  arm9.bin                    # ARM9 binary (including the secure area when present)
  arm7.bin
  banner.bin                  # when the ROM has a banner (0x840, or 0x23C0 for DSi)
  arm9_overlay_table.bin      # raw overlay table, when present
  arm9_overlays/overlay_<id>.bin
  arm7_overlay_table.bin
  arm7_overlays/overlay_<id>.bin
  data/                       # full NitroFS tree
  fat/file_<id>.bin           # FAT entries not referenced by FNT or overlays
```

`repacker pack out/ rebuilt.nds` rebuilds the FNT and FAT from the `data/` tree,
relocates ARM9/ARM7/overlay/banner/file data, updates every offset and size in the
header, and recalculates:

- **Header CRC16** at `0x15E` (CRC-16, reflected `0xA001`, init `0xFFFF`)
- **Nintendo logo CRC16** at `0x15C` (fixed `0xCF56` for the standard logo)
- **Secure-area CRC16** at `0x6C` when ARM9 starts at `0x4000`
- **Total used ROM size** (`0x80`) and **device capacity** (`0x14`)

Overlay table entries keep their RAM/BSS/SINIT fields; their `file_id` fields are
rewritten to point at the relocated overlay files.

---

## ISO9660 and XDVDFS

Unpacking a disc image writes a normal folder tree plus:

- `system_area.bin` — the raw boot/system area (`0x8000` bytes for ISO9660, `0x10000`
  for XDVDFS), preserved byte-for-byte on repack
- `repacker.json` — format, console, volume metadata, and per-file sizes/CRC32s

ISO9660 packing writes a fresh primary volume descriptor, path tables, directory
records and file extents. Identifiers are normalized to ISO9660 level 2 (uppercase,
31 characters, `;1` version suffix on files). XDVDFS packing writes the
`MICROSOFT*XBOX*MEDIA` header and balanced directory trees with the tree root at
directory offset zero, as XDVDFS readers expect.

---

## Delegation hooks

RePacker refuses to guess at formats that need keys or proprietary toolchains. It exits
with code `3` and names the tool:

| Console | Tool | Why |
| --- | --- | --- |
| PS3 | `pstools` | encrypted SELF/EDAT content |
| Wii U | `wudtool` / `JWUDTool` | disc keys and WUD/WUX layout |
| 3DS CCI/CIA | `d3dse` / `makerom` | encrypted CCI/CIA packaging (standalone ExeFS/RomFS are native) |
| Wii | `wit` (Wiimms ISO Tools) | encrypted proprietary disc filesystem |
| Dreamcast / Saturn | `gditools` / `mkisofs` | GD-ROM and Saturn layouts |

The message tells you what to run; once you have a plain ISO9660 image, RePacker can
unpack and repack it normally.

---

## Building

Requirements: CMake 3.16+, a C++17 compiler, and network access the first time CMake
configures (Catch2 is fetched with a pinned SHA-256).

```console
$ cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
$ cmake --build build --parallel
$ ctest --test-dir build --output-on-failure
```

Catch2 is pinned to `v3.7.1` with
`SHA256=c991b247a1a0d7bb9c39aa35faf0fe9e19764213f28ffba3109388e62ee0269c`.

Install:

```console
$ cmake --install build --prefix /usr/local
```

This installs `librepacker`, the `repacker` CLI, public headers, and the license/readme.

### Project layout

```
include/repacker/         public headers
  cartridge/nds.h         Nintendo DS header, FNT/FAT, overlays
  cartridge/nes.h         iNES / NES 2.0 header and cartridge data
  cartridge/n64.h         N64 byte order, IPL3 and CIC checksums
  cartridge/megadrive.h   Mega Drive / Genesis header and checksum
  cartridge/gb.h          Game Boy / GBC header and checksums
  cartridge/gba.h         GBA header and checksums
  cartridge/snes.h        SNES mapping/header and checksum
  disc/iso9660.h          ISO9660 reader/writer
  disc/xiso.h             XDVDFS reader/writer
  disc/gamecube.h         native GameCube filesystem
  disc/mode2.h            raw Mode2/2352 BIN/CUE
  disc/edcecc.h           Yellow Book EDC/ECC
  disc/exefs.h            3DS ExeFS
  disc/romfs.h            3DS RomFS + IVFC
  byte_buffer.h           bounds-checked byte buffer
  checksum.h              CRC32 and NDS CRC16
  sha256.h                SHA-256 for IVFC
  fingerprint.h           console detection
  json.h                  dependency-free JSON
  repacker.h              unpack/pack dispatch API
src/                      implementations
tests/                    Catch2 round-trip and fingerprint tests
.github/workflows/        5-platform CI and release packaging
```

---

## Tests

The suite covers:

- Every console folder fingerprint, plus packed `.iso`, `.xiso`, `.nds`, `.nes`,
  `.z64`, `.n64`, `.v64`, `.md`, `.gen`, `.gb`, `.gbc`, `.gba`, `.sfc`, `.smc`,
  GameCube `.iso`/`.gcm`, Mode2 `.bin`/`.cue`, `.exefs` and `.romfs` detection
- NES round trips for iNES 1.0 and NES 2.0, including trainer, misc data, mapper and
  mirroring flags, automatic PRG/CHR size updates, and exponent-multiplier sizes
- N64 round trips in all three byte orders with CIC 6101/6102/6103/6105/6106 CRC1/CRC2
  reference values and IPL3-based CIC detection
- Mega Drive round trips verifying the `0x18E` checksum, `0x1A4` ROM end address,
  title/serial/region edits and SRAM metadata
- Game Boy / GBC round trips verifying header, global and ROM-size checksums
- GBA round trips verifying the complement and header checksums
- SNES round trips for LoROM/HiROM and 512-byte copier-header preservation
- Native GameCube FST rebuild and file round trip
- Mode2/2352 round trip with a Yellow Book EDC/ECC reference vector and BIN+CUE output
- ExeFS entry-table round trip and RomFS directory/file rebuild with a three-level
  IVFC SHA-256 hash-tree verification
- ISO9660 round trip with nested folders, empty files, empty directories, and a
  preserved system area
- XDVDFS round trip with nested folders, empty files, a preserved system area, and
  valid directory trees
- Nintendo DS round trip from a hand-built fixture: NitroFS files, overlays, banner,
  orphan FAT entries, FNT/FAT relocation, and header/logo/secure CRC verification
- JSON, CRC32, and NDS CRC16 unit tests (including the fixed `0xCF56` logo checksum)

```console
$ ctest --test-dir build --output-on-failure
```

---

## CI and releases

- `.github/workflows/ci.yml` builds and tests on **linux/x86_64**, **linux/arm64**,
  **macos/x86_64**, **macos/arm64**, and **windows/x86_64**. Linux jobs run `ldd`,
  macOS jobs run `otool -L`, and Windows jobs run `dumpbin /DEPENDENTS`.
- `.github/workflows/release.yml` packages the CLI, static library, headers, license
  and readme for the same five platforms and attaches them to the GitHub release.

Tagging `v1.2.0` produces:

```
repacker-1.2.0-linux-x86_64.tar.gz
repacker-1.2.0-linux-arm64.tar.gz
repacker-1.2.0-macos-x86_64.tar.gz
repacker-1.2.0-macos-arm64.tar.gz
repacker-1.2.0-windows-x86_64.zip
```

---

## Limitations

- ISO9660 support is the primary volume descriptor only; Rock Ridge, Joliet and
  multi-extent files are not interpreted. File names are normalized on repack.
- XDVDFS support targets standard single-partition Xbox game images.
- NDS support assumes a standard NitroFS FNT/FAT layout. DSi-only extended headers are
  preserved byte-for-byte but not interpreted.
- PS3, Wii U, 3DS CCI/CIA, Wii, Dreamcast and Saturn folder packing is delegated to
  the tools listed above. Standalone GameCube, Mode2/2352, ExeFS and RomFS containers
  are handled natively.
- Mode2 Form 2 sectors are preserved from `raw_form2.bin`; editing their 2324-byte
  payload is intentionally left to dedicated XA/STR tools.
- RomFS support covers unencrypted standalone RomFS images, not encrypted CCI/CIA
  partitions. ExeFS supports up to 10 entries, matching the format limit.
- NES exponent-multiplier sizes are supported, but odd ROM sizes must be padded to a
  representable size.
- N64 CRC calculation assumes the standard 1 MiB IPL3 checksum window; ROMs smaller
  than 1 MiB + 4 KiB are rejected.
- Mega Drive checksums follow the standard word sum from `0x200`; ROMs with odd byte
  lengths are padded with one zero byte on repack.

---

## License

OpenROM RePacker is licensed under the **GNU General Public License v3.0**. See
[`LICENSE`](LICENSE).
