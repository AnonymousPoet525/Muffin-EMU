#pragma once

// Skylanders figure catalog and the game-aware browsing rules built on it.
//
// One entry per physical figure, identified by (figure ID, variant ID) - never by name -
// so series, reposes, LightCore, Legendary and special editions are all separate entries.
// Data: SkylanderCatalogData.inc (generated, see tools/toys-to-life).
//
// Compatibility rules (see docs/SKYLANDERS.md "Figure catalog"):
//  - Characters (incl. Giants, Swap Force halves, Trap Masters, Minis, SuperChargers) are
//    offered in the game the figure was released with and every later game - never earlier.
//    A later re-release of an older character (Series 2/3, Eon's Elite) is grouped under
//    the game it was released with and only offered from that game on.
//  - Traps: Trap Team. Vehicles and racing trophies: SuperChargers. Senseis and Creation
//    Crystals: Imaginators. Magic items and adventure packs: their own game only. These are
//    deliberately conservative; no source we could read lists their cross-game support.
//  - `showAll` lifts every rule, so nothing in the catalog is ever unreachable.

#include "SkylanderFigure.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nsyshid::skycatalog
{
	using skyfigure::Element;
	using skyfigure::Game;
	using skyfigure::Kind;

	enum Flags : uint8_t
	{
		kGiant = 1,
		kTrapMaster = 2,
	};

	struct Entry
	{
		uint16_t id;
		uint16_t variant;
		uint8_t releaseGame; // raw data; use ReleaseGame()
		uint8_t element;     // raw data; use ElementOf()
		uint8_t kind;        // raw data; use KindOf()
		uint8_t flags;
		const char* name;
	};

	const std::vector<Entry>& All();
	const Entry* Find(uint16_t id, uint16_t variant);

	Game ReleaseGame(const Entry& e); // the game this physical figure was released with
	Game FirstGame(uint16_t id);      // the first game any figure with this ID was released with
	Element ElementOf(const Entry& e);
	Kind KindOf(const Entry& e);
	bool IsElemental(Kind k); // browsed by element (characters); everything else is a special category

	// 1 for an original release, N for "Series N" reposes; 0 for things without series.
	int SeriesNumber(const Entry& e);
	// "Series 2", "LightCore", "In-game variant", "Special edition" ... joined with " · ".
	std::string Edition(const Entry& e);

	bool IsCompatible(const Entry& e, Game running, bool showAll = false);
	int Generation(Game g); // 1 (Spyro's Adventure) .. 6 (Imaginators), 0 unknown

	struct Group
	{
		Game game; // release game of every entry in the group
		std::vector<const Entry*> entries;
	};

	// Groups ordered running game first, then older games newest to oldest (then, only with
	// showAll, newer games). Entries inside a group sorted by name, then variant.
	std::vector<Group> BrowseElement(Game running, Element element, bool showAll = false);
	std::vector<Group> BrowseKind(Game running, Kind kind, bool showAll = false);

	std::vector<Element> ElementsFor(Game running, bool showAll = false);
	std::vector<Kind> SpecialKindsFor(Game running, bool showAll = false);

	// Title ID (any region/update form) -> game, Unknown if it is not a Skylanders game.
	Game GameForTitleId(uint64_t titleId);
} // namespace nsyshid::skycatalog
