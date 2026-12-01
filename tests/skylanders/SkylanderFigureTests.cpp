// Stand-alone tests for src/Cafe/OS/libs/nsyshid/SkylanderFigure.{h,cpp}.
// Synthetic fixtures only - no copyrighted figure data. Build and run with
// tests/skylanders/run_tests.sh (clang/gcc) or run_tests.ps1 (MSVC).
//
// Usage: SkylanderFigureTests <path to src/Cafe/OS/libs/nsyshid/Skylander.cpp> <scratch dir>

#include "Cafe/OS/libs/nsyshid/SkylanderFigure.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <regex>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace nsyshid::skyfigure;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                              \
	do                                                                           \
	{                                                                            \
		g_checks++;                                                              \
		if (!(cond))                                                             \
		{                                                                        \
			g_failures++;                                                        \
			std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
		}                                                                        \
	} while (0)

static std::vector<uint8_t> Hex(const char* s)
{
	std::vector<uint8_t> out;
	for (size_t i = 0; s[i] && s[i + 1]; i += 2)
		out.push_back(uint8_t(std::stoi(std::string(s + i, 2), nullptr, 16)));
	return out;
}

// Independent re-implementation of the checksum spec (portalsync FIGURE_FORMAT.md) used
// to build fixtures, so the library is checked against the spec rather than itself.
static uint16_t SpecCrc(const std::vector<uint8_t>& v)
{
	uint16_t crc = 0xFFFF;
	for (uint8_t b : v)
	{
		crc ^= uint16_t(b << 8);
		for (int i = 0; i < 8; i++)
			crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
	}
	return crc;
}
static size_t SpecRaw(size_t a, size_t st) { return a + (st / 16 + (st / 16) / 3) * 16 + st % 16; }
static void Put16(FigureData& d, size_t at, uint16_t v)
{
	d[at] = uint8_t(v);
	d[at + 1] = uint8_t(v >> 8);
}
static void SealArea(FigureData& d, size_t a, bool trap)
{
	std::vector<uint8_t> t3;
	if (trap)
		for (size_t st = 0x40; st < 0x150; st++)
			t3.push_back(d[SpecRaw(a, st)]);
	else
	{
		t3.assign(d.begin() + a + 0x50, d.begin() + a + 0x70);
		t3.insert(t3.end(), d.begin() + a + 0x80, d.begin() + a + 0x90);
		t3.resize(0x110, 0);
	}
	Put16(d, a + 0x0A, SpecCrc(t3));
	std::vector<uint8_t> t2(d.begin() + a + 0x10, d.begin() + a + 0x30);
	t2.insert(t2.end(), d.begin() + a + 0x40, d.begin() + a + 0x50);
	Put16(d, a + 0x0C, SpecCrc(t2));
	std::vector<uint8_t> t1(d.begin() + a, d.begin() + a + 0x0E);
	t1.push_back(0x05);
	t1.push_back(0x00);
	Put16(d, a + 0x0E, SpecCrc(t1));
}

static void TestPrimitives()
{
	std::printf("primitives\n");
	const char* digits = "123456789";
	CHECK(Crc16(reinterpret_cast<const uint8_t*>(digits), 9) == 0x29B1); // CRC-16/CCITT-FALSE check value

	uint8_t md[16];
	Md5("abc", 3, md);
	CHECK(std::memcmp(md, Hex("900150983cd24fb0d6963f7d28e17f72").data(), 16) == 0);
	Md5("", 0, md);
	CHECK(std::memcmp(md, Hex("d41d8cd98f00b204e9800998ecf8427e").data(), 16) == 0);

	// FIPS-197 Appendix C.1
	const auto key = Hex("000102030405060708090a0b0c0d0e0f");
	const auto pt = Hex("00112233445566778899aabbccddeeff");
	const auto ct = Hex("69c4e0d86a7b0430d8cdb78070b4c55a");
	uint8_t out[16];
	Aes128EncryptBlock(key.data(), pt.data(), out);
	CHECK(std::memcmp(out, ct.data(), 16) == 0);
	Aes128DecryptBlock(key.data(), ct.data(), out);
	CHECK(std::memcmp(out, pt.data(), 16) == 0);
}

static void TestBlank()
{
	std::printf("blank figure\n");
	const FigureData d = MakeBlank(3220, 0x4402, 0x11223344);
	CHECK(d[0] == 0x44 && d[3] == 0x11);
	CHECK(d[4] == (0x44 ^ 0x33 ^ 0x22 ^ 0x11));
	CHECK(d[5] == 0x81 && d[6] == 0x01 && d[7] == 0x0F);
	CHECK(d[0x36] == 0x0F && d[0x39] == 0x69);
	CHECK(d[0x76] == 0x7F && d[0x77] == 0x0F && d[0x78] == 0x08 && d[0x79] == 0x69);
	const Report r = Inspect(d);
	CHECK(r.header.crcValid());
	CHECK(r.header.figureId == 3220 && r.header.variant == 0x4402);
	CHECK(r.kind == Kind::Vehicle && r.game == Game::SuperChargers);
	CHECK(r.blank());
	CHECK(r.warnings.empty());
	// Encrypting a blank figure must not touch it (all data blocks are zero).
	CHECK(Encrypt(d) == d);
}

static void TestCryptRoundTrip()
{
	std::printf("encrypt/decrypt round trip\n");
	std::mt19937 rng(1234);
	FigureData plain = MakeBlank(4, 0, 0xCAFEBABE);
	for (size_t b = 8; b < kBlockCount; b++)
		if (!IsSectorTrailer(b))
			for (size_t i = 0; i < kBlockSize; i++)
				plain[b * kBlockSize + i] = uint8_t(rng());
	const FigureData enc = Encrypt(plain);
	CHECK(std::equal(enc.begin(), enc.begin() + 0x80, plain.begin())); // blocks 0-7 stay plain
	CHECK(std::memcmp(enc.data() + 0xB0, plain.data() + 0xB0, 16) == 0); // trailer block 11 untouched
	CHECK(std::memcmp(enc.data() + 0x80, plain.data() + 0x80, 16) != 0); // block 8 encrypted
	CHECK(Decrypt(enc) == plain);

	// Key derivation depends on blocks 0-1: a different UID must give different ciphertext.
	FigureData other = plain;
	other[0] ^= 1;
	FixHeaderCrc(other.data());
	CHECK(std::memcmp(Encrypt(other).data() + 0x80, enc.data() + 0x80, 16) != 0);
}

static FigureData MakeTrap(uint16_t id, uint16_t variant, std::vector<uint8_t> villains, uint8_t counter0, uint8_t counter1)
{
	FigureData d = MakeBlank(id, variant, 0x01020304);
	for (int area = 0; area < 2; area++)
	{
		const size_t a = kAreaBase[area];
		d[SpecRaw(a, 0x09)] = area == 0 ? counter0 : counter1;
		d[SpecRaw(a, 0x01)] = uint8_t(villains.size());
		for (size_t k = 0; k < villains.size(); k++)
		{
			const size_t st = 0x10 + k * 0x30;
			d[SpecRaw(a, st)] = area == 0 ? villains[k] : uint8_t(villains[k] + 1); // area 1 = older, different
			d[SpecRaw(a, st + 1)] = k == 0 ? 1 : 0;
			d[SpecRaw(a, st + 2)] = 0x61;
			d[SpecRaw(a, st + 3)] = 0x07;
		}
		SealArea(d, a, true);
	}
	return Encrypt(d);
}

static void TestTrap()
{
	std::printf("trap team traps\n");
	// Six villains exercises every slot, including struct 0x100 near the end of the area.
	const FigureData trap = MakeTrap(213, 0x3008, {37, 10, 7, 46, 1, 2}, 5, 4);
	Report r = Inspect(trap);
	CHECK(r.kind == Kind::Trap);
	CHECK(r.game == Game::TrapTeam);
	CHECK(r.element == Element::Undead);
	CHECK(r.activeArea == 0);
	CHECK(r.areas[0].type1 == ChecksumState::Valid);
	CHECK(r.areas[0].type2 == ChecksumState::Valid);
	CHECK(r.areas[0].type3 == ChecksumState::Valid);
	CHECK(r.villainCount == 6);
	CHECK(r.villains.size() == 6);
	if (r.villains.size() == 6)
	{
		CHECK(std::string(VillainName(r.villains[0].id)) == "Bad Juju");
		CHECK(std::string(VillainName(r.villains[1].id)) == "Kaos");
		CHECK(std::string(VillainName(r.villains[5].id)) == "Dr. Krankcase");
		CHECK(r.villains[0].evolved && !r.villains[1].evolved);
		CHECK(r.villains[0].hat == 0x61 && r.villains[0].trinket == 0x07);
	}
	CHECK(r.warnings.empty());

	// Counter wrap: area 1 (counter 0) is newer than area 0 (counter 255).
	r = Inspect(MakeTrap(220, 0x301E, {10}, 255, 0));
	CHECK(r.activeArea == 1);
	CHECK(r.element == Element::Kaos);
	CHECK(r.villains.size() == 1 && r.villains[0].id == 11); // area 1 stores id + 1 in the fixture

	// An empty trap (no villain captured yet).
	r = Inspect(MakeTrap(210, 0x3002, {}, 1, 0));
	CHECK(r.villainCount == 0 && r.villains.empty());

	// Corrupting a villain in the newest copy must be caught by the trap's type 3 checksum.
	FigureData plain = Decrypt(MakeTrap(213, 0x3008, {37, 10}, 5, 4));
	plain[SpecRaw(kAreaBase[0], 0x40)] ^= 0xFF;
	r = Inspect(Encrypt(plain));
	CHECK(r.areas[0].type3 == ChecksumState::Invalid);
	CHECK(r.areas[1].type3 == ChecksumState::Valid);
	CHECK(!r.warnings.empty());

	// VillainName bounds.
	CHECK(VillainName(0) == nullptr && VillainName(47) == nullptr && VillainName(255) == nullptr);
}

static void TestCharacterAreas()
{
	std::printf("character save areas\n");
	FigureData d = MakeBlank(14, 0x1801, 0xA1B2C3D4);
	const size_t a = kAreaBase[1];
	d[a + 0x09] = 9;
	d[a + 0x00] = 0x10; // some XP
	d[a + 0x55] = 0x42; // type 3 region
	SealArea(d, a, false);
	Report r = Inspect(Encrypt(d));
	CHECK(r.kind == Kind::Character && r.game == Game::SpyrosAdventure);
	CHECK(r.activeArea == 1);
	CHECK(!r.areas[0].used);
	CHECK(r.areas[1].type1 == ChecksumState::Valid && r.areas[1].type2 == ChecksumState::Valid && r.areas[1].type3 == ChecksumState::Valid);

	// A Creation Crystal: type 3 is reported as not checked (layout unverified).
	FigureData c = MakeBlank(685, 0, 0x55667788);
	c[kAreaBase[0] + 0x09] = 1;
	c[kAreaBase[0] + 0x01] = 3;
	SealArea(c, kAreaBase[0], false);
	r = Inspect(Encrypt(c));
	CHECK(r.kind == Kind::CreationCrystal && r.game == Game::Imaginators);
	CHECK(r.areas[0].type3 == ChecksumState::NotChecked);
	CHECK(r.areas[0].type1 == ChecksumState::Valid);
	CHECK(r.warnings.empty());

	// Header damage is reported.
	FigureData bad = MakeBlank(1, 0, 1);
	bad[0x10] ^= 1;
	CHECK(!Inspect(bad).warnings.empty());
}

static void TestClassification(const char* skylanderCpp)
{
	std::printf("classification\n");
	CHECK(ClassifyKind(0) == Kind::Character && GameForFigure(0, 0) == Game::SpyrosAdventure);
	CHECK(GameForFigure(100, 0) == Game::Giants);
	CHECK(ClassifyKind(230) == Kind::MagicItem && GameForFigure(230, 0) == Game::TrapTeam);
	CHECK(ClassifyKind(304) == Kind::AdventurePack && GameForFigure(304, 0) == Game::SpyrosAdventure);
	CHECK(GameForFigure(305, 0) == Game::TrapTeam);
	CHECK(ClassifyKind(1005) == Kind::SwapForceBottom && SwapForcePartner(1005) == uint16_t(2005));
	CHECK(ClassifyKind(2005) == Kind::SwapForceTop && SwapForcePartner(2005) == uint16_t(1005));
	CHECK(!SwapForcePartner(3000).has_value());
	CHECK(ClassifyKind(3204) == Kind::MagicItem && GameForFigure(3204, 0) == Game::SwapForce);
	CHECK(ClassifyKind(3220) == Kind::Vehicle && GameForFigure(3220, 0) == Game::SuperChargers);
	CHECK(ClassifyKind(3300) == Kind::AdventurePack && GameForFigure(3300, 0) == Game::SwapForce);
	CHECK(ClassifyKind(3400) == Kind::Character && GameForFigure(3400, 0) == Game::SuperChargers);
	CHECK(ClassifyKind(3503) == Kind::Trophy);
	CHECK(ClassifyKind(502) == Kind::Mini && GameForFigure(502, 0) == Game::TrapTeam);
	CHECK(ClassifyKind(601) == Kind::Sensei && GameForFigure(601, 0) == Game::Imaginators);
	CHECK(ClassifyKind(680) == Kind::CreationCrystal && ClassifyKind(699) == Kind::CreationCrystal);
	CHECK(ClassifyKind(700) == Kind::Unknown && GameForFigure(800, 0x5000) == Game::Imaginators);

	// Every figure in the table the emulator core ships must classify, and the names in
	// that table must agree with the kind (traps, halves, vehicles, trophies).
	std::ifstream in(skylanderCpp);
	if (!in)
	{
		std::printf("  (skipped table cross-check: cannot open %s)\n", skylanderCpp);
		return;
	}
	std::stringstream ss;
	ss << in.rdbuf();
	const std::string src = ss.str();
	const std::regex entry(R"re(\{\{(\d+), 0x([0-9A-Fa-f]{4})\}, "([^"]+)"\})re");
	int count = 0, mismatches = 0;
	std::map<Kind, int> perKind;
	for (std::sregex_iterator it(src.begin(), src.end(), entry), end; it != end; ++it)
	{
		const uint16_t id = uint16_t(std::stoi((*it)[1]));
		const std::string name = (*it)[3];
		const Kind k = ClassifyKind(id);
		perKind[k]++;
		count++;
		bool ok = k != Kind::Unknown && GameForFigure(id, 0) != Game::Unknown;
		if (name.find("(Bottom)") != std::string::npos) ok = ok && k == Kind::SwapForceBottom;
		if (name.find("(Top)") != std::string::npos) ok = ok && k == Kind::SwapForceTop;
		if (name.find("Trophy") != std::string::npos) ok = ok && k == Kind::Trophy;
		if (name.find("Kaos Trap") != std::string::npos) ok = ok && k == Kind::Trap;
		if (!ok)
		{
			mismatches++;
			std::printf("  mismatch: %u %s -> %s\n", id, name.c_str(), KindName(k));
		}
	}
	CHECK(count > 400);
	CHECK(mismatches == 0);
	CHECK(perKind[Kind::Trap] == 59); // 210-220 entries in Cemu's table
	CHECK(perKind[Kind::Vehicle] >= 20);
	CHECK(perKind[Kind::Sensei] == 31);
	std::printf("  %d table entries classified (%d traps, %d vehicles, %d Senseis)\n", count, perKind[Kind::Trap],
				perKind[Kind::Vehicle], perKind[Kind::Sensei]);
}

static void TestValidate()
{
	std::printf("load validation\n");
	std::vector<std::string> warnings;
	CHECK(!ValidateForLoad(std::vector<uint8_t>(100, 1), &warnings).empty());
	CHECK(!ValidateForLoad(std::vector<uint8_t>(1024, 0), &warnings).empty());
	const FigureData blank = MakeBlank(5, 0, 7);
	std::vector<uint8_t> bytes(blank.begin(), blank.end());
	warnings.clear();
	CHECK(ValidateForLoad(bytes, &warnings).empty() && warnings.empty());
	bytes.push_back(0);
	warnings.clear();
	CHECK(ValidateForLoad(bytes, &warnings).empty() && warnings.size() == 1);
}

static std::vector<uint8_t> Slurp(const fs::path& p)
{
	std::ifstream in(p, std::ios::binary);
	return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static size_t CountTimestamped(const fs::path& dir)
{
	size_t n = 0;
	for (auto& e : fs::directory_iterator(dir))
		if (e.path().filename().string().find(" - original") == std::string::npos)
			n++;
	return n;
}

static void TestPersistence(const fs::path& scratch)
{
	std::printf("persistence and backups\n");
	std::error_code ec;
	fs::remove_all(scratch, ec);
	fs::create_directories(scratch / "fig");
	const fs::path fig = scratch / "fig" / "Crystal.sky";

	FigureData d = MakeBlank(685, 0, 0x99887766);
	std::string err;
	CHECK(AtomicWrite(fig, d.data(), d.size(), &err));
	CHECK(Slurp(fig) == std::vector<uint8_t>(d.begin(), d.end()));
	CHECK(!fs::exists(fs::path(fig.string() + ".muffin-tmp")));

	// First backup keeps a permanent original; an unchanged figure is not backed up again.
	const fs::path first = BackupFigure(fig, "loaded", 3, &err);
	CHECK(first.filename().string() == "Crystal - original.sky");
	CHECK(BackupFigure(fig, "loaded", 3, &err).empty() && err.empty());

	// Each change produces a timestamped backup; only `keep` of them are retained.
	for (int i = 0; i < 5; i++)
	{
		d[0x80 + i] = uint8_t(i + 1);
		CHECK(AtomicWrite(fig, d.data(), d.size(), &err));
		CHECK(!BackupFigure(fig, "loaded", 3, &err).empty());
	}
	CHECK(fs::exists(BackupDirectory(fig) / "Crystal - original.sky"));
	CHECK(CountTimestamped(BackupDirectory(fig)) == 3);

	// Interrupted write, case 1: complete temp file for the same figure -> promoted.
	FigureData newer = d;
	newer[0x90] = 0xEE;
	{
		std::ofstream t(fig.string() + ".muffin-tmp", std::ios::binary);
		t.write(reinterpret_cast<const char*>(newer.data()), newer.size());
	}
	CHECK(!RecoverInterruptedWrite(fig).empty());
	CHECK(Slurp(fig) == std::vector<uint8_t>(newer.begin(), newer.end()));
	CHECK(!fs::exists(fs::path(fig.string() + ".muffin-tmp")));

	// Case 2: truncated temp file -> discarded, figure left intact.
	{
		std::ofstream t(fig.string() + ".muffin-tmp", std::ios::binary);
		t.write(reinterpret_cast<const char*>(d.data()), 300);
	}
	CHECK(RecoverInterruptedWrite(fig).empty());
	CHECK(Slurp(fig) == std::vector<uint8_t>(newer.begin(), newer.end()));
	CHECK(!fs::exists(fs::path(fig.string() + ".muffin-tmp")));

	// Case 3: a temp file from a different figure never replaces this one.
	FigureData stranger = MakeBlank(686, 0, 0x01010101);
	{
		std::ofstream t(fig.string() + ".muffin-tmp", std::ios::binary);
		t.write(reinterpret_cast<const char*>(stranger.data()), stranger.size());
	}
	RecoverInterruptedWrite(fig);
	CHECK(Slurp(fig) == std::vector<uint8_t>(newer.begin(), newer.end()));

	fs::remove_all(scratch, ec);
}

int main(int argc, char** argv)
{
	const char* table = argc > 1 ? argv[1] : "src/Cafe/OS/libs/nsyshid/Skylander.cpp";
	const fs::path scratch = argc > 2 ? fs::path(argv[2]) : fs::temp_directory_path() / "muffin-skylander-tests";
	TestPrimitives();
	TestBlank();
	TestCryptRoundTrip();
	TestTrap();
	TestCharacterAreas();
	TestClassification(table);
	TestValidate();
	TestPersistence(scratch);
	std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
