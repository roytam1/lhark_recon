# LZARK — LHARK v0.4d Reconstruction

LZARK is a C89 reconstruction of the DOS archiver **LHARK v0.4d**
(`LHARK.EXE`, originally by Kerwin F. Medina). It reads and writes LHA/LHarc
level-1 archives and implements LHARK's own `-lh7-` compression method, along
with standard `-lh0-` (stored) and `-lh5-` compression.

The reconstruction was produced from `LHARK.EXE.lst` and the original
`LHARK.EXE`, which is preserved unmodified in this repository. The source is
portable C89 and builds with both GCC and Microsoft Visual C++ 6.0.

## Features

- Archive commands: add, update, freshen, extract, list, test, delete, print,
  check, create self-extracting executables, and toggle the original mode
  marker.
- Compression methods:
  - `-lh0-` stored
  - `-lh5-` standard LHA LH5 (8 KiB window, max match 256)
  - `-lh7-` LHARK custom LH7 (64 KiB window, max match 514)
  - Read support for LH4, LH5, LH6, LH7, stored data, and directory entries
- Configurable compression search effort via `-tt`, `-ta1`, `-ta2`, `-toa`,
  and `-tob`.
- LHARK's custom block encryption (`-e` password option).
- Self-extracting DOS executable creation with the embedded SFX stub.
- Path preservation, recursion, response files, long file name headers,
  timestamp/attribute handling, CRC-16 verification, and mode A / mode B
  command sets.

For the complete on-disk format, codec details, encryption algorithm, and
command reference, see [FORMAT.md](FORMAT.md).

## Repository Layout

| File | Purpose |
|---|---|
| `main.c` | Command-line interface, archive reading/writing, file operations, SFX handling |
| `codec.c`, `codec.h` | LH4/LH5/LH6/LH7 decompression and LH5/LH7 compression |
| `crypt.c`, `crypt.h` | LHARK block cipher encryption/decryption |
| `sfx_stub.c`, `sfx_stub.h` | Embedded SFX loader stub bytes |
| `FORMAT.md` | Archive format, algorithms, and command documentation |
| `Makefile` | GCC build rules |
| `LHARK.EXE` | Original DOS binary (reference, left untouched) |
| `LHARK.EXE.lst` | Original disassembly listing used for reconstruction |

## Building

### GCC (MinGW / MSYS2)

From the repository directory:

```sh
make
```

Or compile directly:

```sh
gcc -std=c89 -O2 -Wall -Wextra -o lzark.exe main.c codec.c crypt.c sfx_stub.c
```

### Microsoft Visual C++ 6.0

Open a command prompt initialized with `VCVARS32.BAT`, change to the repository
directory, and run:

```bat
cl /nologo /W3 /O2 /Fe:lzark.exe main.c codec.c crypt.c sfx_stub.c
```

The reconstructed program is named `lzark.exe`. The original DOS binary
`LHARK.EXE` is not rebuilt or modified.

## Usage

```text
lzark.exe command archive[.lzh] [-options...] [dir] [@][files...]
```

Mode A commands (default):

| Command | Action |
|---|---|
| `a` | Add files to an archive |
| `u` | Update files newer than archived copies |
| `f` | Freshen existing archived files |
| `c` | Check the archive/executable |
| `e` | Extract files |
| `l` | List archive contents |
| `t` | Test archive integrity |
| `o` | Toggle the executable mode marker (mode A / mode B) |
| `d` | Delete entries |
| `s` | Create a self-extracting executable |
| `p` | Print file contents to stdout |

Examples:

```bat
:: Add files using the default LH7 method
lzark.exe a demo.lzh file1.txt file2.txt

:: Add a directory recursively with paths and maximum LH7 compression
lzark.exe a source.lzh -r -p -c7 -tob src

:: List or test an archive
lzark.exe l demo.lzh
lzark.exe t demo.lzh

:: Extract into the current directory
lzark.exe e demo.lzh

:: Create an encrypted archive
lzark.exe a secret.lzh -e secret.txt

:: Create a self-extracting archive
lzark.exe s demo.lzh
```

### Compression Options

| Option | Meaning |
|---|---|
| `-c0` | Store files without compression |
| `-c5` | Compress with standard LH5 |
| `-c7` | Compress with LHARK LH7 (default) |
| `-tt` | Fastest search effort |
| `-ta1`, `-ta2` | Default search effort (`-ta2` is the default) |
| `-toa`, `-tob` | Stronger search effort; also tries the default search and keeps the smaller result |

Common options:

| Option | Meaning |
|---|---|
| `-m` | Move/delete source files after archiving |
| `-v` | Verify the resulting archive/file |
| `-p` | Save or restore paths |
| `-k` | Keep the temporary file on abort |
| `-r` | Recurse subdirectories |
| `-s` | Set the archive timestamp to the newest entry timestamp |
| `-e` | Encrypt or decrypt with a password |
| `-o` | Overwrite existing files without asking |
| `-i` | Do not ignore case in file names |
| `-a` | Include any attributes |
| `-d` | Include directory entries |
| `-l` | Use long file names |
| `--` | Treat `@` and `-` as ordinary file-name characters |

Run `lzark.exe` without arguments, or with an invalid command, to display the
built-in mode A / mode B usage text.

## Compatibility Notes

- Archives use LHA/LHarc **level-1 headers**.
- LHARK writes its custom `-lh7-` method identifier, which conflicts with the
  standard LHA `-lh7-` method. Some external tools refer to the LHARK variant
  as `-lk7-` or detect it by context.
- The custom encryption cipher has no header flag; the same `-e` password
  option must be supplied when extracting an encrypted archive.
- File timestamps and attributes use MS-DOS packed date/time and attribute
  bits as stored in the archive header.

## Reference

The original program banner reads:

> FASTER! Higher-Performance File-Compression Program  
> Kerwin F. Medina

`FORMAT.md` contains the full reconstructed technical documentation:
container layout, header fields, Huffman table encoding, LH5/LH7 token
formats, encryption rounds, SFX structure, and command/option tables.
