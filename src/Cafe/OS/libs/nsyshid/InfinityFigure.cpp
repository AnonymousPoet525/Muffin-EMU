#include "InfinityFigure.h"
#include "SkylanderFigure.h" // only for the shared, FIPS-197-tested AES-128 block functions

#include <cstring>

namespace nsyshid::inffigure
{
	namespace
	{
		// Same 31 bytes InfinityUSB uses: 16 fixed bytes then "(c) Disney 2013".
		constexpr uint8_t kSha1Constant[31] = {0xAF, 0x62, 0xD2, 0xEC, 0x04, 0x91, 0x96, 0x8C, 0xC5, 0x2A, 0x1A,
											   0x71, 0x65, 0xF8, 0x65, 0xFE, 0x28, 0x63, 0x29, 0x20, 0x44, 0x69,
											   0x73, 0x6e, 0x65, 0x79, 0x20, 0x32, 0x30, 0x31, 0x33};

		uint32_t Rol(uint32_t v, int s) { return (v << s) | (v >> (32 - s)); }
	} // namespace

	const char* KindName(Kind kind)
	{
		switch (kind)
		{
		case Kind::Character: return "Character";
		case Kind::PlaySet: return "Play Set piece";
		case Kind::RoundDisc: return "Power Disc (round)";
		case Kind::HexDisc: return "Power Disc (hexagonal)";
		default: return "Unknown";
		}
	}

	const char* KindKey(Kind kind)
	{
		switch (kind)
		{
		case Kind::Character: return "character";
		case Kind::PlaySet: return "playset";
		case Kind::RoundDisc: return "roundDisc";
		case Kind::HexDisc: return "hexDisc";
		default: return "unknown";
		}
	}

	// Number ranges are the ones Cemu's figure creator and this app's slot rules already use
	// (IOSEmulatedDevices.cpp InfinityFigureFitsSlot): characters below 2,000,000, play sets
	// 2,000,000-2,999,999, round discs 3,000,000-3,999,999, hexagonal discs 4,000,000+.
	Kind ClassifyNumber(uint32_t n)
	{
		if (n == 0)
			return Kind::Unknown;
		if (n < 2000000)
			return Kind::Character;
		if (n < 3000000)
			return Kind::PlaySet;
		if (n < 4000000)
			return Kind::RoundDisc;
		if (n < 5000000)
			return Kind::HexDisc;
		return Kind::Unknown;
	}

	bool FitsSlot(uint32_t n, int slot)
	{
		switch (ClassifyNumber(n))
		{
		case Kind::Character: return slot == 3 || slot == 6;
		case Kind::PlaySet: return slot == 0;
		case Kind::HexDisc: return slot >= 0 && slot <= 2;
		case Kind::RoundDisc: return slot == 4 || slot == 5 || slot == 7 || slot == 8;
		default: return false;
		}
	}

	void Sha1(const void* data, size_t length, uint8_t out[20])
	{
		uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
		std::vector<uint8_t> msg(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + length);
		const uint64_t bits = uint64_t(length) * 8;
		msg.push_back(0x80);
		while (msg.size() % 64 != 56)
			msg.push_back(0);
		for (int i = 7; i >= 0; i--)
			msg.push_back(uint8_t(bits >> (i * 8)));

		for (size_t chunk = 0; chunk < msg.size(); chunk += 64)
		{
			uint32_t w[80];
			for (int i = 0; i < 16; i++)
				w[i] = uint32_t(msg[chunk + i * 4]) << 24 | uint32_t(msg[chunk + i * 4 + 1]) << 16 |
					   uint32_t(msg[chunk + i * 4 + 2]) << 8 | msg[chunk + i * 4 + 3];
			for (int i = 16; i < 80; i++)
				w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
			uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
			for (int i = 0; i < 80; i++)
			{
				uint32_t f, k;
				if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
				else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
				else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
				else { f = b ^ c ^ d; k = 0xCA62C1D6; }
				const uint32_t t = Rol(a, 5) + f + e + k + w[i];
				e = d;
				d = c;
				c = Rol(b, 30);
				b = a;
				a = t;
			}
			h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
		}
		for (int i = 0; i < 5; i++)
			for (int j = 0; j < 4; j++)
				out[i * 4 + j] = uint8_t(h[i] >> (24 - j * 8));
	}

	std::array<uint8_t, 16> FigureKey(const uint8_t* figure)
	{
		uint8_t input[31 + 7];
		std::memcpy(input, kSha1Constant, 31);
		std::memcpy(input + 31, figure, 7);
		uint8_t digest[20];
		Sha1(input, sizeof(input), digest);
		// The first 16 digest bytes, each 4-byte word reversed (InfinityUSB::GenerateInfinityFigureKey).
		std::array<uint8_t, 16> key{};
		for (int word = 0; word < 4; word++)
			for (int b = 0; b < 4; b++)
				key[word * 4 + b] = digest[word * 4 + (3 - b)];
		return key;
	}

	uint32_t BlockCrc32(const uint8_t* block)
	{
		// Reflected CRC-32 (poly 0xEDB88320), initial value 0 and no final XOR, over 12 bytes.
		uint32_t crc = 0;
		for (int i = 0; i < 12; i++)
		{
			crc ^= block[i];
			for (int bit = 0; bit < 8; bit++)
				crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
		}
		return crc;
	}

	Identity Identify(const std::vector<uint8_t>& bytes)
	{
		Identity id;
		if (bytes.size() != kFigureSize)
		{
			id.error = "The file is " + std::to_string(bytes.size()) + " bytes; a Disney Infinity figure dump is 320 bytes.";
			return id;
		}
		bool allZero = true;
		for (uint8_t b : bytes)
			allZero = allZero && b == 0;
		if (allZero)
		{
			id.error = "The file is empty (all zero bytes).";
			return id;
		}
		const auto key = FigureKey(bytes.data());
		skyfigure::Aes128DecryptBlock(key.data(), bytes.data() + kBlockSize, id.block1.data());
		id.number = uint32_t(id.block1[1]) << 16 | uint32_t(id.block1[2]) << 8 | id.block1[3];
		id.storedCrc = uint32_t(id.block1[12]) << 24 | uint32_t(id.block1[13]) << 16 | uint32_t(id.block1[14]) << 8 |
					   id.block1[15];
		id.computedCrc = BlockCrc32(id.block1.data());
		id.kind = ClassifyNumber(id.number);
		if (id.storedCrc != id.computedCrc)
		{
			id.error = "This doesn't look like a Disney Infinity figure: its identity block fails its checksum.";
			return id;
		}
		id.ok = true;
		return id;
	}

	std::array<uint8_t, 16> EncryptBlock1(const uint8_t* figure, const std::array<uint8_t, 16>& plain)
	{
		std::array<uint8_t, 16> out{};
		const auto key = FigureKey(figure);
		skyfigure::Aes128EncryptBlock(key.data(), plain.data(), out.data());
		return out;
	}
} // namespace nsyshid::inffigure
