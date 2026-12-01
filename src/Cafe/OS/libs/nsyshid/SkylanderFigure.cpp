#include "SkylanderFigure.h"

#include "util/crypto/md5.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <system_error>

namespace nsyshid::skyfigure
{
	namespace stdfs = std::filesystem;

	namespace
	{
		uint16_t ReadLE16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
		void WriteLE16(uint8_t* p, uint16_t v)
		{
			p[0] = uint8_t(v);
			p[1] = uint8_t(v >> 8);
		}

		bool AllZero(const uint8_t* p, size_t n)
		{
			return std::all_of(p, p + n, [](uint8_t b) { return b == 0; });
		}

		// ----- AES-128 (FIPS-197), byte oriented. Tables are derived, not typed in. -----
		uint8_t XTime(uint8_t x) { return uint8_t((x << 1) ^ ((x >> 7) * 0x1B)); }

		uint8_t GfMul(uint8_t a, uint8_t b)
		{
			uint8_t r = 0;
			while (b)
			{
				if (b & 1)
					r ^= a;
				a = XTime(a);
				b >>= 1;
			}
			return r;
		}

		struct AesTables
		{
			uint8_t sbox[256];
			uint8_t inv[256];
			AesTables()
			{
				auto rotl = [](uint8_t x, int s) { return uint8_t((x << s) | (x >> (8 - s))); };
				uint8_t p = 1, q = 1;
				do
				{
					p = uint8_t(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0)); // p *= 3
					q ^= uint8_t(q << 1);                                  // q /= 3
					q ^= uint8_t(q << 2);
					q ^= uint8_t(q << 4);
					if (q & 0x80)
						q ^= 0x09;
					sbox[p] = uint8_t(q ^ rotl(q, 1) ^ rotl(q, 2) ^ rotl(q, 3) ^ rotl(q, 4) ^ 0x63);
				} while (p != 1);
				sbox[0] = 0x63;
				for (int i = 0; i < 256; i++)
					inv[sbox[i]] = uint8_t(i);
			}
		};

		const AesTables& Tables()
		{
			static const AesTables tables;
			return tables;
		}

		void ExpandKey(const uint8_t key[16], uint8_t rk[176])
		{
			const auto& t = Tables();
			std::memcpy(rk, key, 16);
			uint8_t rcon = 1;
			for (int i = 16; i < 176; i += 4)
			{
				uint8_t w[4] = {rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1]};
				if (i % 16 == 0)
				{
					const uint8_t first = w[0];
					w[0] = uint8_t(t.sbox[w[1]] ^ rcon);
					w[1] = t.sbox[w[2]];
					w[2] = t.sbox[w[3]];
					w[3] = t.sbox[first];
					rcon = XTime(rcon);
				}
				for (int j = 0; j < 4; j++)
					rk[i + j] = uint8_t(rk[i - 16 + j] ^ w[j]);
			}
		}

		void AddRoundKey(uint8_t s[16], const uint8_t* rk)
		{
			for (int i = 0; i < 16; i++)
				s[i] ^= rk[i];
		}

		constexpr const char kHashConstant[] = " Copyright (C) 2010 Activision. All Rights Reserved. ";
		static_assert(sizeof(kHashConstant) - 1 == 53, "Skylanders key constant must be 53 bytes");

		std::string Timestamp()
		{
			const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
			std::tm local{};
#if defined(_WIN32)
			localtime_s(&local, &now);
#else
			localtime_r(&now, &local);
#endif
			char buf[32];
			std::strftime(buf, sizeof(buf), "%Y-%m-%d %H.%M.%S", &local);
			return buf;
		}

		std::string SanitizeComponent(std::string s)
		{
			for (char& c : s)
				if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20)
					c = '-';
			return s;
		}

		bool ReadFile(const stdfs::path& path, std::vector<uint8_t>& out)
		{
			std::ifstream in(path, std::ios::binary);
			if (!in)
				return false;
			out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			return !in.bad();
		}

		stdfs::path TempPathFor(const stdfs::path& path)
		{
			stdfs::path tmp = path;
			tmp += ".muffin-tmp";
			return tmp;
		}
	} // namespace

	// ----- names -----------------------------------------------------------------------

	const char* KindName(Kind kind)
	{
		switch (kind)
		{
		case Kind::Character: return "Skylander";
		case Kind::SwapForceBottom: return "Swap Force bottom half";
		case Kind::SwapForceTop: return "Swap Force top half";
		case Kind::Mini: return "Mini (sidekick)";
		case Kind::Trap: return "Trap";
		case Kind::MagicItem: return "Magic item";
		case Kind::AdventurePack: return "Adventure pack";
		case Kind::Vehicle: return "Vehicle";
		case Kind::Trophy: return "Racing trophy";
		case Kind::Sensei: return "Sensei";
		case Kind::CreationCrystal: return "Creation Crystal";
		default: return "Unknown";
		}
	}

	const char* KindKey(Kind kind)
	{
		switch (kind)
		{
		case Kind::Character: return "character";
		case Kind::SwapForceBottom: return "swapBottom";
		case Kind::SwapForceTop: return "swapTop";
		case Kind::Mini: return "mini";
		case Kind::Trap: return "trap";
		case Kind::MagicItem: return "item";
		case Kind::AdventurePack: return "adventure";
		case Kind::Vehicle: return "vehicle";
		case Kind::Trophy: return "trophy";
		case Kind::Sensei: return "sensei";
		case Kind::CreationCrystal: return "crystal";
		default: return "unknown";
		}
	}

	const char* GameName(Game game)
	{
		switch (game)
		{
		case Game::SpyrosAdventure: return "Spyro's Adventure";
		case Game::Giants: return "Giants";
		case Game::SwapForce: return "Swap Force";
		case Game::TrapTeam: return "Trap Team";
		case Game::SuperChargers: return "SuperChargers";
		case Game::Imaginators: return "Imaginators";
		default: return "Unknown";
		}
	}

	const char* GameKey(Game game)
	{
		switch (game)
		{
		case Game::SpyrosAdventure: return "ssa";
		case Game::Giants: return "giants";
		case Game::SwapForce: return "swapforce";
		case Game::TrapTeam: return "trapteam";
		case Game::SuperChargers: return "superchargers";
		case Game::Imaginators: return "imaginators";
		default: return "unknown";
		}
	}

	const char* ElementName(Element element)
	{
		switch (element)
		{
		case Element::Magic: return "Magic";
		case Element::Water: return "Water";
		case Element::Air: return "Air";
		case Element::Undead: return "Undead";
		case Element::Tech: return "Tech";
		case Element::Fire: return "Fire";
		case Element::Earth: return "Earth";
		case Element::Life: return "Life";
		case Element::Dark: return "Dark";
		case Element::Light: return "Light";
		case Element::Kaos: return "Kaos";
		default: return "Unknown";
		}
	}

	const char* VillainName(uint8_t id)
	{
		// Trap Team villain IDs as stored in a trap (the game's own files number them
		// 1001-1046). Source: portalsync figure.py VILLAINS table.
		static const char* const kNames[47] = {
			nullptr, "Chompy Mage", "Dr. Krankcase", "Wolfgang", "Chef Pepper Jack", "Nightshade", "Luminous",
			"Golden Queen", "Dreamcatcher", "The Gulper", "Kaos", "Cuckoo Clocker", "Buzzer Beak", "Shield Shredder",
			"Cross Crow", "Chompy", "Brawl and Chain", "Bomb Shell", "Masker Mind", "Chill Bill", "Sheep Creep",
			"Shrednaught", "Chomp Chest", "Broccoli Guy", "Rage Mage", "Lob Goblin", "Bone Chompy", "Fisticuffs",
			"Trolling Thunder", "Hood Sickle", "Bruiser Cruiser", "Brawlrus", "Tussle Sprout", "Krankenstein",
			"Scrap Shooter", "Slobber Trap", "Grinnade", "Bad Juju", "Blaster-Tron", "Tae Kwon Crow", "Pain-Yatta",
			"Smoke Scream", "Eye Five", "Grave Clobber", "Threatpack", "Mab Lobs", "Eye Scream"};
		return id < 47 ? kNames[id] : nullptr;
	}

	// ----- CRC / header ----------------------------------------------------------------

	uint16_t Crc16(const uint8_t* data, size_t length, uint16_t init)
	{
		uint16_t crc = init;
		for (size_t i = 0; i < length; i++)
		{
			crc ^= uint16_t(data[i]) << 8;
			for (int bit = 0; bit < 8; bit++)
				crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
		}
		return crc;
	}

	Header ParseHeader(const uint8_t* f)
	{
		Header h;
		h.uid = uint32_t(f[0]) | uint32_t(f[1]) << 8 | uint32_t(f[2]) << 16 | uint32_t(f[3]) << 24;
		h.figureId = ReadLE16(f + 0x10);
		h.errorByte = f[0x13];
		for (int i = 7; i >= 0; i--)
			h.tradingCard = (h.tradingCard << 8) | f[0x14 + i];
		h.variant = ReadLE16(f + 0x1C);
		h.storedCrc = ReadLE16(f + 0x1E);
		h.computedCrc = Crc16(f, 0x1E);
		return h;
	}

	void FixHeaderCrc(uint8_t* f)
	{
		WriteLE16(f + 0x1E, Crc16(f, 0x1E));
	}

	// ----- classification --------------------------------------------------------------
	// Ranges follow the figure table this core already ships (Skylander.cpp) and
	// portalsync's kind_of(): traps 210-220, Senseis 600-679, crystals 680-699, Swap Force
	// bottoms 1000-1999 / tops 2000-2999. Cemu's table shows 3200-3204 are Swap Force magic
	// items and SuperChargers vehicles start at 3220.

	Kind ClassifyKind(uint16_t id)
	{
		if (id < 200)
			return Kind::Character;
		if (id >= 210 && id <= 220)
			return Kind::Trap;
		if (id < 300)
			return Kind::MagicItem;
		if (id < 400)
			return Kind::AdventurePack;
		if (id < 500)
			return Kind::Character;
		if (id < 600)
			return Kind::Mini;
		if (id < 680)
			return Kind::Sensei;
		if (id < 700)
			return Kind::CreationCrystal;
		if (id >= 1000 && id < 2000)
			return Kind::SwapForceBottom;
		if (id >= 2000 && id < 3000)
			return Kind::SwapForceTop;
		if (id >= 3000 && id < 3200)
			return Kind::Character;
		if (id >= 3200 && id < 3220)
			return Kind::MagicItem;
		if (id >= 3220 && id < 3300)
			return Kind::Vehicle;
		if (id >= 3300 && id < 3400)
			return Kind::AdventurePack;
		if (id >= 3400 && id < 3500)
			return Kind::Character;
		if (id >= 3500 && id < 3600)
			return Kind::Trophy;
		return Kind::Unknown;
	}

	Game GameForFigure(uint16_t id, uint16_t variant)
	{
		// Magic items and adventure packs reuse low IDs across games (Imaginators chests are
		// 235/0x5xxx), so their release-year code wins when it is set.
		const Kind kind = ClassifyKind(id);
		if ((kind == Kind::MagicItem || kind == Kind::AdventurePack) && (variant >> 12) >= 1 && (variant >> 12) <= 5)
			return Game((variant >> 12) + 1);
		if (id < 100) return Game::SpyrosAdventure;
		if (id < 200) return Game::Giants;
		if (id < 207) return Game::SpyrosAdventure; // Anvil Rain .. Winged Boots
		if (id < 210) return Game::Giants;          // Sparx, Dragonfire Cannon, Scorpion Striker
		if (id < 300) return Game::TrapTeam;        // traps and Trap Team magic items
		if (id < 305) return Game::SpyrosAdventure; // Dragon's Peak .. Volcanic Vault
		if (id < 400) return Game::TrapTeam;        // Mirror of Mystery .. Midnight Museum
		if (id < 450) return Game::SpyrosAdventure; // Legendary re-releases of Spyro's Adventure cores
		if (id < 600) return Game::TrapTeam;
		if (id < 700) return Game::Imaginators;
		if (id >= 1000 && id < 3300) return id >= 3220 ? Game::SuperChargers : Game::SwapForce;
		if (id >= 3300 && id < 3400) return Game::SwapForce;
		if (id >= 3400 && id < 3600) return Game::SuperChargers;
		// Unknown range: fall back to the release-year code in the variant.
		switch (variant >> 12)
		{
		case 1: return Game::Giants;
		case 2: return Game::SwapForce;
		case 3: return Game::TrapTeam;
		case 4: return Game::SuperChargers;
		case 5: return Game::Imaginators;
		default: return Game::Unknown;
		}
	}

	Element ElementFromId(uint16_t id)
	{
		static constexpr Element kTrapElements[] = {Element::Magic, Element::Water, Element::Air, Element::Undead,
													Element::Tech, Element::Fire, Element::Earth, Element::Life,
													Element::Dark, Element::Light, Element::Kaos};
		if (id >= 210 && id <= 220)
			return kTrapElements[id - 210];
		// Creation Crystals follow the same element order (680 Magic .. 689 Light). Verified
		// against 196 real crystal dumps sorted by element and portalsync's figure details.
		if (id >= 680 && id <= 689)
			return kTrapElements[id - 680];
		return Element::Unknown;
	}

	std::optional<uint16_t> SwapForcePartner(uint16_t id)
	{
		if (id >= 1000 && id < 2000)
			return uint16_t(id + 1000);
		if (id >= 2000 && id < 3000)
			return uint16_t(id - 1000);
		return std::nullopt;
	}

	// ----- crypto ----------------------------------------------------------------------

	void Md5(const void* data, size_t length, uint8_t digest[16])
	{
		MD5_CTX ctx;
		MD5_Init(&ctx);
		MD5_Update(&ctx, data, (unsigned long)length);
		MD5_Final(digest, &ctx);
	}

	void Aes128EncryptBlock(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
	{
		const auto& t = Tables();
		uint8_t rk[176];
		ExpandKey(key, rk);
		uint8_t s[16];
		std::memcpy(s, in, 16);
		AddRoundKey(s, rk);
		for (int round = 1; round <= 10; round++)
		{
			uint8_t n[16];
			for (int c = 0; c < 4; c++)
				for (int r = 0; r < 4; r++)
					n[c * 4 + r] = t.sbox[s[((c + r) % 4) * 4 + r]]; // SubBytes + ShiftRows
			if (round != 10)
			{
				for (int c = 0; c < 4; c++)
				{
					uint8_t* a = n + c * 4;
					const uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
					a[0] = uint8_t(XTime(a0) ^ (XTime(a1) ^ a1) ^ a2 ^ a3);
					a[1] = uint8_t(a0 ^ XTime(a1) ^ (XTime(a2) ^ a2) ^ a3);
					a[2] = uint8_t(a0 ^ a1 ^ XTime(a2) ^ (XTime(a3) ^ a3));
					a[3] = uint8_t((XTime(a0) ^ a0) ^ a1 ^ a2 ^ XTime(a3));
				}
			}
			std::memcpy(s, n, 16);
			AddRoundKey(s, rk + round * 16);
		}
		std::memcpy(out, s, 16);
	}

	void Aes128DecryptBlock(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
	{
		const auto& t = Tables();
		uint8_t rk[176];
		ExpandKey(key, rk);
		uint8_t s[16];
		std::memcpy(s, in, 16);
		AddRoundKey(s, rk + 160);
		for (int round = 9; round >= 0; round--)
		{
			uint8_t n[16];
			for (int c = 0; c < 4; c++)
				for (int r = 0; r < 4; r++)
					n[((c + r) % 4) * 4 + r] = t.inv[s[c * 4 + r]]; // InvShiftRows + InvSubBytes
			AddRoundKey(n, rk + round * 16);
			if (round != 0)
			{
				for (int c = 0; c < 4; c++)
				{
					uint8_t* a = n + c * 4;
					const uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
					a[0] = uint8_t(GfMul(a0, 14) ^ GfMul(a1, 11) ^ GfMul(a2, 13) ^ GfMul(a3, 9));
					a[1] = uint8_t(GfMul(a0, 9) ^ GfMul(a1, 14) ^ GfMul(a2, 11) ^ GfMul(a3, 13));
					a[2] = uint8_t(GfMul(a0, 13) ^ GfMul(a1, 9) ^ GfMul(a2, 14) ^ GfMul(a3, 11));
					a[3] = uint8_t(GfMul(a0, 11) ^ GfMul(a1, 13) ^ GfMul(a2, 9) ^ GfMul(a3, 14));
				}
			}
			std::memcpy(s, n, 16);
		}
		std::memcpy(out, s, 16);
	}

	bool IsSectorTrailer(size_t block) { return block % 4 == 3; }

	bool IsEncryptedBlock(size_t block) { return block >= 8 && block < kBlockCount && !IsSectorTrailer(block); }

	void BlockKey(const uint8_t* figure, size_t block, uint8_t keyOut[16])
	{
		uint8_t input[0x20 + 1 + 53];
		static_assert(sizeof(input) == 0x56, "hash input must be 0x56 bytes");
		std::memcpy(input, figure, 0x20);
		input[0x20] = uint8_t(block);
		std::memcpy(input + 0x21, kHashConstant, 53);
		Md5(input, sizeof(input), keyOut);
	}

	FigureData Decrypt(const FigureData& encrypted)
	{
		FigureData out = encrypted;
		for (size_t block = 0; block < kBlockCount; block++)
		{
			const uint8_t* src = encrypted.data() + block * kBlockSize;
			if (!IsEncryptedBlock(block) || AllZero(src, kBlockSize))
				continue;
			uint8_t key[16];
			BlockKey(encrypted.data(), block, key);
			Aes128DecryptBlock(key, src, out.data() + block * kBlockSize);
		}
		return out;
	}

	FigureData Encrypt(const FigureData& plain)
	{
		FigureData out = plain;
		for (size_t block = 0; block < kBlockCount; block++)
		{
			const uint8_t* src = plain.data() + block * kBlockSize;
			if (!IsEncryptedBlock(block) || AllZero(src, kBlockSize))
				continue;
			uint8_t key[16];
			BlockKey(plain.data(), block, key);
			Aes128EncryptBlock(key, src, out.data() + block * kBlockSize);
		}
		return out;
	}

	// ----- save areas ------------------------------------------------------------------

	size_t StructToRaw(size_t areaBase, size_t st)
	{
		const size_t blk = st / kBlockSize;
		const size_t off = st % kBlockSize;
		return areaBase + (blk + blk / 3) * kBlockSize + off;
	}

	namespace
	{
		ChecksumState Check(uint16_t stored, uint16_t computed)
		{
			return stored == computed ? ChecksumState::Valid : ChecksumState::Invalid;
		}

		AreaReport InspectArea(const FigureData& d, size_t a, Kind kind)
		{
			AreaReport r;
			r.used = !AllZero(d.data() + a, kBlockSize);
			if (!r.used)
				return r;
			r.counter = d[a + 0x09];

			// Type 1: area bytes 0x00-0x0D followed by 05 00, stored at +0x0E.
			uint8_t t1[0x10];
			std::memcpy(t1, d.data() + a, 0x0E);
			t1[0x0E] = 0x05;
			t1[0x0F] = 0x00;
			r.type1 = Check(ReadLE16(d.data() + a + 0x0E), Crc16(t1, sizeof(t1)));

			// Type 2: raw +0x10..+0x30 and +0x40..+0x50 (trailer skipped), stored at +0x0C.
			uint8_t t2[0x30];
			std::memcpy(t2, d.data() + a + 0x10, 0x20);
			std::memcpy(t2 + 0x20, d.data() + a + 0x40, 0x10);
			r.type2 = Check(ReadLE16(d.data() + a + 0x0C), Crc16(t2, sizeof(t2)));

			// Type 3, stored at +0x0A.
			const uint16_t stored3 = ReadLE16(d.data() + a + 0x0A);
			if (kind == Kind::Trap)
			{
				// Every villain slot: 0x110 struct bytes from struct 0x40.
				std::vector<uint8_t> t3(0x110);
				for (size_t i = 0; i < t3.size(); i++)
					t3[i] = d[StructToRaw(a, 0x40 + i)];
				r.type3 = Check(stored3, Crc16(t3.data(), t3.size()));
			}
			else if (kind == Kind::CreationCrystal)
			{
				// portalsync: crystals use another layout for this block; not verified.
				r.type3 = ChecksumState::NotChecked;
			}
			else
			{
				std::vector<uint8_t> t3(0x110, 0);
				std::memcpy(t3.data(), d.data() + a + 0x50, 0x20);
				std::memcpy(t3.data() + 0x20, d.data() + a + 0x80, 0x10);
				r.type3 = Check(stored3, Crc16(t3.data(), t3.size()));
			}
			return r;
		}
	} // namespace

	Report Inspect(const FigureData& encrypted)
	{
		Report rep;
		rep.header = ParseHeader(encrypted.data());
		rep.kind = ClassifyKind(rep.header.figureId);
		rep.game = GameForFigure(rep.header.figureId, rep.header.variant);
		rep.element = ElementFromId(rep.header.figureId);
		rep.swapPartner = SwapForcePartner(rep.header.figureId);

		if (!rep.header.crcValid())
			rep.warnings.push_back("Header checksum does not match. The game may not recognize this figure.");
		if (rep.header.errorByte != 0)
			rep.warnings.push_back("Header error byte is set. The game may reject this figure.");

		const FigureData d = Decrypt(encrypted);
		for (int i = 0; i < 2; i++)
			rep.areas[i] = InspectArea(d, kAreaBase[i], rep.kind);

		const bool used0 = rep.areas[0].used, used1 = rep.areas[1].used;
		if (used0 && used1)
		{
			// The newer copy's counter is one higher, wrapping at 255.
			const uint8_t diff = uint8_t(rep.areas[0].counter - rep.areas[1].counter);
			rep.activeArea = (diff != 0 && diff < 0x80) ? 0 : 1;
		}
		else if (used0)
			rep.activeArea = 0;
		else if (used1)
			rep.activeArea = 1;

		if (rep.activeArea >= 0)
		{
			const AreaReport& a = rep.areas[rep.activeArea];
			if (a.type1 == ChecksumState::Invalid || a.type2 == ChecksumState::Invalid || a.type3 == ChecksumState::Invalid)
			{
				const AreaReport& other = rep.areas[1 - rep.activeArea];
				const bool otherOk = other.used && other.type1 == ChecksumState::Valid && other.type2 == ChecksumState::Valid;
				rep.warnings.push_back(otherOk ? "The newest save copy fails its checksum; the game should fall back to the older copy."
											   : "Save data fails its checksum. Progress on this figure may be lost or reset by the game.");
			}
		}

		if (rep.kind == Kind::Trap && rep.activeArea >= 0)
		{
			const size_t a = kAreaBase[rep.activeArea];
			rep.villainCount = d[StructToRaw(a, 0x01)];
			const size_t slots = std::min<size_t>(rep.villainCount, 6);
			for (size_t k = 0; k < slots; k++)
			{
				const size_t st = 0x10 + k * 0x30;
				Villain v;
				v.id = d[StructToRaw(a, st)];
				v.evolved = d[StructToRaw(a, st + 1)] != 0;
				v.hat = d[StructToRaw(a, st + 2)];
				v.trinket = d[StructToRaw(a, st + 3)];
				rep.villains.push_back(v);
			}
		}
		return rep;
	}

	std::string ValidateForLoad(const std::vector<uint8_t>& bytes, std::vector<std::string>* warnings)
	{
		if (bytes.size() < kFigureSize)
			return "The file is " + std::to_string(bytes.size()) + " bytes; a Skylanders figure dump is 1024 bytes.";
		if (AllZero(bytes.data(), kFigureSize))
			return "The file is empty (all zero bytes) and is not a figure dump.";
		if (warnings)
		{
			if (bytes.size() > kFigureSize)
				warnings->push_back("The file is larger than 1024 bytes. Only the first 1024 bytes are used and saved; the original file is kept in Backups.");
			FigureData f;
			std::copy_n(bytes.begin(), kFigureSize, f.begin());
			for (auto& w : Inspect(f).warnings)
				warnings->push_back(w);
		}
		return {};
	}

	FigureData MakeBlank(uint16_t figureId, uint16_t variant, uint32_t uid)
	{
		FigureData d{};
		// Sector trailers' access bytes, exactly as Cemu's CreateSkylander writes them.
		const uint8_t first[4] = {0x0F, 0x0F, 0x0F, 0x69};
		const uint8_t other[4] = {0x7F, 0x0F, 0x08, 0x69};
		std::memcpy(&d[0x36], first, 4);
		for (size_t sector = 1; sector < 0x10; sector++)
			std::memcpy(&d[sector * 0x40 + 0x36], other, 4);
		d[0] = uint8_t(uid);
		d[1] = uint8_t(uid >> 8);
		d[2] = uint8_t(uid >> 16);
		d[3] = uint8_t(uid >> 24);
		d[4] = uint8_t(d[0] ^ d[1] ^ d[2] ^ d[3]); // BCC
		d[5] = 0x81;
		d[6] = 0x01;
		d[7] = 0x0F;
		WriteLE16(&d[0x10], figureId);
		WriteLE16(&d[0x1C], variant);
		FixHeaderCrc(d.data());
		return d;
	}

	// ----- persistence -----------------------------------------------------------------

	bool AtomicWrite(const stdfs::path& path, const uint8_t* data, size_t size, std::string* error)
	{
		const stdfs::path tmp = TempPathFor(path);
		{
			std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
			if (!out)
			{
				if (error)
					*error = "Cannot create " + tmp.filename().string();
				return false;
			}
			out.write(reinterpret_cast<const char*>(data), std::streamsize(size));
			out.flush();
			if (!out)
			{
				if (error)
					*error = "Writing " + tmp.filename().string() + " failed (disk full?)";
				out.close();
				std::error_code ec;
				stdfs::remove(tmp, ec);
				return false;
			}
		}
		// rename(2) replaces the destination atomically on iOS/POSIX; MSVC's STL uses
		// MoveFileExW(MOVEFILE_REPLACE_EXISTING).
		std::error_code ec;
		stdfs::rename(tmp, path, ec);
		if (ec)
		{
			if (error)
				*error = "Replacing " + path.filename().string() + " failed: " + ec.message();
			return false;
		}
		return true;
	}

	std::string RecoverInterruptedWrite(const stdfs::path& path)
	{
		return RecoverInterruptedWrite(path, kFigureSize, [](const std::vector<uint8_t>& b) {
			return ParseHeader(b.data()).crcValid();
		}, 8);
	}

	std::string RecoverInterruptedWrite(const stdfs::path& path, size_t expectedSize,
										bool (*isComplete)(const std::vector<uint8_t>&), size_t identityBytes)
	{
		const stdfs::path tmp = TempPathFor(path);
		std::error_code ec;
		if (!stdfs::exists(tmp, ec))
			return {};

		std::vector<uint8_t> pending, current;
		const bool pendingOk = ReadFile(tmp, pending) && pending.size() == expectedSize && isComplete(pending);
		const bool currentOk = ReadFile(path, current) && current.size() >= expectedSize;

		// The rename never happened. Promote the pending copy only when it is a complete,
		// self-consistent copy of the same physical figure (or the original is gone).
		const bool sameFigure = currentOk && pendingOk &&
								std::equal(pending.begin(), pending.begin() + identityBytes, current.begin());
		if (pendingOk && (!currentOk || sameFigure))
		{
			if (currentOk)
				BackupFigure(path, "before recovery", 10, nullptr);
			stdfs::rename(tmp, path, ec);
			if (!ec)
				return "Finished saving changes that were interrupted last time.";
		}
		stdfs::remove(tmp, ec);
		return currentOk ? std::string{} : "The figure file was damaged and could not be recovered. Restore it from Backups.";
	}

	stdfs::path BackupDirectory(const stdfs::path& figurePath)
	{
		return figurePath.parent_path() / "Backups";
	}

	stdfs::path BackupFigure(const stdfs::path& figurePath, const std::string& reason, size_t keep, std::string* error)
	{
		std::vector<uint8_t> bytes;
		if (!ReadFile(figurePath, bytes) || bytes.empty())
		{
			if (error)
				*error = "Cannot read the figure file to back it up.";
			return {};
		}
		const stdfs::path dir = BackupDirectory(figurePath);
		std::error_code ec;
		stdfs::create_directories(dir, ec);
		if (ec)
		{
			if (error)
				*error = "Cannot create the Backups folder: " + ec.message();
			return {};
		}

		const std::string stem = figurePath.stem().string();
		const std::string ext = figurePath.extension().string().empty() ? ".sky" : figurePath.extension().string();

		const stdfs::path original = dir / (stem + " - original" + ext);
		if (!stdfs::exists(original, ec))
		{
			if (!AtomicWrite(original, bytes.data(), bytes.size(), error))
				return {};
			return original;
		}

		// Timestamped backups: "<stem> - YYYY-MM-DD HH.MM.SS <reason><ext>"; sortable by name.
		const std::string prefix = stem + " - ";
		std::vector<stdfs::path> existing;
		for (const auto& entry : stdfs::directory_iterator(dir, ec))
		{
			const std::string name = entry.path().filename().string();
			if (name.rfind(prefix, 0) == 0 && name.size() > prefix.size() && std::isdigit((unsigned char)name[prefix.size()]))
				existing.push_back(entry.path());
		}
		std::sort(existing.begin(), existing.end());

		std::vector<uint8_t> newest;
		const stdfs::path& compareTo = existing.empty() ? original : existing.back();
		if (ReadFile(compareTo, newest) && newest == bytes)
			return {}; // nothing changed since the last backup

		// "<stem> - 2026-11-30 14.05.09.001 loaded.sky": the zero-padded sequence keeps
		// same-second backups in creation order when sorted by name.
		const std::string stamp = prefix + Timestamp();
		const std::string suffix = (reason.empty() ? std::string{} : " " + SanitizeComponent(reason)) + ext;
		stdfs::path target;
		for (int n = 1; n < 1000; n++)
		{
			char seq[8];
			std::snprintf(seq, sizeof(seq), ".%03d", n);
			target = dir / (stamp + seq + suffix);
			bool taken = stdfs::exists(target, ec);
			for (const auto& p : existing)
				taken = taken || p.filename().string().rfind(stamp + seq, 0) == 0;
			if (!taken)
				break;
		}
		if (!AtomicWrite(target, bytes.data(), bytes.size(), error))
			return {};
		existing.push_back(target);

		while (keep > 0 && existing.size() > keep)
		{
			stdfs::remove(existing.front(), ec);
			existing.erase(existing.begin());
		}
		return target;
	}
} // namespace nsyshid::skyfigure
