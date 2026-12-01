#include "InfinityCatalog.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace nsyshid::infcatalog
{
	namespace
	{
		const std::vector<Entry> kEntries = {
#include "InfinityCatalogData.inc"
		};

		std::string Lower(const std::string& s)
		{
			std::string out(s);
			for (char& c : out)
				c = char(std::tolower((unsigned char)c));
			return out;
		}
	} // namespace

	const std::vector<Entry>& All() { return kEntries; }

	const Entry* Find(uint32_t number)
	{
		for (const auto& e : kEntries)
			if (e.number == number)
				return &e;
		return nullptr;
	}

	Kind KindOf(const Entry& e) { return inffigure::ClassifyNumber(e.number); }

	bool IsCompatible(const Entry& e, int running, bool showAll)
	{
		if (showAll)
			return true;
		if (running < 1 || running > 3)
			return false;
		if (KindOf(e) == Kind::Character)
			return e.version <= running;
		return e.version == running;
	}

	std::vector<Group> Browse(int running, Kind kind, bool showAll)
	{
		std::map<int, Group> byVersion;
		for (const auto& e : kEntries)
		{
			if (KindOf(e) != kind || !IsCompatible(e, running, showAll))
				continue;
			auto& g = byVersion[e.version];
			g.version = e.version;
			g.entries.push_back(&e);
		}
		std::vector<Group> out;
		for (auto& [v, g] : byVersion)
		{
			std::sort(g.entries.begin(), g.entries.end(), [](const Entry* a, const Entry* b) {
				const auto ka = Lower(std::string(a->brand) + '\x1F' + a->group + '\x1F' + a->name);
				const auto kb = Lower(std::string(b->brand) + '\x1F' + b->group + '\x1F' + b->name);
				return ka != kb ? ka < kb : a->number < b->number;
			});
			out.push_back(std::move(g));
		}
		std::sort(out.begin(), out.end(), [running](const Group& a, const Group& b) {
			auto rank = [running](int v) { return v == running ? 0 : (v < running ? 100 - v : 200 + v); };
			return rank(a.version) < rank(b.version);
		});
		return out;
	}

	int VersionForTitle(const std::string& title)
	{
		const std::string t = Lower(title);
		if (t.find("infinity") == std::string::npos || t.find("disney") == std::string::npos)
			return 0;
		if (t.find("3.0") != std::string::npos)
			return 3;
		if (t.find("2.0") != std::string::npos || t.find("marvel") != std::string::npos)
			return 2;
		return 1;
	}
} // namespace nsyshid::infcatalog
