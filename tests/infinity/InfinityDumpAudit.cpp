// Read-only audit of a folder of Disney Infinity dumps with the emulator's own
// identification code (InfinityFigure.cpp). One CSV row per file; never writes.
//
// Usage: InfinityDumpAudit <folder> > audit.csv

#include "Cafe/OS/libs/nsyshid/InfinityFigure.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
using namespace nsyshid::inffigure;

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s <folder>\n", argv[0]);
		return 2;
	}
	const fs::path root = fs::u8path(argv[1]);
	std::printf("path,size,ok,number,kind,crcStored,crcComputed\n");
	for (const auto& entry : fs::recursive_directory_iterator(root))
	{
		if (!entry.is_regular_file())
			continue;
		std::ifstream in(entry.path(), std::ios::binary);
		std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		const Identity id = Identify(bytes);
		auto rel = fs::relative(entry.path(), root).u8string();
		std::string path(rel.begin(), rel.end());
		for (char& c : path)
			if (c == '"')
				c = '\'';
		std::printf("\"%s\",%zu,%d,%u,%s,%08X,%08X\n", path.c_str(), bytes.size(), id.ok ? 1 : 0, id.number,
					KindKey(id.kind), id.storedCrc, id.computedCrc);
	}
	return 0;
}
