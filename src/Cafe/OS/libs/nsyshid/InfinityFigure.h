#pragma once

// Disney Infinity figure (.bin, 320 bytes = 20 blocks of 16) identification. Kept
// completely separate from the Skylanders code: a Disney Infinity file is never handed to
// the Skylanders parser, or the other way round.
//
// The figure number lives in block 1, AES-128-ECB encrypted with a key derived from the
// SHA-1 of a constant followed by the first 7 bytes (the tag UID) - exactly what
// InfinityUSB::LoadFigure does. Block 1 carries a CRC32 of its first 12 bytes, which lets
// us confirm the decryption (and so the file) is genuine before loading it.
//
// No Cemu headers, so the unit tests can build it stand-alone.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nsyshid::inffigure
{
	constexpr size_t kBlockSize = 0x10;
	constexpr size_t kBlockCount = 0x14;
	constexpr size_t kFigureSize = kBlockSize * kBlockCount; // 320

	// Where a figure physically sits on the Infinity Base. Matches the 9 positions
	// InfinityUSB keeps (0-2 hexagon pad, 3-5 player one, 6-8 player two).
	enum class Kind : uint8_t
	{
		Unknown,
		Character,    // player pads, positions 3 and 6
		PlaySet,      // play set pieces and Toy Box game discs: hexagon, position 0
		RoundDisc,    // circular power discs (abilities, costumes, team-ups): under a character, 4-5 / 7-8
		HexDisc,      // hexagonal power discs (toys, vehicles, terrain, sky): hexagon, 0-2
	};

	const char* KindName(Kind kind);
	const char* KindKey(Kind kind);

	Kind ClassifyNumber(uint32_t figureNumber);
	// True if a figure of this number may go in UI/base position `slot` (0-8).
	bool FitsSlot(uint32_t figureNumber, int slot);

	void Sha1(const void* data, size_t length, uint8_t digestOut[20]);
	std::array<uint8_t, 16> FigureKey(const uint8_t* figure); // from the first 7 bytes
	uint32_t BlockCrc32(const uint8_t* block12);               // Cemu's InfinityCRC32

	struct Identity
	{
		bool ok = false;          // file is 320 bytes and block 1 decrypts with a valid CRC
		uint32_t number = 0;      // figure number (24 bits)
		uint32_t storedCrc = 0;
		uint32_t computedCrc = 0;
		std::array<uint8_t, 16> block1{}; // decrypted
		Kind kind = Kind::Unknown;
		std::string error;
	};

	Identity Identify(const std::vector<uint8_t>& fileBytes);

	// Builds block 1 for a figure (used by tests to make synthetic fixtures). Mirrors
	// InfinityUSB::GenerateBlankFigureData's layout without the date bytes.
	std::array<uint8_t, 16> EncryptBlock1(const uint8_t* figure, const std::array<uint8_t, 16>& plain);
} // namespace nsyshid::inffigure
