// Tests for the Skylanders and Disney Infinity catalogs, game-aware browsing, and the
// Disney Infinity figure format. Synthetic fixtures only.
//
// Usage: CatalogTests <scratch dir>

#include "Cafe/OS/libs/nsyshid/InfinityCatalog.h"
#include "Cafe/OS/libs/nsyshid/SkylanderCatalog.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

namespace fs = std::filesystem;
using namespace nsyshid;
using skyfigure::Element;
using skyfigure::Game;
using skyfigure::Kind;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                    \
	do                                                                                 \
	{                                                                                  \
		g_checks++;                                                                    \
		if (!(cond))                                                                   \
		{                                                                              \
			g_failures++;                                                              \
			std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
		}                                                                              \
	} while (0)

static std::vector<Game> GroupGames(const std::vector<skycatalog::Group>& groups)
{
	std::vector<Game> out;
	for (const auto& g : groups)
		out.push_back(g.game);
	return out;
}

static bool AnyNewerThan(const std::vector<skycatalog::Group>& groups, Game running)
{
	for (const auto& g : groups)
		for (const auto* e : g.entries)
			if (skycatalog::Generation(skycatalog::FirstGame(e->id)) > skycatalog::Generation(running))
				return true;
	return false;
}

static void TestSkylandersOrdering()
{
	std::printf("skylanders: generation ordering\n");
	// Swap Force, Fire: Swap Force first, then Giants, then Spyro's Adventure; nothing newer.
	auto fire = skycatalog::BrowseElement(Game::SwapForce, Element::Fire);
	auto games = GroupGames(fire);
	CHECK(games.size() == 3);
	if (games.size() == 3)
		CHECK(games[0] == Game::SwapForce && games[1] == Game::Giants && games[2] == Game::SpyrosAdventure);
	CHECK(!AnyNewerThan(fire, Game::SwapForce));
	bool hasEruptor = false;
	for (const auto& g : fire)
		for (const auto* e : g.entries)
			hasEruptor = hasEruptor || std::string(e->name) == "Eruptor";
	CHECK(hasEruptor);

	// Every Swap Force element list includes Giants and Spyro's Adventure figures and no
	// Trap Team or later figures.
	for (Element el : skycatalog::ElementsFor(Game::SwapForce))
	{
		auto groups = skycatalog::BrowseElement(Game::SwapForce, el);
		CHECK(!AnyNewerThan(groups, Game::SwapForce));
	}
	// Light and Dark arrive with Trap Team.
	auto sfElements = skycatalog::ElementsFor(Game::SwapForce);
	CHECK(std::find(sfElements.begin(), sfElements.end(), Element::Light) == sfElements.end());
	CHECK(sfElements.size() == 8);

	// Trap Team: four generations, newest first.
	games = GroupGames(skycatalog::BrowseElement(Game::TrapTeam, Element::Water));
	CHECK(games.size() == 4);
	if (games.size() == 4)
		CHECK(games[0] == Game::TrapTeam && games[1] == Game::SwapForce && games[2] == Game::Giants &&
			  games[3] == Game::SpyrosAdventure);

	// Imaginators: every earlier generation is present across the elemental lists, all
	// newest-to-oldest, and Senseis/Crystals sit in their own categories.
	std::set<Game> seen;
	for (Element el : skycatalog::ElementsFor(Game::Imaginators))
	{
		auto groups = skycatalog::BrowseElement(Game::Imaginators, el);
		for (size_t i = 1; i < groups.size(); i++)
			CHECK(skycatalog::Generation(groups[i - 1].game) > skycatalog::Generation(groups[i].game));
		for (const auto& g : groups)
			seen.insert(g.game);
	}
	CHECK(seen.count(Game::SuperChargers) && seen.count(Game::TrapTeam) && seen.count(Game::SwapForce) &&
		  seen.count(Game::Giants) && seen.count(Game::SpyrosAdventure));
	auto special = skycatalog::SpecialKindsFor(Game::Imaginators);
	CHECK(std::find(special.begin(), special.end(), Kind::Sensei) != special.end());
	CHECK(std::find(special.begin(), special.end(), Kind::CreationCrystal) != special.end());
	CHECK(std::find(special.begin(), special.end(), Kind::Trap) == special.end());
	auto senseis = skycatalog::BrowseKind(Game::Imaginators, Kind::Sensei);
	CHECK(senseis.size() == 1 && senseis[0].game == Game::Imaginators && senseis[0].entries.size() >= 31);

	// Spyro's Adventure never shows a later-generation character.
	for (Element el : skycatalog::ElementsFor(Game::SpyrosAdventure))
		CHECK(!AnyNewerThan(skycatalog::BrowseElement(Game::SpyrosAdventure, el), Game::SpyrosAdventure));

	// All ten elements are available from Trap Team on.
	CHECK(skycatalog::ElementsFor(Game::TrapTeam).size() == 10);
	CHECK(skycatalog::ElementsFor(Game::Imaginators).size() == 10);

	// showAll makes newer figures reachable, after the compatible ones.
	auto all = skycatalog::BrowseElement(Game::SwapForce, Element::Fire, true);
	CHECK(all.size() > 3 && all[0].game == Game::SwapForce && AnyNewerThan(all, Game::SwapForce));
}

static void TestSkylandersSpecial()
{
	std::printf("skylanders: special categories\n");
	// Traps are only offered in Trap Team and never as elemental characters.
	CHECK(skycatalog::BrowseKind(Game::TrapTeam, Kind::Trap).size() == 1);
	CHECK(skycatalog::BrowseKind(Game::SuperChargers, Kind::Trap).empty());
	for (Element el : skycatalog::ElementsFor(Game::TrapTeam))
		for (const auto& g : skycatalog::BrowseElement(Game::TrapTeam, el))
			for (const auto* e : g.entries)
				CHECK(skycatalog::KindOf(*e) != Kind::Trap && skycatalog::KindOf(*e) != Kind::MagicItem &&
					  skycatalog::KindOf(*e) != Kind::Vehicle);
	// Vehicles only in SuperChargers.
	auto vehicles = skycatalog::BrowseKind(Game::SuperChargers, Kind::Vehicle);
	CHECK(vehicles.size() == 1 && vehicles[0].entries.size() >= 20);
	CHECK(skycatalog::BrowseKind(Game::Imaginators, Kind::Vehicle).empty());
	// Crystals only in Imaginators, with known elements.
	auto crystals = skycatalog::BrowseKind(Game::Imaginators, Kind::CreationCrystal);
	CHECK(crystals.size() == 1);
	for (const auto& g : crystals)
		for (const auto* e : g.entries)
			CHECK(skycatalog::ElementOf(*e) != Element::Unknown);
	CHECK(skycatalog::BrowseKind(Game::TrapTeam, Kind::CreationCrystal).empty());
	// Swap Force halves are elemental and kept apart.
	const auto* top = skycatalog::Find(2000, 0x2000);
	const auto* bottom = skycatalog::Find(1000, 0x2000);
	CHECK(top && bottom && skycatalog::KindOf(*top) == Kind::SwapForceTop && skycatalog::KindOf(*bottom) == Kind::SwapForceBottom);
	CHECK(top && bottom && !skycatalog::IsCompatible(*top, Game::Giants) && skycatalog::IsCompatible(*top, Game::SwapForce));
}

static void TestSkylandersDuplicates()
{
	std::printf("skylanders: duplicates and series\n");
	std::set<uint32_t> keys;
	for (const auto& e : skycatalog::All())
		CHECK(keys.insert(uint32_t(e.id) << 16 | e.variant).second); // every (id, variant) once
	CHECK(skycatalog::All().size() >= 600);

	int eruptors = 0;
	std::set<uint16_t> variants;
	for (const auto& e : skycatalog::All())
		if (e.id == 9)
		{
			eruptors++;
			variants.insert(e.variant);
		}
	CHECK(eruptors >= 7 && variants.size() == size_t(eruptors));

	const auto* s1 = skycatalog::Find(9, 0x0000);
	const auto* s2 = skycatalog::Find(9, 0x1801);
	const auto* s3 = skycatalog::Find(9, 0x2805);
	const auto* lc = skycatalog::Find(9, 0x1206);
	CHECK(s1 && s2 && s3 && lc);
	if (s1 && s2 && s3 && lc)
	{
		CHECK(skycatalog::SeriesNumber(*s1) == 1);
		CHECK(skycatalog::SeriesNumber(*s2) == 2);
		CHECK(skycatalog::SeriesNumber(*s3) == 3);
		CHECK(skycatalog::Edition(*lc).find("LightCore") != std::string::npos);
		CHECK(skycatalog::ReleaseGame(*s2) == Game::Giants && skycatalog::ReleaseGame(*s3) == Game::SwapForce);
		// A Series 2 figure (released with Giants) is offered from Giants on; in Spyro's
		// Adventure only with showAll.
		CHECK(!skycatalog::IsCompatible(*s2, Game::SpyrosAdventure));
		CHECK(skycatalog::IsCompatible(*s2, Game::SpyrosAdventure, true));
		CHECK(skycatalog::IsCompatible(*s2, Game::Giants) && skycatalog::IsCompatible(*s2, Game::Imaginators));
	}

	// Same name, different figures: both kept.
	int popFizz = 0;
	for (const auto& e : skycatalog::All())
		popFizz += std::string(e.name) == "Pop Fizz";
	CHECK(popFizz == 1); // the phantom 108/0x0000 must not duplicate the real 108/0x1000
	CHECK(skycatalog::Find(108, 0x0000) == nullptr && skycatalog::Find(108, 0x1000) != nullptr);

	// Title IDs.
	CHECK(skycatalog::GameForTitleId(0x0005000010139200ull) == Game::SwapForce);
	CHECK(skycatalog::GameForTitleId(0x0005000E101F4D00ull) == Game::Imaginators); // update form
	CHECK(skycatalog::GameForTitleId(0x0005000010101A00ull) == Game::Unknown);
}

static void TestInfinityCatalog()
{
	std::printf("disney infinity: catalog\n");
	int perVersion[4] = {};
	std::set<uint32_t> numbers;
	for (const auto& e : infcatalog::All())
	{
		CHECK(e.version >= 1 && e.version <= 3);
		perVersion[e.version]++;
		CHECK(numbers.insert(e.number).second);
		CHECK(infcatalog::KindOf(e) != inffigure::Kind::Unknown);
	}
	CHECK(perVersion[1] > 50 && perVersion[2] > 50 && perVersion[3] > 50);

	// Version filtering: 3.0 characters are not offered in 2.0; 1.0 characters are in 3.0.
	auto chars2 = infcatalog::Browse(2, inffigure::Kind::Character);
	CHECK(!chars2.empty() && chars2[0].version == 2);
	for (const auto& g : chars2)
		CHECK(g.version <= 2);
	auto chars3 = infcatalog::Browse(3, inffigure::Kind::Character);
	CHECK(chars3.size() == 3 && chars3[0].version == 3 && chars3[1].version == 2 && chars3[2].version == 1);
	// Play sets and discs stay in their own version.
	for (auto kind : {inffigure::Kind::PlaySet, inffigure::Kind::RoundDisc, inffigure::Kind::HexDisc})
	{
		auto groups = infcatalog::Browse(3, kind);
		CHECK(groups.size() == 1 && groups[0].version == 3);
	}
	// Power discs and play set pieces are never characters, and only fit their own positions.
	for (const auto& e : infcatalog::All())
	{
		const auto k = infcatalog::KindOf(e);
		if (k == inffigure::Kind::RoundDisc || k == inffigure::Kind::HexDisc || k == inffigure::Kind::PlaySet)
		{
			CHECK(!inffigure::FitsSlot(e.number, 3) && !inffigure::FitsSlot(e.number, 6));
		}
	}
	CHECK(inffigure::FitsSlot(1000001, 3) && inffigure::FitsSlot(1000001, 6) && !inffigure::FitsSlot(1000001, 0));
	CHECK(infcatalog::VersionForTitle("Disney Infinity 3.0") == 3);
	CHECK(infcatalog::VersionForTitle("Disney Infinity: Marvel Super Heroes") == 2);
	CHECK(infcatalog::VersionForTitle("Disney Infinity") == 1);
	CHECK(infcatalog::VersionForTitle("Skylanders Trap Team") == 0);
	const auto* sulley = infcatalog::Find(1000002);
	CHECK(sulley && std::string(sulley->brand) == "Pixar");
}

static void TestInfinityFormat()
{
	std::printf("disney infinity: figure format\n");
	uint8_t d[20];
	inffigure::Sha1("abc", 3, d);
	const uint8_t abc[20] = {0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
							 0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
	CHECK(std::memcmp(d, abc, 20) == 0);
	inffigure::Sha1("", 0, d);
	const uint8_t empty[20] = {0xda, 0x39, 0xa3, 0xee, 0x5e, 0x6b, 0x4b, 0x0d, 0x32, 0x55,
							   0xbf, 0xef, 0x95, 0x60, 0x18, 0x90, 0xaf, 0xd8, 0x07, 0x09};
	CHECK(std::memcmp(d, empty, 20) == 0);

	// Build a synthetic figure: UID, then block 1 with number + CRC, encrypted.
	std::vector<uint8_t> fig(inffigure::kFigureSize, 0);
	const uint8_t uid[7] = {0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
	std::memcpy(fig.data(), uid, 7);
	std::array<uint8_t, 16> plain{};
	const uint32_t number = 4000017; // a hexagonal power disc
	plain[1] = uint8_t(number >> 16);
	plain[2] = uint8_t(number >> 8);
	plain[3] = uint8_t(number);
	const uint32_t crc = inffigure::BlockCrc32(plain.data());
	plain[12] = uint8_t(crc >> 24);
	plain[13] = uint8_t(crc >> 16);
	plain[14] = uint8_t(crc >> 8);
	plain[15] = uint8_t(crc);
	const auto enc = inffigure::EncryptBlock1(fig.data(), plain);
	std::memcpy(fig.data() + 16, enc.data(), 16);
	auto id = inffigure::Identify(fig);
	CHECK(id.ok && id.number == number && id.kind == inffigure::Kind::HexDisc);

	auto bad = fig;
	bad[20] ^= 1;
	CHECK(!inffigure::Identify(bad).ok);
	CHECK(!inffigure::Identify(std::vector<uint8_t>(1024, 1)).ok); // a Skylanders-sized file is refused
	CHECK(!inffigure::Identify(std::vector<uint8_t>(320, 0)).ok);
}

static std::vector<uint8_t> Slurp(const fs::path& p)
{
	std::ifstream in(p, std::ios::binary);
	return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void TestNoCrossOverwrite(const fs::path& scratch)
{
	std::printf("saving one figure never overwrites another\n");
	std::error_code ec;
	fs::remove_all(scratch, ec);
	fs::create_directories(scratch / "a");
	fs::create_directories(scratch / "b");
	// Two figures with the same file name, like two crystals both called "Crystal.sky".
	const fs::path a = scratch / "a" / "Crystal.sky", b = scratch / "b" / "Crystal.sky";
	auto fa = skyfigure::MakeBlank(685, 0, 0x11111111), fb = skyfigure::MakeBlank(685, 0, 0x22222222);
	CHECK(skyfigure::AtomicWrite(a, fa.data(), fa.size(), nullptr));
	CHECK(skyfigure::AtomicWrite(b, fb.data(), fb.size(), nullptr));
	skyfigure::BackupFigure(a, "before play", 10, nullptr);
	skyfigure::BackupFigure(b, "before play", 10, nullptr);
	for (int i = 0; i < 20; i++)
	{
		fa[0x80 + (i % 16)] = uint8_t(i + 1);
		CHECK(skyfigure::AtomicWrite(a, fa.data(), fa.size(), nullptr));
	}
	CHECK(Slurp(b) == std::vector<uint8_t>(fb.begin(), fb.end()));
	CHECK(Slurp(skyfigure::BackupDirectory(b) / "Crystal - original.sky") == std::vector<uint8_t>(fb.begin(), fb.end()));
	CHECK(Slurp(a) == std::vector<uint8_t>(fa.begin(), fa.end()));
	fs::remove_all(scratch, ec);
}

int main(int argc, char** argv)
{
	const fs::path scratch = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "muffin-catalog-tests";
	TestSkylandersOrdering();
	TestSkylandersSpecial();
	TestSkylandersDuplicates();
	TestInfinityCatalog();
	TestInfinityFormat();
	TestNoCrossOverwrite(scratch);
	std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
