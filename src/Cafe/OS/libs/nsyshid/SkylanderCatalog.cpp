#include "SkylanderCatalog.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace nsyshid::skycatalog
{
	namespace
	{
		const std::vector<Entry> kEntries = {
#include "SkylanderCatalogData.inc"
		};

		const std::map<uint16_t, Game>& FirstGames()
		{
			static const std::map<uint16_t, Game> first = [] {
				std::map<uint16_t, Game> m;
				for (const auto& e : kEntries)
				{
					const Game g = ReleaseGame(e);
					auto it = m.find(e.id);
					if (it == m.end() || (Generation(g) != 0 && Generation(g) < Generation(it->second)))
						m[e.id] = g;
				}
				return m;
			}();
			return first;
		}

		std::string Lower(const char* s)
		{
			std::string out(s);
			for (char& c : out)
				c = char(std::tolower((unsigned char)c));
			return out;
		}

		std::vector<Group> Grouped(Game running, bool showAll, bool (*match)(const Entry&, const void*), const void* ctx)
		{
			std::map<int, Group> byGen;
			for (const auto& e : kEntries)
			{
				if (!match(e, ctx) || !IsCompatible(e, running, showAll))
					continue;
				const Game g = ReleaseGame(e);
				auto& group = byGen[Generation(g)];
				group.game = g;
				group.entries.push_back(&e);
			}
			const int run = Generation(running);
			std::vector<Group> out;
			for (auto& [gen, group] : byGen)
			{
				std::sort(group.entries.begin(), group.entries.end(), [](const Entry* a, const Entry* b) {
					const auto la = Lower(a->name), lb = Lower(b->name);
					return la != lb ? la < lb : (a->id != b->id ? a->id < b->id : a->variant < b->variant);
				});
				out.push_back(std::move(group));
			}
			// Running game first, then older newest-to-oldest, then (showAll only) newer.
			std::sort(out.begin(), out.end(), [run](const Group& a, const Group& b) {
				const int ga = Generation(a.game), gb = Generation(b.game);
				auto rank = [run](int g) { return g == run ? 0 : (g < run ? 1000 - g : 2000 + g); };
				return rank(ga) < rank(gb);
			});
			return out;
		}
	} // namespace

	const std::vector<Entry>& All() { return kEntries; }

	const Entry* Find(uint16_t id, uint16_t variant)
	{
		for (const auto& e : kEntries)
			if (e.id == id && e.variant == variant)
				return &e;
		return nullptr;
	}

	int Generation(Game g)
	{
		switch (g)
		{
		case Game::SpyrosAdventure: return 1;
		case Game::Giants: return 2;
		case Game::SwapForce: return 3;
		case Game::TrapTeam: return 4;
		case Game::SuperChargers: return 5;
		case Game::Imaginators: return 6;
		default: return 0;
		}
	}

	Game ReleaseGame(const Entry& e)
	{
		if (e.releaseGame >= 1 && e.releaseGame <= 6)
			return Game(e.releaseGame);
		// Items and other things without source data: the variant's year code is the
		// release game when present (e.g. Imaginators chests reuse low IDs).
		const int year = e.variant >> 12;
		if (year >= 1 && year <= 5)
			return Game(year + 1);
		return skyfigure::GameForFigure(e.id, e.variant);
	}

	Game FirstGame(uint16_t id)
	{
		const auto& m = FirstGames();
		auto it = m.find(id);
		return it == m.end() ? Game::Unknown : it->second;
	}

	Element ElementOf(const Entry& e)
	{
		if (e.element >= 1 && e.element <= 11)
			return Element(e.element);
		return skyfigure::ElementFromId(e.id);
	}

	Kind KindOf(const Entry& e)
	{
		if (e.kind != 0)
			return Kind(e.kind);
		return skyfigure::ClassifyKind(e.id);
	}

	bool IsElemental(Kind k)
	{
		return k == Kind::Character || k == Kind::SwapForceBottom || k == Kind::SwapForceTop || k == Kind::Mini;
	}

	int SeriesNumber(const Entry& e)
	{
		if (!IsElemental(KindOf(e)))
			return 0;
		const bool reposed = (e.variant & 0x0800) != 0;
		if (!reposed)
			return 1;
		const int n = Generation(ReleaseGame(e)) - Generation(FirstGame(e.id)) + 1;
		return n >= 2 ? n : 2;
	}

	std::string Edition(const Entry& e)
	{
		std::vector<std::string> parts;
		if (const int s = SeriesNumber(e); s >= 2)
			parts.push_back("Series " + std::to_string(s));
		if (e.variant & 0x0200)
			parts.push_back("LightCore");
		if (e.variant & 0x0400)
			parts.push_back("In-game variant");
		if ((e.variant & 0x00FF) != 0 && !(e.variant & 0x0400) && !(e.variant & 0x0800))
			parts.push_back("Special edition");
		if (e.flags & kGiant)
			parts.push_back("Giant");
		if (e.flags & kTrapMaster)
			parts.push_back("Trap Master");
		if (parts.empty())
			parts.push_back(SeriesNumber(e) == 1 ? "Original" : "Standard");
		std::string out;
		for (size_t i = 0; i < parts.size(); i++)
			out += (i ? " · " : "") + parts[i];
		return out;
	}

	bool IsCompatible(const Entry& e, Game running, bool showAll)
	{
		if (showAll)
			return true;
		const int run = Generation(running);
		if (run == 0)
			return false;
		switch (KindOf(e))
		{
		case Kind::Trap: return running == Game::TrapTeam;
		case Kind::Vehicle:
		case Kind::Trophy: return running == Game::SuperChargers;
		case Kind::Sensei:
		case Kind::CreationCrystal: return running == Game::Imaginators;
		case Kind::MagicItem:
		case Kind::AdventurePack: return Generation(ReleaseGame(e)) == run;
		case Kind::Unknown: return false;
		default:
		{
			// The character must exist in the running game, and this physical figure must
			// have been released by then: a later re-release (Eon's Elite, a Series 3
			// repose) is not offered in an older game by default, as no source confirms the
			// older game accepts variants it never shipped with. showAll still lists it.
			const int first = Generation(FirstGame(e.id));
			const int released = Generation(ReleaseGame(e));
			return first != 0 && first <= run && released <= run;
		}
		}
	}

	std::vector<Group> BrowseElement(Game running, Element element, bool showAll)
	{
		return Grouped(running, showAll, [](const Entry& e, const void* ctx) {
			return IsElemental(KindOf(e)) && ElementOf(e) == *static_cast<const Element*>(ctx);
		}, &element);
	}

	std::vector<Group> BrowseKind(Game running, Kind kind, bool showAll)
	{
		return Grouped(running, showAll, [](const Entry& e, const void* ctx) {
			const Kind k = *static_cast<const Kind*>(ctx);
			// Senseis have no verified element, so they are their own category; any other
			// elemental kind is browsed by element instead.
			return KindOf(e) == k && (!IsElemental(k) || ElementOf(e) == Element::Unknown);
		}, &kind);
	}

	std::vector<Element> ElementsFor(Game running, bool showAll)
	{
		std::vector<Element> out;
		for (int i = 1; i <= 11; i++)
		{
			const Element el = Element(i);
			for (const auto& e : kEntries)
				if (IsElemental(KindOf(e)) && ElementOf(e) == el && IsCompatible(e, running, showAll))
				{
					out.push_back(el);
					break;
				}
		}
		std::sort(out.begin(), out.end(), [](Element a, Element b) {
			return std::string(skyfigure::ElementName(a)) < skyfigure::ElementName(b);
		});
		return out;
	}

	std::vector<Kind> SpecialKindsFor(Game running, bool showAll)
	{
		static constexpr Kind kSpecial[] = {Kind::Sensei, Kind::CreationCrystal, Kind::Trap, Kind::Vehicle,
											 Kind::MagicItem, Kind::AdventurePack, Kind::Trophy};
		std::vector<Kind> out;
		for (Kind k : kSpecial)
			for (const auto& e : kEntries)
				if (KindOf(e) == k && IsCompatible(e, running, showAll))
				{
					out.push_back(k);
					break;
				}
		return out;
	}

	Game GameForTitleId(uint64_t titleId)
	{
		// From the community graphic packs' rules.txt (regions not stated there). Compare
		// the low 32 bits so base, update (0005000E) and DLC (0005000C) forms all match.
		static const std::pair<uint32_t, Game> kTitles[] = {
			{0x10142D00, Game::SpyrosAdventure},
			{0x1010D700, Game::Giants},        {0x10116000, Game::Giants},
			{0x10139200, Game::SwapForce},     {0x10140400, Game::SwapForce},
			{0x1017C600, Game::TrapTeam},      {0x10181F00, Game::TrapTeam},
			{0x101BFC00, Game::SuperChargers}, {0x101B8500, Game::SuperChargers},
			{0x101F4D00, Game::Imaginators},   {0x101FB100, Game::Imaginators}, {0x10205E00, Game::Imaginators},
		};
		const uint32_t low = uint32_t(titleId);
		for (const auto& [id, game] : kTitles)
			if (id == low)
				return game;
		return Game::Unknown;
	}
} // namespace nsyshid::skycatalog
