# LHARK Archive Format and Compression Notes

This document describes the on-disk format and algorithms of LHARK v0.4d
(`LHARK.EXE`, Kerwin F. Medina, 1995–1996), reconstructed from the supplied
disassembly listing and binary.

LHARK uses the LHA/LHarc container format (level 1 headers) with its own
compression method identifier `-lh7-`.  That identifier conflicts with the
standard LHA `-lh7-` method; some tools call the LHARK variant `-lk7-` or
detect it by context.

---

## 1. Archive Container

An archive is a sequence of entries.  Each entry consists of a header followed
immediately by the packed data bytes.  An archive normally ends with a single
`00` byte where the next header would start (EOF without that byte is also
accepted by LHARK).

LHARK writes level-1 headers and stores path names directly in the level-1
header name field.  It does not use level-2 headers or extended headers when
creating archives, although its reader understands common extended headers.

### 1.1 Level-1 Header

All multi-byte fields are little-endian.

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | Header size minus 2: `25 + name_len` for a base header without extensions |
| 1 | 1 | Header checksum: low 8 bits of the sum of bytes from offset 2 to the end of the base header |
| 2 | 5 | Method ID, `-lh0-`, `-lh5-`, `-lh7-`, or `-lhd-` |
| 7 | 4 | Packed/skip size (includes extended headers if present) |
| 11 | 4 | Original uncompressed file size |
| 15 | 2 | MS-DOS time |
| 17 | 2 | MS-DOS date |
| 19 | 1 | MS-DOS file attribute byte |
| 20 | 1 | Header level (`1`) |
| 21 | 1 | File name length (`name_len`) |
| 22 | `name_len` | File name (NUL not included) |
| `22 + name_len` | 2 | File CRC-16 |
| `24 + name_len` | 1 | OS identifier (`0x20`, space, for LHARK) |
| `25 + name_len` | 2 | Size of next extended header (`0` if none) |

The base header is `27 + name_len` bytes total.  When extended headers are
present, each extended header begins with a type byte, carries its data, and
ends with the 2-byte size of the next extended header.  The size field counts
the entire extended header including the type byte and trailing next-size
field.  Extended headers are counted in the packed/skip size, so the real
packed data size is `skip_size - sum(extended_header_sizes)`.

LHARK's reader recognizes extended header types:

| Type | Meaning |
|---:|---|
| `0x00` | Common header (CRC and optional data) |
| `0x01` | Long file name |
| `0x02` | Directory name (`0xFF` bytes separate directory components) |
| `0x40` | MS-DOS attribute word |

Level-2 reading is also implemented by LHARK: a 26-byte base header plus a
chain of extended headers.  Levels 0/1 use the 1-byte header size field and
2-byte next-extended-header size; level 2 uses a 2-byte total header size and
2-byte extended-header sizes.

### 1.2 File Name and Paths

* Without the `-p` path option, the header stores only the base name selected
  with the equivalent of `basename()`.
* With `-p`, leading drive and root information is removed, but relative
  directory components are retained in the name.
* Names are converted to backslashes on output.
* File names are normally uppercased (DOS style); `-i` preserves/compares case
  sensitivity.
* On extraction without `-p`, directory components are stripped before
  creating files.  With `-p`, directories are created as needed.

### 1.3 Checksums and CRC-16

The header checksum is a simple 8-bit sum of the header bytes from offset 2
through the end of the base header.

File data uses CRC-16/ARC (reflected polynomial `0xA001`), initial value `0`,
stored little-endian in the header.  The CRC is computed over the original
uncompressed bytes, not over encrypted or compressed bytes.

### 1.4 Timestamps and Attributes

MS-DOS date/time fields use the standard packed representation:

* Date: bits 15–9 = year − 1980, bits 8–5 = month (1–12), bits 4–0 = day.
* Time: bits 15–11 = hour, bits 10–5 = minute, bits 4–0 = seconds / 2.
* Attribute bits: `0x01` read-only, `0x02` hidden, `0x04` system,
  `0x10` directory, `0x20` archive.

---

## 2. Methods

| Method | Meaning |
|---|---|
| `-lh0-` | Stored (raw bytes) |
| `-lh4-` | Standard LHA LH4 (decoder supported, 4 KiB history) |
| `-lh5-` | Standard LHA LH5 (8 KiB history, max match 256) |
| `-lh6-` | Standard LHA LH6 (decoder supported, 32 KiB history) |
| `-lh7-` | LHARK custom LH7 (64 KiB history, max match 514) |
| `-lhd-` | Directory entry, no data |

### 2.1 Bitstream Convention

All Huffman methods read bits most significant bit first.  The bitstream is a
sequence of 16-bit big-endian words; a partial final word is padded with zero
bits.

### 2.2 Common Huffman Table Encoding

Huffman codes are canonical: symbols are ordered first by code length, then by
symbol number, and codes of a given length are assigned consecutively.

Each compression block starts with a 16-bit count of commands/tokens in the
block, followed by up to three Huffman trees:

1. **Temp tree** used to decode the code-length table:
   * 5-bit field `n`.
   * If `n == 0`, a 5-bit single-symbol value follows.
   * Otherwise `n` length values are read.  A length value is 3 bits; a value
     of `7` means further 1-bits are read and added until a 0-bit ends the
     escape sequence.
   * After the third length value, a 2-bit count of additional zero-length
     entries follows.

2. **Literal/length code table**:
   * 9-bit field `n` (number of entries to describe).
   * If `n == 0`, a 9-bit single-symbol value follows.
   * Otherwise symbols are decoded through the temp tree until `n` entries are
     filled:
     * `0` = run of 1 zero length
     * `1` = read 4 bits, run of `value + 3` zeros
     * `2` = read 9 bits, run of `value + 20` zeros
     * `v >= 3` = one code length of `v - 2`

3. **Offset tree**:
   * Same length-value encoding as the temp tree, but with method-specific
     count bits and alphabet size.

### 2.3 LH5/LH4/LH6 (Standard LHA Family)

Parameters:

| Method | Literal/length symbols | Offset count bits | Offset symbols |
|---|---:|---:|---:|
| `-lh4-` | 510 | 4 | 16 |
| `-lh5-` | 510 | 4 | 16 |
| `-lh6-` | 510 | 5 | 16 |

Token decoding:

* Symbol `< 256`: literal byte.
* Symbol `256..509`: match length `symbol - 253` (3..256).
* Follow with an offset symbol from the offset tree:
  * `code <= 1`: `d0 = code`
  * `code > 1`: read `code - 1` bits `low`; `d0 = (1 << (code - 1)) + low`
  * Actual distance is `d0 + 1`; source is `position - distance`.
* Copying is byte-by-byte and may overlap the current position.

Suggested encoder limits: LH4 4 KiB, LH5 8 KiB, LH6 32 KiB; LHARK's LH5
encoder uses an 8 KiB history and maximum match length 256.

### 2.4 LHARK LH7 (`-lh7-`, sometimes `-lk7-`)

Differences from the standard LH5 family:

* 64 KiB history window.
* Literal/length tree has 289 symbols (0..288).
* Offset tree count/single-symbol fields are 6 bits, with alphabet size 33
  (codes 0..31 used).
* Max match length is 514.

Literal/length symbol interpretation:

| Symbol range | Match length |
|---|---|
| `0..255` | Literal byte |
| `256..263` | `symbol - 253` (3..10) |
| `264..287` | `n = (symbol - 260) / 4`; read `n` bits `low`; `length = ((4 + (symbol % 4)) << n) + low + 3` |
| `288` | 514 |

Offset symbol interpretation:

* `code <= 3`: `d0 = code`
* `code >= 4`: `n = (code - 2) / 2`; read `n` bits `low`;
  `d0 = ((2 + (code % 2)) << n) + low`
* Actual distance is `d0 + 1`.

The copy source is `position - distance`, with overlapping copies allowed.

LHARK offers several encoder search strategies selected with `-t...`
(`tt`, `ta1`, `ta2`, `toa`, `tob`), but they all emit the same `-lh7-`
bitstream format.

---

## 3. Encryption

LHARK encryption is a custom block cipher applied to the packed data stream.
There is no encryption flag in the header; the user must specify the `-e`
password option on both compression and extraction.

Encryption is applied in independent 8-byte blocks; only complete 8-byte blocks
are processed (`floor(length / 8)` blocks), and any trailing 1–7 bytes are left
untouched.  The cipher state consists of:

* 8 32-bit round keys `K[0..7]`
* a 256-byte substitution/round table `T[0..255]`
* two 32-bit halves `L` and `R` per 8-byte block (little-endian)

### 3.1 Key Setup

The 32-byte key seed is:

```
A6 0B 31 D1 AC B5 DF 98 DB 72 FD 2F B7 DF 1A D0
ED AF E1 B8 96 7E 26 6A 45 90 7C BA 99 7F 2C F1
```

1. Pad or truncate the password to 32 bytes, with zero padding.
2. Initialize `K[0..7]` from the 32-byte seed XOR the padded password,
   interpreted as little-endian 32-bit words.
3. Initialize `T[0..255]` by repeating the password string cyclically.
4. Start with `L = R = 0`.
5. Repeat 4 times:
   * Encrypt the 8-byte state `(L, R)`.
   * Store the resulting 8 bytes little-endian into `T[i*8 .. i*8+7]`,
     overwriting the first 32 bytes of `T` progressively.
6. Repeat 4 more times:
   * Encrypt the carried 8-byte state `(L, R)`.
   * Store the resulting `L` and `R` as two little-endian 32-bit words into
     `K[2*i]` and `K[2*i+1]` (later iterations see the updated earlier keys).

### 3.2 Block Cipher Rounds

Rotations are 32-bit left rotations by `count & 31`.  The round count is
derived from the low 16 bits of the current state word:

* `add_count(x) = (low16(x) + T[(x >> 8) & 0xFF]) & 31`
* `xor_count(x) = (low16(x) ^ T[(x >> 8) & 0xFF]) & 31`

Eight rounds, with `rotl32(v,c)`:

```
L = rotl32(L ^ R, add_count(R)) + K[0]
R = rotl32(R ^ L, add_count(L)) + K[1]
L = rotl32(L + R, xor_count(R)) ^ K[2]
R = rotl32(R + L, xor_count(L)) ^ K[3]
L = rotl32(L + K[4], add_count(R)) ^ R
R = rotl32(R + K[5], add_count(L)) ^ L
L = rotl32(L ^ K[6], xor_count(R)) + R
R = rotl32(R ^ K[7], xor_count(L)) + L
```

Decryption applies the inverse operations in reverse round order using
32-bit right rotations and corresponding subtraction/XOR/rotation-count
relationships.

---

## 4. SFX Executables

The `s` command converts an archive into a self-extracting DOS executable:

* It writes a fixed 0x9B3-byte embedded MZ loader stub at the start.
* It appends the archive entries after the stub, rebuilding level-1 headers.
* The archive extension is replaced by `.EXE`.
* The embedded stub is stored in `sfx_stub.c`/`sfx_stub.h` in this
  reconstruction.

The reader locates the first `-lh` signature within the first 0x4000 bytes,
which allows extracting archives with an SFX loader or archive comments before
the first entry.

---

## 5. Command Summary (Mode A)

```
lhark command archive[.lzh] [-options...] [dir] [@][files...]
```

Commands:

| Command | Action |
|---|---|
| `a` | Add files |
| `u` | Update files newer than archived copies |
| `f` | Freshen existing archived files |
| `c` | Check the executable checksum |
| `e` | Extract |
| `l` | List |
| `t` | Test |
| `o` | Toggle mode marker in the executable |
| `d` | Delete entries |
| `s` | Create self-extracting executable |
| `p` | Print file data to stdout |

Common options:

| Option | Meaning |
|---|---|
| `-m` | Move/delete source files after archiving |
| `-v` | Verify resulting archive |
| `-p` | Save/extract paths |
| `-k` | Keep temporary file on abort |
| `-r` | Recurse subdirectories |
| `-s` | Set archive timestamp to newest entry timestamp |
| `-e` | Encrypt/decrypt with password |
| `-o` | Overwrite existing files without asking |
| `-i` | Case-sensitive file names |
| `-a` | Include any attributes |
| `-d` | Include directory entries |
| `-l` | Long file names |
| `-c0` / `-c5` / `-c7` | Compression method (store / LH5 / LH7) |
| `-tt`,`-ta1`,`-ta2`,`-toa`,`-tob` | Compression search effort (fast to maximum) |
| `--` | Treat `@` and `-` as ordinary filename characters |

Mode B uses a different command/option set (`m` move, `x` extract with paths,
`v` view/list, etc.) and is selected by the executable mode marker
(`SGC` for mode A / `SHA` for mode B in the original binary).
