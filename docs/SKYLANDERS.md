# Skylanders on MuffinEMU

[Back to the README](../README.md)

MuffinEMU emulates the Skylanders **Portal of Power** for the six Wii U Skylanders games. You don't need any physical toys. You place figure files (`.sky` dumps of figures you own) on a virtual portal from a touch menu, and the game reads them and writes its saves back to them as it would with a real portal.

MuffinEMU doesn't include figures, artwork, games, firmware or keys. Import your own dumps.

**Contents:** [Using it](#using-it) · [Trap Team](#trap-team-traps) · [Imaginators](#imaginators) · [Swap Force and SuperChargers](#swap-force-and-superchargers) · [Your data is safe](#your-data-is-safe) · [Game setup](#game-setup) · [Compatibility matrix](#compatibility-matrix) · [Physical portals](#physical-portals) · [Limitations](#limitations) · [For developers](#for-developers)

## Using it

1. Turn on **Settings › Emulated Devices › Skylanders Portal › Emulate Device**. Games look for the portal when they start, so do this before starting the game.
2. In a game, tap the portal button in the top bar (or go to Settings › Emulated Devices). Choose **Skylanders Library & Portal**.
3. Tap **+** to import `.sky` files. You can pick several at once. Each figure gets its own folder in `Documents/Emulated Devices/Skylanders Portal/`, which you can also see in the Files app.
4. Open a figure and tap **Place on Portal**. You can also swipe a figure in the list to place or remove it.
5. The **Portal of Power** section at the top shows what is on the portal and whether the game's changes were saved, for example "On portal · 3 changes saved".

To swap figures, remove one and place another. The game sees a real lift-off and placement. The portal has 16 positions, as the real hardware protocol does. The game decides how many figures it uses at once.

The library groups figures by game (Spyro's Adventure, Giants, Swap Force, Trap Team, SuperChargers, Imaginators) and by type (Senseis, Creation Crystals, Traps, Magic Items, Vehicles). You can search by name, element or figure ID.

## Trap Team traps

The **Trap Team Traps** screen lists your traps grouped by element. MuffinEMU knows a trap's element from its figure ID.

- A trap stores the villains you've captured inside its own file. Up to six villain slots are read. The first slot is the villain currently in the trap.
- Open a trap to see its villains, including which ones are evolved.
- When the game captures, swaps or releases a villain, the change is saved straight back to that trap's file. Each change is written atomically, see [Your data is safe](#your-data-is-safe).
- Traps are never treated as characters. They keep their own data layout, and MuffinEMU checks the trap-specific checksum that covers every villain slot.

## Imaginators

The **Imaginators** screen has three parts:

- **Signature Patch:** a switch for the community graphic pack *Skylanders Imaginators › Mods › Signature Patch* from [cemu_graphic_packs](https://github.com/cemu-project/cemu_graphic_packs). Imaginators accepts only figures that carry a factory signature, which only real, factory-made figures have. The patch makes the game skip that check. It applies to game versions 1.0.0 and 1.1.0 and to the demo, and it identifies each version by its code hash. Download the community packs first, in Settings › Graphic Packs. The patch doesn't change real dumps, which work with it on or off. A change takes effect the next time Imaginators starts.
- **Creation Crystals:** every crystal is a separate file with its own backups. **New Creation Crystal** always makes a new file with a new random serial in a new folder, so it can never replace another crystal or the Imaginator stored in it. Name each crystal so you can tell them apart.
- **Senseis** load like any other figure.

To make an Imaginator:

1. Turn on the Signature Patch. You can skip this only if you use a dump of a real crystal.
2. Create a crystal, or pick one, and place it on the portal.
3. Start Imaginators, or go back to it. The game starts its normal character creation for an empty crystal.
4. Make your Imaginator and save in-game. The game writes the character to that crystal's file. The portal section shows the changes being saved.
5. Remove the crystal and place it again. Your Imaginator should still be there.

> **Not yet verified.** Steps 1 to 5 have not been tested on an iPhone with the real game. See the [compatibility matrix](#compatibility-matrix). The Cemu wiki says crystals created by an emulator work only with the Signature Patch. MuffinEMU doesn't create or fake factory signatures.

Creation Crystals use figure IDs 680 to 699. IDs 680 to 689 are the ten elements in the same order as Trap Team traps: 680 Magic, 681 Water, 682 Air, 683 Undead, 684 Tech, 685 Fire, 686 Earth, 687 Life, 688 Dark, 689 Light. This was verified against real crystal dumps and portalsync's data, and the library shows each crystal's element.

## Swap Force and SuperChargers

- **Swap Force:** each half (top or bottom) is a separate figure with its own file and progress. Open a half to see its matching half and to place it together with any half of the other kind. Any top works with any bottom. Turn on *Portal Stability Fix* (see [Game setup](#game-setup)). Swap Force reads the portal in a way Cemu can't emulate exactly, and the community fix resolves problems on its scanning screen.
- **SuperChargers:** vehicles (IDs 3220 to 3299) are figures of their own and keep their mods and progress in their own file. Place a vehicle alongside a SuperCharger as you would on a real portal.
- **Spyro's Adventure and Giants:** characters, Giants, LightCore figures, magic items and adventure packs all use the standard figure layout.

## Your data is safe

Traps and Creation Crystals hold progress you can't recreate, so MuffinEMU treats every write as risky:

- **Backup before play.** Each time a figure is placed, it is first copied to `Backups/` in its own folder, unless it hasn't changed since the last backup. The first backup ever is kept forever as `<name> - original.sky`. The last 10 timestamped backups are also kept. If the backup can't be made, for example because storage is full, the figure is **not** loaded.
- **Atomic saves.** The core used to rewrite the figure file in place every time the game wrote 16 bytes. Now each write goes to a temporary file that then replaces the figure in one step. A crash, force-quit or iOS termination leaves either the old figure or the new one, never a mix.
- **Recovery.** If a save was interrupted, the next placement finishes it, but only if the pending copy is complete and belongs to the same figure. Otherwise the pending copy is discarded and the last good figure is kept.
- **Validation before loading.** Files smaller than 1024 bytes, and empty files, are refused. MuffinEMU checks the header checksum and each save copy's checksums: type 1 and type 2, plus type 3, which for traps covers the villain slots. Problems are shown on the figure's page. A figure with a checksum problem is still loaded, because the game keeps two save copies and falls back to the good one.
- **Clear save status.** The portal section counts the game's writes that reached storage. If one fails, it says so.
- **Restore.** Open a figure, then go to Backups & Restore and pick a backup to restore. The current contents are backed up first. Restoring is refused while the figure is on the portal.
- **Import never overwrites.** Imports are matched by content, not by file name. A different file with the same name gets its own folder.

## Game setup

Open **Skylanders Library & Portal › Game Setup** to see the six games, their Wii U title IDs, and the switch for each portal-related graphic pack.

| Game | Title IDs (from cemu_graphic_packs; region not stated there) | Portal-related pack |
|---|---|---|
| Spyro's Adventure | 0005000010142D00 | none |
| Giants | 000500001010D700, 0005000010116000 | none |
| Swap Force | 0005000010139200, 0005000010140400 | **Portal Stability Fix** (Workarounds, on by default in Cemu) |
| Trap Team | 000500001017C600, 0005000010181F00 | none |
| SuperChargers | 00050000101BFC00, 00050000101B8500 | none |
| Imaginators | 00050000101F4D00, 00050000101FB100, 0005000010205E00 | **Signature Patch** (Mods; only for crystals or figures made in MuffinEMU) |

Swap Force also has an optional *Allow Portals From Other Skylanders Games* pack, which only matters for physical portals.

## Compatibility matrix

Status levels, from strongest to weakest:

- **Automated:** covered by `tests/skylanders` (synthetic fixtures, runs in CI before every IPA build).
- **Core:** uses Cemu's emulated portal (`nsyshid::SkylanderUSB`), the same protocol code desktop Cemu ships. Not modified apart from how saves are written.
- **Built, untested:** implemented in MuffinEMU but not yet run on an iPhone with the game.
- **Not tested:** nobody has checked it on a device yet.

No row is marked *working on iPhone*, because this work was done without an iPhone or a Mac. The table needs real-device results before anything says "works".

### Format and data layer

| Item | Status |
|---|---|
| CRC16 header checksum, MD5 key derivation, AES-128 (FIPS-197 vectors) | Automated |
| Decrypt/encrypt round trip, untouched header and sector trailers | Automated |
| Save copy selection, including counter wrap at 255 | Automated |
| Checksums type 1, 2 and 3 for characters; type 3 for traps (all villain slots) | Automated. **Verified on real dumps:** types 1 and 2 valid on 119/119 saved figures, trap type 3 on 52/52 traps ([details](TOYS_TO_LIFE.md#verified-against-real-figures)) |
| Trap villain decoding (count, six slots, evolved, hat, trinket) | Automated. **Verified on real traps:** decoded villains match the villain each trap is named after |
| Creation Crystal element (680 Magic … 689 Light) | **Verified** against real crystals sorted by element, and portalsync |
| Classification of all 481 figures in the core's table (no unknowns, 59 traps, 31 Senseis) | Automated |
| Atomic write, backup and prune, original kept, interrupted-write recovery (3 cases) | Automated |
| Blank figure creation matches Cemu's layout | Automated |
| Swift UI and bridge compile | **Not verified here.** No Xcode on the machine used. CI compiles them. |

### Per game (the 16 progressive checks)

| # | Check | Spyro's Adv. | Giants | Swap Force | Trap Team | SuperChargers | Imaginators |
|---|---|---|---|---|---|---|---|
| 1 | App launches | Not tested | Not tested | Not tested | Not tested | Not tested | Not tested |
| 2 | Emulator initializes | Not tested | Not tested | Not tested | Not tested | Not tested | Not tested |
| 3 | Game launches | Not tested | Not tested | Not tested | Not tested | Not tested | Not tested |
| 4 | Portal initializes | Core | Core | Core, needs Stability Fix | Core | Core | Core |
| 5 | Standard figure loads | Core | Core | Core | Core | Core | Core |
| 6 | Figure disappears when removed | Core | Core | Core | Core | Core | Core |
| 7 | Figure changes saved | Built, untested (atomic) | Built, untested | Built, untested | Built, untested | Built, untested | Built, untested |
| 8 | Portal works after game restart | Not tested | Not tested | Not tested | Not tested | Not tested | Not tested |
| 9 | Trap loads and keeps villain | – | – | – | Built, untested | – | – |
| 10 | Swap Force combinations | – | – | Built, untested | – | – | – |
| 11 | Vehicles recognized | – | – | – | – | Core / Built, untested | – |
| 12 | Senseis load | – | – | – | – | – | Core |
| 13 | Creation Crystal loads | – | – | – | – | – | Built, untested |
| 14 | In-game character creation | – | – | – | – | – | Not tested (needs Signature Patch) |
| 15 | Custom character saves | – | – | – | – | – | Built, untested |
| 16 | Crystal removed and reloaded intact | – | – | – | – | – | Not tested |

To record a result, play the game on an iPhone, run the check, and replace the cell with *Works*, *Partly works* (with what fails), or *Doesn't work*, plus the MuffinEMU build, iOS version and game version.

## Physical portals

The goal of using a real USB Portal of Power alongside virtual figures was investigated. It is **not possible on an iPhone with public APIs**:

- The Wii U and PS3 portal is a USB HID device (vendor 1430, product 0150). iOS gives apps no API to talk to arbitrary USB or HID devices. IOKit and IOUSBHost are private on iOS. DriverKit USB drivers run only on iPads with M-series chips, not on iPhones. The External Accessory framework works only with MFi-certified accessories that declare their protocol. A Lightning camera adapter lets the iPhone 12 use class-compliant storage, audio, MIDI and keyboards. It doesn't let an app open a portal.
- The desktop hybrid portal (rhsts/cemu-hybrid-skylander-portal, archived, untested on hardware according to its own notes) uses libusb and WinUSB, so it can't be ported to iOS.
- **Possible future route:** the tablet editions of Trap Team and SuperChargers shipped Bluetooth portals, and Bluetooth LE is available to apps through CoreBluetooth. Its protocol hasn't been researched or verified here. It would need a portal to test with.

Physical portals therefore don't block, and aren't part of, virtual portal support.

## Limitations

- **Nothing here has been run on an iPhone yet.** No IPA was built on the development machine (Windows, no Xcode). An IPA has to come from the CI workflow. See [For developers](#for-developers).
- The trap villain layout, save copy checksums and crystal identification are implemented from community documentation (portalsync's FIGURE_FORMAT.md) and checked against synthetic fixtures, not real dumps. Figures are never rewritten by MuffinEMU's checks. They are read-only diagnostics, so a mistake there can't damage a figure.
- Creation Crystal element and creation data aren't decoded. The format source marks them as unverified.
- Villain names are known for IDs 1 to 46. Others show as "Villain #n".
- Figures whose exact variant isn't in the core's name table show their base name, for example a later re-release shows the original figure's name.
- The Signature Patch covers the Imaginators versions listed in the pack (1.0.0, 1.1.0, demo). A crystal made in MuffinEMU is **not** claimed to work until it has been tested in-game.
- Portal audio (the Trap Team speaker) plays through the core's existing portal audio path. Its quality on iOS is untested.
- Physical USB portals aren't supported. See [Physical portals](#physical-portals).

## For developers

- Format code: `src/Cafe/OS/libs/nsyshid/SkylanderFigure.{h,cpp}`. Plain C++ with the bundled public-domain MD5 and a small FIPS-197 AES, no Cemu headers.
- Portal changes: `Skylander.{h,cpp}`. `LoadSkylander` takes an optional path that turns on atomic saves. `GetSlotInfo` reports save counters. `GetLedColors` reports the LED colours.
- Bridge: `src/ios/Bridge/Core/IOSEmulatedDevices.cpp` and `cemu_bridge_skylander_*` in `CemuBridge.h`.
- App: `src/ios/App/SkylandersModel.swift` and `SkylandersLibraryView.swift`.
- Tests: `tests/skylanders/run_tests.sh` (clang or gcc) or `run_tests.ps1` (MSVC). Both pass. The iOS workflow runs them before building.
- To build an IPA without publishing anything, run *Build MuffinEMU (iOS)* by hand on a branch other than `main` with **channel = artifacts-only**. The unsigned IPA (SideStore, AltStore, LiveContainer) and the ad-hoc signed IPA (TrollStore) are attached to the run as artifacts.

Credits: the format facts come from the community documentation in [portalsync](https://github.com/rhsts/portalsync) (GPL-2.0; facts reimplemented, no code copied). The figure table and portal emulation come from Cemu. The Signature Patch and Portal Stability Fix are from [cemu_graphic_packs](https://github.com/cemu-project/cemu_graphic_packs).
