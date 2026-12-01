// Read-only audit of a folder of Skylanders dumps with the same code the emulator uses
// (SkylanderFigure.cpp). Prints one CSV row per 1024-byte file. Never writes to the
// dumps. Used to check the format code against real, user-owned figures.
//
// Usage: SkylanderDumpAudit <folder> > audit.csv

#include "Cafe/OS/libs/nsyshid/SkylanderFigure.h"

#include <cstdio>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace nsyshid::skyfigure;

static const char* State(ChecksumState s)
{
	switch (s)
	{
	case ChecksumState::Valid: return "ok";
	case ChecksumState::Invalid: return "bad";
	case ChecksumState::NotChecked: return "unchecked";
	default: return "empty";
	}
}

static std::string Csv(std::string s)
{
	for (char& c : s)
		if (c == '"')
			c = '\'';
	return "\"" + s + "\"";
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s <folder>\n", argv[0]);
		return 2;
	}
	const fs::path root = fs::u8path(argv[1]);
	std::printf("path,size,id,variant,kind,game,element,headerCrc,errorByte,active,a0used,a0ctr,a0t1,a0t2,a0t3,a1used,a1ctr,a1t1,a1t2,a1t3,villainCount,villains\n");
	for (const auto& entry : fs::recursive_directory_iterator(root))
	{
		if (!entry.is_regular_file() || entry.file_size() != kFigureSize)
			continue;
		std::ifstream in(entry.path(), std::ios::binary);
		FigureData d{};
		if (!in.read(reinterpret_cast<char*>(d.data()), d.size()))
			continue;
		const Report r = Inspect(d);
		std::string villains;
		for (const auto& v : r.villains)
		{
			const char* name = VillainName(v.id);
			villains += (villains.empty() ? "" : "; ") + std::string(name ? name : "#" + std::to_string(v.id)) + (v.evolved ? " (evolved)" : "");
		}
		const auto rel = fs::relative(entry.path(), root).u8string();
		std::printf("%s,%zu,%u,0x%04X,%s,%s,%s,%d,%d,%d,%d,%d,%s,%s,%s,%d,%d,%s,%s,%s,%d,%s\n",
					Csv(std::string(rel.begin(), rel.end())).c_str(), (size_t)entry.file_size(), r.header.figureId, r.header.variant,
					KindKey(r.kind), GameKey(r.game), ElementName(r.element), r.header.crcValid() ? 1 : 0, r.header.errorByte,
					r.activeArea, r.areas[0].used ? 1 : 0, r.areas[0].counter, State(r.areas[0].type1), State(r.areas[0].type2),
					State(r.areas[0].type3), r.areas[1].used ? 1 : 0, r.areas[1].counter, State(r.areas[1].type1),
					State(r.areas[1].type2), State(r.areas[1].type3), r.villainCount, Csv(villains).c_str());
	}
	return 0;
}
