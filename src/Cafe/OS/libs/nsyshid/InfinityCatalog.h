#pragma once

// Disney Infinity figure catalog and version-aware browsing. Separate from the Skylanders
// catalog in every respect. Data: InfinityCatalogData.inc (generated, see tools/toys-to-life).
//
// Compatibility rules (docs/SKYLANDERS.md "Disney Infinity"):
//  - Characters work in their own version and every later one, never earlier.
//  - Play set pieces and power discs are listed under their own version only. That is
//    conservative: no source we could read states their cross-version support.
//  - `showAll` lifts the rules.

#include "InfinityFigure.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nsyshid::infcatalog
{
	using inffigure::Kind;

	struct Entry
	{
		uint32_t number;
		uint8_t version; // 1, 2 or 3
		const char* name;
		const char* group; // franchise (characters), "Play Sets", or disc type
		const char* brand; // Disney / Pixar / Marvel / Star Wars (characters and play sets)
	};

	const std::vector<Entry>& All();
	const Entry* Find(uint32_t number);
	Kind KindOf(const Entry& e);
	bool IsCompatible(const Entry& e, int runningVersion, bool showAll = false);

	struct Group
	{
		int version;
		std::vector<const Entry*> entries; // sorted by brand, group, name
	};

	// Running version first, then older versions newest to oldest (then newer, showAll only).
	std::vector<Group> Browse(int runningVersion, Kind kind, bool showAll = false);

	// 1, 2 or 3 from the running game's title, 0 if it is not Disney Infinity. Title IDs for
	// these games aren't documented anywhere we could read, so the name is used.
	int VersionForTitle(const std::string& title);
} // namespace nsyshid::infcatalog
