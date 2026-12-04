# hackident

**`macid` — the identifier part of Hackintool's System report as a command-line tool, for Mac OS X 10.6 Snow Leopard and later.**

Hackintool needs macOS 12 or newer. `macid` is a single C binary that reads the same Mac identifiers and iMessage keys from the IORegistry, and decodes, generates and verifies serials with the same [macserial](https://github.com/acidanthera/OpenCorePkg/tree/master/Utilities/macserial), bundled here in `MacSerial/`, on any Intel Mac from 10.6 up (32- and 64-bit) and on Apple Silicon under Rosetta 2. It has no GUI, so it also works over SSH and in scripts.

Every serial, board serial number and UUID in the examples below was generated with `macid generate` or made up; none comes from a real machine.

## Usage

| Command | Does |
|---|---|
| `macid` | Shows this Mac's identifiers, the decoded serial and the iMessage keys |
| `macid decode <serial>` | Decodes a serial number |
| `macid generate [model]` | Generates a serial, board serial number (MLB) and SmUUID for a model (`iMac19,1`); without a model, for this Mac |
| `macid verify <mlb>` | Checks a board serial number |
| `macid list` | Lists the 121 models macserial knows |
| `macid --help` | Usage |

Exit status is 0 on success and for a serial that is *Possibly* valid, 1 for *Unlikely*, an unknown model or a usage error.

### Report

```
$ ./macid
System Info
  OS                     Mac OS X 10.6.8 (Build 10K549)
  Model Identifier       MacPro5,1
  Board ID               Mac-F221BEC8
  FW Version             144.0.0.0.0
  Serial Number          CK115PY0EUH
  Hardware UUID          6E0A2C73-6B4D-5A98-9F3E-1C2D3E4F5A6B
  System ID              0B1C2D3E-4F5A-6B7C-8D9E-FA0B1C2D3E4F
  ROM                    A4B1C2D3E4F5
  Board Serial Number    CK11402JBBH8L

Serial Info
  Country                Ireland (Cork)
  Year                   2011
  Week                   04.09.2011-04.15.2011
  Line                   2652 (copy 1)
  Model                  Mac Pro (Mid 2010)
  Model Identifier       MacPro5,1
  Valid                  Possibly

iMessage Keys
  Gq3489ugfi             (absent)
  Fyp98tpgj              (absent)
  kbjfrfpoJU             (absent)
  oycqAZloTNDm           (absent)
  abKPld1EcMni           (absent)
```

`(absent)` means the registry entry has no such key. Which values exist depends on the machine:

- **ROM and Board Serial Number** are read from NVRAM when those variables exist. Otherwise `macid` derives them the way macOS does on a real Mac: the ROM is the last 6 bytes of SHA-256 of the chip ID (`IODeviceTree:/chosen` `unique-chip-id`) on Apple Silicon, and the MAC address of `en0`, the built-in Ethernet (or Wi-Fi) port, on Intel. The board serial number comes from the firmware's `mlb-serial-number` (Apple Silicon) or `processor-memory-board-serial-number` (Intel) device-tree property. A board serial number from NVRAM with a bad length or checksum is shown with `⚠︎ Invalid length or checksum`; the firmware's own value is not checked.
- **iMessage Keys** are published by macOS once iMessage is set up (OS X 10.8 or later), so they are absent on 10.6 and on an install that never signed in. Each key is an encoded copy of one identifier, used by macOS to build the iMessage and iCloud device validation data:

| Key | Encoded from |
|---|---|
| `Gq3489ugfi` | Serial number |
| `Fyp98tpgj` | Hardware UUID (`IOPlatformUUID`) |
| `kbjfrfpoJU` | Root (boot volume) UUID |
| `oycqAZloTNDm` | ROM |
| `abKPld1EcMni` | MLB |

### Decode, generate, verify

```
$ ./macid decode C02ZNDYWKGYG
  Country                China (Quanta Computer)
  Year                   2019
  Week                   11.05.2019-11.11.2019
  Line                   2002 (copy 1)
  Model                  MacBook Pro (15-inch, 2018)
  Model Identifier       MacBookPro15,1
  Valid                  Possibly

$ ./macid generate iMac19,1
  Serial Number          C02YNTZMJV3Q
  Board Serial Number    C02918902J9LNV9FB
  SmUUID                 8F49257D-B688-4FD9-8946-08DBC57AB7D1

  Country                China (Quanta Computer)
  Year                   2019
  Week                   05.07.2019-05.13.2019
  Line                   2979 (copy 1)
  Model                  iMac (Retina 5K, 27-inch, 2019)
  Model Identifier       iMac19,1
  Valid                  Possibly

$ ./macid verify C02918902J9LNV9FB
Valid: C02918902J9LNV9FB
```

The rules are those of Hackintool's `MacSerial` wrapper:

- Only the legacy 11- and 12-character serials are decoded. The random 10-character serials of 2021 and later Macs are reported as *Unlikely*.
- A week is shown as its date range in UTC, with week 53 running to the end of the year.
- A board serial number is valid with 17 or 13 base-34 characters and a checksum that is a multiple of 34.
- Generation picks a random valid serial and MLB for the model, and a random SmUUID.

## What it reads

| Field | Registry entry | Key |
|---|---|---|
| Model Identifier | `IOPlatformExpertDevice` | `model` |
| Board ID | `IODeviceTree:/` | `board-id` (`target-type` on Apple Silicon) |
| FW Version | `IODeviceTree:/rom` | `version` (`firmware-version` of `IODeviceTree:/chosen` on Apple Silicon) |
| Serial Number | `IODeviceTree:/` | `IOPlatformSerialNumber` |
| Hardware UUID | `IODeviceTree:/` | `IOPlatformUUID` |
| System ID | `IODeviceTree:/efi/platform` | `system-id` |
| ROM | `IODeviceTree:/options` | `4D1EDE05-38C7-4A6A-9CC6-4BCCA8B38C14:ROM`, else SHA-256 of `IODeviceTree:/chosen` `unique-chip-id`, last 6 bytes (Apple Silicon), else the MAC address of `en0` (Intel) |
| Board Serial Number | `IODeviceTree:/options` | `4D1EDE05-38C7-4A6A-9CC6-4BCCA8B38C14:MLB`, else `IODeviceTree:/` `mlb-serial-number` (Apple Silicon) or `processor-memory-board-serial-number` (Intel) |
| iMessage Keys | `IOPower:/` | the five keys above |

## Building

Needs Xcode with the **Mac OS X 10.6 SDK** installed in `Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/`. The macserial sources are bundled in `MacSerial/`, so nothing else is required:

```
./build.sh
```

which runs, from this directory:

```
xcrun clang -arch i386 -arch x86_64 -mmacosx-version-min=10.6 \
  -isysroot "$(xcode-select -p)/Platforms/MacOSX.platform/Developer/SDKs/MacOSX10.6.sdk" \
  -O2 -Wall -IMacSerial -o macid macid.c MacSerial/UserPseudoRandom.c \
  -framework CoreFoundation -framework IOKit -framework CoreServices -Wl,-U,_arc4random_uniform
```

The result is a universal i386 + x86_64 binary with a 10.6 minimum version. Notes for anyone changing it:

- It is plain C with CoreFoundation, IOKit, CommonCrypto and `Gestalt`, deliberately no Objective-C or ARC: Xcode ships no ARC runtime old enough for 10.6, and Swift cannot target anything below 10.9.
- `macid.c` includes `MacSerial/macserial.c` directly to reach its static helpers, so `macserial.c` must not also be passed to the linker. `UserPseudoRandom.c` is compiled separately.
- `-Wl,-U,_arc4random_uniform` leaves that symbol to be resolved at run time. Mac OS X 10.6.8 does not have it, in which case macserial's own fallback runs.
- No binary slice is built for arm64; the 10.6 SDK has none. On Apple Silicon the x86_64 slice runs under Rosetta 2.

Tested on Mac OS X 10.6.8 (MacPro5,1, both slices) and macOS 26 (Apple Silicon, Rosetta 2).

## Credits

- Serial decoding and generation: [macserial](https://github.com/acidanthera/OpenCorePkg/tree/master/Utilities/macserial) by vit9696 and Matis Schotte (BSD-3-Clause), as vendored in `MacSerial/`.
- Identifier and iMessage key reads mirror `SystemReport.swift` and `MacSerial.swift` in [Hackintool](https://github.com/benbaker76/Hackintool); the key names come from the iMessageDebug project (ElNono / mdmwii / flux84 / sugarface / pokenguyen).
- What the iMessage keys encode: the [open-madrid iMessage protocol spec](https://github.com/fenleon/open-madrid/blob/main/docs/imessage-protocol-spec.md).
- Apple Silicon ROM derivation: [Mac-Hardware-Info](https://github.com/OpenBubbles/Mac-Hardware-Info) by OpenBubbles.

## License

Released under the [MIT License](LICENSE). The macserial sources in `MacSerial/` are BSD-3-Clause, see [MacSerial/LICENSE.txt](MacSerial/LICENSE.txt).
