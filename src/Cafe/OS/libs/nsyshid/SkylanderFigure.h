#pragma once

// Skylanders figure (.sky) format support: identification, decryption, checksum
// diagnostics, Trap Team villain storage and safe on-disk persistence.
//
// Deliberately free of Cemu headers (only the standard library and the public-domain MD5
// in util/crypto) so it compiles stand-alone for the unit tests in
// tests/skylanders/SkylanderFigureTests.cpp.
//
// Format facts come from public community documentation, cross-checked between sources:
//  - header (UID 0x00, figure ID 0x10, error byte 0x13, trading card 0x14, variant 0x1C,
//    CRC16-CCITT over 0x00-0x1D stored at 0x1E): Cemu's CreateSkylander, Dolphin's
//    SkylanderCrypto, portalsync docs/FIGURE_FORMAT.md.
//  - encryption (AES-128-ECB, key = MD5(blocks 0-1 || block index || 53-byte constant),
//    blocks 8-63 minus sector trailers and all-zero blocks): portalsync FIGURE_FORMAT.md.
//  - save areas, checksum types 1/2/3/6 and the trap villain layout: portalsync
//    FIGURE_FORMAT.md / figure.py (GPL-2.0; facts reimplemented here, no code copied).
// Fields portalsync itself marks as unverified (Creation Crystal element, crystal
// creation data) are NOT decoded here.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace nsyshid::skyfigure
{
	constexpr size_t kBlockSize = 0x10;
	constexpr size_t kBlockCount = 0x40;
	constexpr size_t kFigureSize = kBlockSize * kBlockCount; // 1024
	using FigureData = std::array<uint8_t, kFigureSize>;

	enum class Kind : uint8_t
	{
		Unknown,
		Character,     // Spyro's Adventure / Giants / Swap Force (non-swapping) / Trap Team / SuperChargers cores
		SwapForceBottom,
		SwapForceTop,
		Mini,          // Trap Team sidekicks 500-599
		Trap,          // Trap Team traps 210-220
		MagicItem,
		AdventurePack,
		Vehicle,       // SuperChargers 3220-3299
		Trophy,        // SuperChargers racing trophies 3500+
		Sensei,        // Imaginators 600-679
		CreationCrystal, // Imaginators 680-699
	};

	enum class Game : uint8_t
	{
		Unknown,
		SpyrosAdventure,
		Giants,
		SwapForce,
		TrapTeam,
		SuperChargers,
		Imaginators,
	};

	enum class Element : uint8_t
	{
		Unknown,
		Magic,
		Water,
		Air,
		Undead,
		Tech,
		Fire,
		Earth,
		Life,
		Dark,
		Light,
		Kaos,
	};

	const char* KindName(Kind kind);
	const char* KindKey(Kind kind); // stable ASCII key for the bridge ("trap", "crystal", ...)
	const char* GameName(Game game);
	const char* GameKey(Game game);
	const char* ElementName(Element element);

	// CRC16-CCITT (poly 0x1021, MSB first, no reflection, no final XOR).
	uint16_t Crc16(const uint8_t* data, size_t length, uint16_t init = 0xFFFF);

	struct Header
	{
		uint32_t uid = 0;           // bytes 0-3, little-endian, as Cemu's portal reads it
		uint16_t figureId = 0;      // 0x10
		uint8_t errorByte = 0;      // 0x13, must be 0 or the game rejects the toy
		uint64_t tradingCard = 0;   // 0x14, 8 bytes
		uint16_t variant = 0;       // 0x1C
		uint16_t storedCrc = 0;     // 0x1E
		uint16_t computedCrc = 0;
		bool crcValid() const { return storedCrc == computedCrc; }
		uint8_t yearCode() const { return uint8_t(variant >> 12); }
		bool isLightCore() const { return (variant >> 9) & 1; }
	};

	Header ParseHeader(const uint8_t* figure);
	void FixHeaderCrc(uint8_t* figure);

	Kind ClassifyKind(uint16_t figureId);
	Game GameForFigure(uint16_t figureId, uint16_t variant);
	// Only where the element is encoded in the ID itself (Trap Team traps). Characters'
	// elements are not stored in figure data and are not guessed.
	Element ElementFromId(uint16_t figureId);
	// Swap Force halves pair bottom N with top N + 1000 (same variant).
	std::optional<uint16_t> SwapForcePartner(uint16_t figureId);

	// ----- encryption ------------------------------------------------------------------
	bool IsSectorTrailer(size_t block);
	bool IsEncryptedBlock(size_t block); // 8..63 and not a sector trailer
	void BlockKey(const uint8_t* figure, size_t block, uint8_t keyOut[16]);
	// Whole-figure transforms. All-zero blocks are left untouched (the game never
	// encrypts an unused block).
	FigureData Decrypt(const FigureData& encrypted);
	FigureData Encrypt(const FigureData& plain);

	// Exposed for the unit tests (FIPS-197 vector).
	void Aes128EncryptBlock(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
	void Aes128DecryptBlock(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
	void Md5(const void* data, size_t length, uint8_t digestOut[16]);

	// ----- save areas ------------------------------------------------------------------
	constexpr size_t kAreaBase[2] = {0x080, 0x240};
	// "Struct" offset (the game's logical record, trailers skipped) -> raw file offset.
	size_t StructToRaw(size_t areaBase, size_t structOffset);

	enum class ChecksumState : uint8_t
	{
		Empty,      // area unused
		Valid,
		Invalid,
		NotChecked, // layout not verified for this kind (Creation Crystal type 3/6)
	};

	struct AreaReport
	{
		bool used = false;
		uint8_t counter = 0; // struct 0x09
		ChecksumState type1 = ChecksumState::Empty;
		ChecksumState type2 = ChecksumState::Empty;
		ChecksumState type3 = ChecksumState::Empty;
	};

	struct Villain
	{
		uint8_t id = 0;
		bool evolved = false;
		uint8_t hat = 0;
		uint8_t trinket = 0;
	};

	const char* VillainName(uint8_t villainId); // nullptr if unknown

	struct Report
	{
		Header header;
		Kind kind = Kind::Unknown;
		Game game = Game::Unknown;
		Element element = Element::Unknown;
		std::array<AreaReport, 2> areas{};
		int activeArea = -1; // newest used main area, -1 if none (factory-fresh figure)
		bool blank() const { return activeArea < 0; }
		std::vector<Villain> villains; // traps only; [0] is the villain currently in the trap
		uint8_t villainCount = 0;      // struct 0x01 as stored (before the 6-slot cap)
		std::optional<uint16_t> swapPartner;
		std::vector<std::string> warnings;
	};

	// Inspects a figure in its on-disk (encrypted) form.
	Report Inspect(const FigureData& encrypted);

	// Load-time validation. Hard errors (returned) block loading; soft problems go to
	// `warnings` and are only shown to the user.
	std::string ValidateForLoad(const std::vector<uint8_t>& fileBytes, std::vector<std::string>* warnings);

	// Builds a factory-blank figure (what Cemu's CreateSkylander writes, plus the
	// trading-card ID left zero). Exposed so tests and the library share one builder.
	FigureData MakeBlank(uint16_t figureId, uint16_t variant, uint32_t uid);

	// ----- persistence -----------------------------------------------------------------
	// Writes `data` to `path` atomically: <path>.muffin-tmp is written and flushed, then
	// renamed over `path`. A crash leaves either the old or the new file, never a mix.
	bool AtomicWrite(const std::filesystem::path& path, const uint8_t* data, size_t size, std::string* error);

	// If a previous AtomicWrite was interrupted, finishes or discards it. Returns a short
	// human-readable note when it changed anything, empty otherwise.
	std::string RecoverInterruptedWrite(const std::filesystem::path& path);
	// Format-independent form: the pending copy is promoted only if it is exactly
	// `expectedSize` bytes, `isComplete` accepts it, and its first `identityBytes` bytes
	// (the tag UID) match the current file. Used for Disney Infinity figures.
	std::string RecoverInterruptedWrite(const std::filesystem::path& path, size_t expectedSize,
										bool (*isComplete)(const std::vector<uint8_t>&), size_t identityBytes);

	// <figure folder>/Backups/
	std::filesystem::path BackupDirectory(const std::filesystem::path& figurePath);

	// Copies the figure into its Backups folder. The very first backup of a figure is also
	// kept forever as "<name> - original.sky". Identical consecutive backups are skipped.
	// Keeps at most `keep` timestamped backups (oldest removed first; the original is never
	// pruned). Returns the backup path, or empty on failure / when skipped as a duplicate.
	std::filesystem::path BackupFigure(const std::filesystem::path& figurePath, const std::string& reason,
									   size_t keep, std::string* error);
} // namespace nsyshid::skyfigure
