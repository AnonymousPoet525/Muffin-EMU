# Toys-to-life: Skylanders and Disney Infinity

[Back to the README](../README.md) · [Skylanders portal, traps, Imaginators](SKYLANDERS.md)

MuffinEMU emulates two toy bases: the Skylanders **Portal of Power** (six games) and the **Disney Infinity Base** (1.0, 2.0, 3.0). Both use Cemu's own base emulation, which talks to the game over its real USB protocol. The menus described here only decide *which file* to put on that emulated base. MuffinEMU doesn't include figures. Import dumps of figures you own.

**Contents:** [In-game menu](#in-game-menu) · [Skylanders figure menu](#skylanders-figure-menu) · [Disney Infinity menu](#disney-infinity-menu) · [Importing](#importing) · [Your data](#your-data) · [Where the catalog comes from](#where-the-catalog-comes-from) · [Verified against real figures](#verified-against-real-figures) · [Test matrix](#test-matrix) · [Limitations](#limitations)

## In-game menu

1. Turn on *Emulate Device* for the Skylanders Portal and/or the Disney Infinity Base (Settings › Emulated Devices) **before** starting the game.
2. Start the game. Tap the emulated-devices button in the top bar.
3. The **Toys-to-Life** section at the top knows which game is running:
   - Skylanders: by Wii U title ID (all six games, every listed region and update).
   - Disney Infinity: by the game's title, because no source we could read lists its Wii U title IDs.
4. Tap **Choose Figures** to open that game's menu. **Browse Another Game's Figures** opens any of the nine.

Placing, removing and swapping figures all happen while the game runs. The game sees a real lift-off and placement, as with a physical base.

## Skylanders figure menu

- **Elements:** Air, Dark, Earth, Fire, Life, Light, Magic, Tech, Undead, Water. Only elements with figures the running game accepts are shown, so Light and Dark appear from Trap Team on.
- Choosing an element lists its figures **grouped by the game each figure was released with**, starting with the running game and then going back in time. With Swap Force running, Fire shows *Swap Force*, then *Giants*, then *Spyro's Adventure*. With Imaginators running, the groups run Imaginators › SuperChargers › Trap Team › Swap Force › Giants › Spyro's Adventure.
- **Every physical figure is its own entry**, identified by figure ID **and** variant ID, never by name. Eruptor has seven entries: original, LightCore, Series 2, White Flocked, Lava Barf (Series 3), Volcanic Lava Barf and Eon's Elite. Each entry shows its series or edition, element, IDs, and whether you have imported it, whether it has progress, and whether it has been backed up.
- **Special** lists the figures that aren't characters: Senseis, Creation Crystals, Traps, Vehicles, Magic Items, Adventure Packs and Racing Trophies, each only in the games that use them.
- Tap a figure to place it, swap it with a figure on the portal, or remove it. If you own several copies of the same figure, each copy is listed with its own progress. If you don't have it yet, you can import a dump of it or create a new blank figure.
- Sections can be collapsed. MuffinEMU remembers the collapsed sections, the last category you opened in each game, and the *Show all figures* setting.

### What "accepts" means here

| Figure type | Offered in |
|---|---|
| Characters, Giants, Swap Force halves, Trap Masters, Minis, SuperChargers | The game the figure was released with, and every later game |
| Later releases of older characters (Series 2/3, Eon's Elite…) | From the game they were released with. For example, Eruptor (S2) is offered from Giants on |
| Traps | Trap Team |
| Vehicles, racing trophies | SuperChargers |
| Senseis, Creation Crystals | Imaginators |
| Magic items, adventure packs | Their own game only |

The rows for magic items, adventure packs and later releases are **deliberately conservative**. No source we could read (the community wikis were unreachable) says which of them older or newer games accept. Turn on **Show all figures** to list everything. Figures outside the rules are then shown after the compatible ones and marked as such.

## Disney Infinity menu

- **Characters** go on the Player One or Player Two pad. Your current version comes first, then the older versions it accepts. Characters are grouped by brand (Disney, Pixar, Marvel, Star Wars) and franchise.
- **Play Sets** go on the hexagon pad.
- **Power Discs (round)** (abilities, costumes, team-ups) go under a player's character, in the two ability positions.
- **Power Discs (hexagonal)** (toys, vehicles, mounts, terrain, skydomes, gliders, aircraft) go on the hexagon pad (three positions).
- Each piece can only be placed where the base accepts it. Placing a Power Disc in a character position is refused with a message saying where it goes. The same check now applies on the original slot screen too.
- Play sets and power discs are listed under their own version only. Characters are listed from their version onward. *Show all figures* lifts both rules.

## Importing

Use **Import Figures or Folders…** in the Toys-to-Life section, or **+** in the Skylanders library:

- Pick several files, or whole folders, which are searched including subfolders.
- Files are recognised by **size and content, not extension**. 1024-byte MIFARE dumps (`.sky`, `.dump`, `.bin`…) go to the Skylanders library after their header checksum is checked. 320-byte dumps go to the Disney Infinity library after their identity block decrypts with a valid checksum. Anything else is skipped and counted. A Disney Infinity file is never passed to the Skylanders parser, or the other way round.
- Each figure gets its own folder. A file identical to one you already have is not imported twice. A *different* figure with the same file name or the same figure ID is kept as a separate figure, because two copies of one toy are two figures with their own progress.
- Your originals are only copied, never moved or changed.

## Your data

Both systems use the same protection. See [SKYLANDERS.md › Your data is safe](SKYLANDERS.md#your-data-is-safe):

- A backup is made before a figure is placed, and the figure isn't loaded if the backup fails.
- Every write the game makes is saved atomically (temporary file, then rename).
- Interrupted saves are recovered only if the pending copy is complete and belongs to the same figure.
- Backups can be restored, and restoring is refused while the figure is in use.
- The base or portal section shows how many changes the game has saved, and any save failure.

For Disney Infinity this is new. Cemu's base used to rewrite the figure file in place.

## Where the catalog comes from

Only factual metadata is used (IDs, names, element, release game, type), never figure data:

- **Skylanders (640 figures):** Cemu's figure table (in this repository), merged with Dolphin's figure table (element, game, type) and portalsync's `figure_names.json` / `figure_details.json` (Imaginators entries, names). Entries are merged by (figure ID, variant ID). The Cemu and portalsync tables often list later figures with variant `0x0000`, while the real figure carries its release-year bits. Pop Fizz is `108/0x1000` and King Pen `601/0x5000`. Those `0x0000` entries are dropped so one physical figure never appears twice. This was checked against 1,128 real dumps: no real figure with an ID of 100 or more uses variant `0x0000`.
- **Disney Infinity (322 figures):** Cemu's Infinity table (number, version, name). Brand and franchise for characters, and type for power discs: `tools/toys-to-life/infinity-groups.csv`.
- Regenerate with `tools/toys-to-life/Generate-ToysCatalogs.ps1`.
- Senseis have no element in any source, so they are their own category. Dolphin and portalsync disagree on one element (Astroblast). Dolphin's *Light* is used.

## Verified against real figures

A user-supplied collection was audited read-only with the emulator's own code (`tests/skylanders/SkylanderDumpAudit.cpp`, `tests/infinity/InfinityDumpAudit.cpp`). No dump is included in this repository.

| Check | Result |
|---|---|
| Skylanders header checksum | 1,128 / 1,128 valid |
| Save checksums type 1 and 2 (proves decryption and the save-area layout) | 119 / 119 figures with saves valid |
| Trap type 3 checksum (every villain slot) | 52 / 52 traps valid |
| Trap villain decoding | Each pre-loaded villain trap decodes to the villain in its name, for example *Bad Juju → Bad Juju; Dreamcatcher; Krankenstein* |
| Creation Crystal element by ID (680 Magic … 689 Light) | Matches all ten element folders, and agrees with portalsync |
| Imaginators magic items identified as Imaginators | 225 / 225 |
| Catalog covers the collection's figures | 830 / 1,128 dumps (the rest are mostly Imaginators chests, prototypes and crystal shapes. They still import and show as *not in catalog*) |
| Disney Infinity identity block (SHA-1 key, AES, CRC32) | 322 / 322 valid |
| Infinity piece type (character, play set, round or hexagonal disc) | Matches the collection's folders for every file |
| Infinity version in Cemu's table | Matches the collection for all 319 distinct figures |

## Test matrix

Automated (in CI before every IPA build): `tests/skylanders` (103 checks) and `tests/toys` (2,314 checks). They cover Swap Force ordering, inclusion of Giants and Spyro's Adventure, exclusion of newer figures, Trap Team and Imaginators ordering, separate duplicates and series, unique variants, all ten elements, separate special categories, separate Infinity versions, Infinity compatibility filtering, discs and play sets never treated as characters, and one figure's saves never touching another's.

In-game, per game. Nothing below has been run on an iPhone yet:

| Game | Menu detects game | Element/category browse | Figure placed, game sees it | Remove/swap mid-game | Changes saved to the right file |
|---|---|---|---|---|---|
| Skylanders: Spyro's Adventure | Built (title ID), untested | Automated | Not tested | Not tested | Built, untested |
| Skylanders Giants | Built, untested | Automated | Not tested | Not tested | Built, untested |
| Skylanders Swap Force | Built, untested | Automated | Not tested (needs Portal Stability Fix) | Not tested | Built, untested |
| Skylanders Trap Team | Built, untested | Automated | Not tested | Not tested | Built, untested |
| Skylanders SuperChargers | Built, untested | Automated | Not tested | Not tested | Built, untested |
| Skylanders Imaginators | Built, untested | Automated | Not tested | Not tested | Built, untested |
| Disney Infinity 1.0 | Built (title name), untested | Automated | Not tested | Not tested | Built, untested |
| Disney Infinity 2.0 | Built (title name), untested | Automated | Not tested | Not tested | Built, untested |
| Disney Infinity 3.0 | Built (title name), untested | Automated | Not tested | Not tested | Built, untested |

The Cemu wiki reports Disney Infinity 1.0 and 2.0 as *Playable* and 3.0 as *Loads* (an "ErrEula" error after pressing + or A) on desktop Cemu. MuffinEMU uses the same core, so expect the same from 3.0 until that is fixed.

## Limitations

- **No in-game testing yet.** All of this was built on a Windows machine without a Mac or an iPhone. The Swift and Objective-C++ code is compiled only by CI, and a full catalog is not proof that a figure works in a game.
- Compatibility rules for items, adventure packs, later re-releases, play sets and power discs are conservative because no readable source documents them. *Show all figures* is the workaround.
- Disney Infinity games are recognised by title, not title ID.
- Senseis have no element. Imaginators chests, crystal shapes and prototypes are not in the catalog. They work when imported, but show as *not in catalog*.
- The catalog has no artwork or thumbnails. Artwork is copyrighted, and nothing is bundled.
