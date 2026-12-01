// Emulated toy-to-life devices for iOS: Skylanders Portal, Disney Infinity Base, LEGO
// Dimensions Toypad. Ported from the desktop wxWidgets UI's own logic
// (gui/wxgui/EmulatedUSBDevices/EmulatedUSBDeviceFrame.cpp), which already drives the
// exact same nsyshid::g_skyportal/g_infinitybase/g_dimensionstoypad singletons this file
// calls - the emulation itself is not new, only this Documents-file-backed, slot-array
// bookkeeping is. Slot state lives here (not in nsyshid) because the desktop UI keeps
// its own slot->portal-position map too (EmulatedUSBDeviceFrame's m_skySlots/etc); the
// singletons only know about currently-attached figures, not which UI slot each one
// came from.
//
// `device` is a plain int mirrored 1:1 with CemuBridgeUSBDevice in CemuBridge.h
// (0 = Skylanders, 1 = Infinity, 2 = Dimensions) - the same "plain ints across the
// bridge boundary" convention IOSTitleLaunch.cpp uses for CemuBridgeStatus, so this file
// never has to include the Objective-C-compatible bridge header.
#include "Cafe/OS/libs/nsyshid/Skylander.h"
#include "Cafe/OS/libs/nsyshid/SkylanderFigure.h"
#include "Cafe/OS/libs/nsyshid/SkylanderCatalog.h"
#include "Cafe/OS/libs/nsyshid/Infinity.h"
#include "Cafe/OS/libs/nsyshid/InfinityFigure.h"
#include "Cafe/OS/libs/nsyshid/InfinityCatalog.h"
#include "Cafe/OS/libs/nsyshid/Dimensions.h"

#include "Common/FileStream.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace
{
enum : int
{
	kSkylanders = 0,
	kInfinity = 1,
	kDimensions = 2,
};

struct Slot
{
	std::string name;
	fs::path path;
	uint8 portalSlot = 0xFF; // Skylanders only: the physical portal position LoadSkylander picked.
};

std::array<Slot, nsyshid::MAX_SKYLANDERS> s_skylanderSlots;
std::array<Slot, nsyshid::MAX_FIGURES> s_infinitySlots;
std::array<Slot, 7> s_dimensionsSlots;

// UI slot index -> physical toypad pad number, matching EmulatedDevicesView.swift's
// slotLabels ordering (left pad top/bottom-left/bottom-right, center, right pad
// top/bottom-left/bottom-right): pad 1 = center, pad 2 = left, pad 3 = right.
constexpr std::array<uint8, 7> kDimensionsPads = {2, 1, 3, 2, 2, 3, 3};

std::span<Slot> SlotsFor(int device)
{
	switch (device)
	{
	case kSkylanders: return s_skylanderSlots;
	case kInfinity: return s_infinitySlots;
	case kDimensions: return s_dimensionsSlots;
	default: return {};
	}
}

bool ValidSlot(int device, int slot)
{
	auto slots = SlotsFor(device);
	return slot >= 0 && (size_t)slot < slots.size();
}

// Same position restrictions InfinityBaseDevice's own figure creator enforces: slot 0 is
// the play set (or a power disc), slots 1-2 are the other two power discs, slots 3/6 are
// each player's own figure, and slots 4-5/7-8 are that player's two ability pieces.
bool InfinityFigureFitsSlot(uint32 figure, int slot)
{
	if (slot == 0)
		return (figure > 0x1E8480 && figure < 0x2DC6BF) || (figure > 0x3D0900 && figure < 0x4C4B3F);
	if (slot == 1 || slot == 2)
		return figure > 0x3D0900 && figure < 0x4C4B3F;
	if (slot == 3 || slot == 6)
		return figure < 0x1E847F;
	return figure > 0x2DC6C0 && figure < 0x3D08FF;
}
} // namespace

int IOSEmulatedDevices_SlotCount(int device)
{
	return (int)SlotsFor(device).size();
}

std::string IOSEmulatedDevices_SlotNames(int device)
{
	std::ostringstream out;
	auto slots = SlotsFor(device);
	for (size_t i = 0; i < slots.size(); i++)
	{
		if (i != 0)
			out << '\x1E';
		out << slots[i].name;
	}
	return out.str();
}

std::string IOSEmulatedDevices_FigureList(int device, int slot)
{
	std::ostringstream out;
	bool first = true;
	auto add = [&](uint32 id, uint16 variant, const char* name) {
		if (!first)
			out << '\x1E';
		first = false;
		out << id << '\x1F' << variant << '\x1F' << name;
	};
	switch (device)
	{
	case kSkylanders:
		for (const auto& [ids, name] : nsyshid::SkylanderUSB::GetListSkylanders())
			add(ids.first, ids.second, name);
		break;
	case kInfinity:
		for (const auto& [id, info] : nsyshid::InfinityUSB::GetFigureList())
			if (InfinityFigureFitsSlot(id, slot))
				add(id, 0, info.second);
		break;
	case kDimensions:
		for (const auto& [id, name] : nsyshid::DimensionsUSB::GetListMinifigs())
			add(id, 0, name);
		break;
	}
	return out.str();
}

std::string IOSEmulatedDevices_Clear(int device, int slot)
{
	if (!ValidSlot(device, slot))
		return "Invalid figure slot.";
	auto& current = SlotsFor(device)[slot];
	if (current.path.empty())
		return {};
	switch (device)
	{
	case kSkylanders:
		nsyshid::g_skyportal.RemoveSkylander(current.portalSlot);
		break;
	case kInfinity:
		nsyshid::g_infinitybase.RemoveFigure((uint8)slot);
		break;
	case kDimensions:
		nsyshid::g_dimensionstoypad.RemoveFigure(kDimensionsPads[slot], (uint8)slot, true);
		break;
	}
	current = {};
	return {};
}

namespace
{
namespace sky = nsyshid::skyfigure;

// Timestamped backups kept per figure, on top of the permanent "original" copy.
constexpr size_t kSkylanderBackupsToKeep = 10;

bool ReadWholeFile(const fs::path& path, std::vector<uint8_t>& out)
{
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return false;
	out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	return !in.bad();
}

// Cemu's table only lists base variants for many figures, while real dumps carry the
// release-year bits in the variant. Fall back to the base entry, then to the kind.
std::string SkylanderDisplayName(uint16 id, uint16 variant)
{
	const auto list = nsyshid::SkylanderUSB::GetListSkylanders();
	if (auto it = list.find({id, variant}); it != list.end())
		return it->second;
	if (auto it = list.find({id, 0}); it != list.end())
		return it->second;
	switch (sky::ClassifyKind(id))
	{
	case sky::Kind::CreationCrystal: return fmt::format("Creation Crystal #{}", id);
	case sky::Kind::Sensei: return fmt::format("Sensei #{}", id);
	default: return fmt::format("Unknown figure #{} (variant {:04X})", id, variant);
	}
}

std::string Sanitize(std::string s)
{
	for (char& c : s)
		if (c == '\n' || c == '\r' || c == '\x1E' || c == '\x1F')
			c = ' ';
	return s;
}

const char* ChecksumKey(sky::ChecksumState s)
{
	switch (s)
	{
	case sky::ChecksumState::Valid: return "ok";
	case sky::ChecksumState::Invalid: return "bad";
	case sky::ChecksumState::NotChecked: return "unchecked";
	default: return "empty";
	}
}

int SkylanderSlotHolding(const fs::path& path)
{
	for (size_t i = 0; i < s_skylanderSlots.size(); i++)
		if (!s_skylanderSlots[i].path.empty() && s_skylanderSlots[i].path == path)
			return (int)i;
	return -1;
}

std::string LoadSkylanderFigure(int slot, const fs::path& filePath)
{
	// Finish or discard a save that was cut short by a crash last session.
	sky::RecoverInterruptedWrite(filePath);

	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(filePath, bytes))
		return "Unable to open the figure file.";
	std::vector<std::string> warnings; // surfaced by cemu_bridge_skylander_inspect
	if (std::string error = sky::ValidateForLoad(bytes, &warnings); !error.empty())
		return error;

	// Back up before the game gets a chance to write to it. Refuse to load rather than
	// let the game modify a figure we could not back up.
	std::string backupError;
	sky::BackupFigure(filePath, "before play", kSkylanderBackupsToKeep, &backupError);
	if (!backupError.empty())
		return "The figure was not loaded because it could not be backed up first: " + backupError;

	IOSEmulatedDevices_Clear(kSkylanders, slot);
	std::array<uint8, nsyshid::SKY_FIGURE_SIZE> data{};
	std::copy_n(bytes.begin(), data.size(), data.begin());
	const uint8 portalSlot = nsyshid::g_skyportal.LoadSkylander(data.data(), nullptr, filePath);
	if (portalSlot == 0xFF)
		return "The Skylanders portal has no free slots.";

	auto& current = s_skylanderSlots[slot];
	current.portalSlot = portalSlot;
	current.name = SkylanderDisplayName(uint16(data[0x11]) << 8 | data[0x10], uint16(data[0x1D]) << 8 | data[0x1C]);
	current.path = filePath;
	return {};
}

namespace inf = nsyshid::inffigure;

bool InfinityFileComplete(const std::vector<uint8_t>& bytes)
{
	return inf::Identify(bytes).ok;
}

const char* InfinityPositionsText(inf::Kind kind)
{
	switch (kind)
	{
	case inf::Kind::Character: return "Player One or Player Two";
	case inf::Kind::PlaySet: return "Play Set / Power Disc";
	case inf::Kind::HexDisc: return "one of the three hexagon positions (Play Set / Power Disc, Power Disc Two, Power Disc Three)";
	case inf::Kind::RoundDisc: return "a player's ability position";
	default: return "no known position";
	}
}

std::string LoadInfinityFigure(int slot, const fs::path& filePath)
{
	sky::RecoverInterruptedWrite(filePath, inf::kFigureSize, InfinityFileComplete, 7);

	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(filePath, bytes))
		return "Unable to open the figure file.";
	const inf::Identity id = inf::Identify(bytes);
	if (!id.ok)
		return id.error;
	if (!inf::FitsSlot(id.number, slot))
	{
		const std::string name = nsyshid::g_infinitybase.FindFigure(id.number).second;
		return fmt::format("{} is a {} and goes in {}.", name, inf::KindName(id.kind), InfinityPositionsText(id.kind));
	}

	std::string backupError;
	sky::BackupFigure(filePath, "before play", kSkylanderBackupsToKeep, &backupError);
	if (!backupError.empty())
		return "The figure was not loaded because it could not be backed up first: " + backupError;

	IOSEmulatedDevices_Clear(kInfinity, slot);
	std::array<uint8, nsyshid::INF_FIGURE_SIZE> data{};
	std::copy_n(bytes.begin(), data.size(), data.begin());
	const uint32 number = nsyshid::g_infinitybase.LoadFigure(data, nullptr, (uint8)slot, filePath);
	auto& current = s_infinitySlots[slot];
	current.name = nsyshid::g_infinitybase.FindFigure(number).second;
	current.path = filePath;
	return {};
}
} // namespace

std::string IOSEmulatedDevices_Load(int device, int slot, const char* path)
{
	if (!ValidSlot(device, slot))
		return "Invalid figure slot.";
	const fs::path filePath(path ? path : "");

	// A figure file already loaded elsewhere has to be cleared there first - loading it
	// again here would hand the same backing file to two live slots at once.
	for (int other : {kSkylanders, kInfinity, kDimensions})
	{
		auto slots = SlotsFor(other);
		for (size_t i = 0; i < slots.size(); i++)
		{
			if (slots[i].path == filePath)
			{
				if (other == device && (int)i == slot)
					return {};
				return "This figure file is already loaded in another slot. Clear it there first.";
			}
		}
	}

	if (device == kSkylanders)
		return LoadSkylanderFigure(slot, filePath);
	if (device == kInfinity)
		return LoadInfinityFigure(slot, filePath);

	std::unique_ptr<FileStream> file(FileStream::openFile2(filePath, true));
	if (!file)
		return "Unable to open the figure file for reading and writing.";

	// Validate before clearing the current occupant, so a bad import leaves it intact.
	std::array<uint8, nsyshid::SKY_FIGURE_SIZE> data{};
	const size_t size = device == kSkylanders ? nsyshid::SKY_FIGURE_SIZE
		: device == kInfinity ? nsyshid::INF_FIGURE_SIZE
							   : 0x2D * 0x04;
	if (file->readData(data.data(), size) != size)
		return "The figure file is too small for this device.";

	IOSEmulatedDevices_Clear(device, slot);
	auto& current = SlotsFor(device)[slot];
	switch (device)
	{
	case kInfinity:
	{
		std::array<uint8, nsyshid::INF_FIGURE_SIZE> figureData;
		std::copy_n(data.begin(), figureData.size(), figureData.begin());
		const uint32 id = nsyshid::g_infinitybase.LoadFigure(figureData, std::move(file), (uint8)slot);
		current.name = nsyshid::g_infinitybase.FindFigure(id).second;
		break;
	}
	case kDimensions:
	{
		std::array<uint8, 0x2D * 0x04> figureData;
		std::copy_n(data.begin(), figureData.size(), figureData.begin());
		const uint32 id = nsyshid::g_dimensionstoypad.LoadFigure(figureData, std::move(file), kDimensionsPads[slot], (uint8)slot);
		current.name = nsyshid::g_dimensionstoypad.FindFigure(id);
		break;
	}
	}
	current.path = filePath;
	return {};
}

std::string IOSEmulatedDevices_Create(int device, uint32_t figureId, uint16_t variant, const char* path)
{
	const fs::path filePath(path ? path : "");
	std::error_code error;
	if (fs::exists(filePath, error) || error)
		return "The figure file already exists or cannot be accessed.";

	bool created = false;
	switch (device)
	{
	case kSkylanders:
	{
		if (figureId > UINT16_MAX)
			return "Skylander IDs must be between 0 and 65535.";
		// Same layout CreateSkylander writes (tested in tests/skylanders), but written
		// atomically and with a UID that is never all zero.
		std::random_device rd;
		uint32 uid = 0;
		while (uid == 0)
			uid = (uint32(rd()) & 0xFFFF) << 16 | (uint32(rd()) & 0xFFFF);
		const auto blank = nsyshid::skyfigure::MakeBlank((uint16)figureId, variant, uid);
		std::string error;
		created = nsyshid::skyfigure::AtomicWrite(filePath, blank.data(), blank.size(), &error);
		if (!created)
			return "Unable to create the figure file: " + error;
		break;
	}
	case kInfinity:
		// Infinity figures don't take a caller-chosen variant - CreateFigure wants the
		// figure's own series byte, looked up from the same table the picker used.
		created = nsyshid::g_infinitybase.CreateFigure(filePath, figureId, nsyshid::g_infinitybase.FindFigure(figureId).first);
		break;
	case kDimensions:
		if (figureId > UINT16_MAX)
			return "Dimensions IDs must be between 0 and 65535.";
		created = nsyshid::g_dimensionstoypad.CreateFigure(filePath, figureId);
		break;
	}
	return created ? std::string{} : "Unable to create the figure file.";
}

std::string IOSEmulatedDevices_MoveDimensions(int fromSlot, int toSlot)
{
	if (!ValidSlot(kDimensions, fromSlot) || !ValidSlot(kDimensions, toSlot))
		return "Invalid toypad slot.";
	if (fromSlot == toSlot)
		return {};
	if (s_dimensionsSlots[fromSlot].path.empty())
		return "The source slot is empty.";
	if (!s_dimensionsSlots[toSlot].path.empty())
		return "Clear the destination slot before moving a figure there.";
	if (!nsyshid::g_dimensionstoypad.MoveFigure(kDimensionsPads[toSlot], (uint8)toSlot, kDimensionsPads[fromSlot], (uint8)fromSlot))
		return "Unable to move the figure.";
	s_dimensionsSlots[toSlot] = std::move(s_dimensionsSlots[fromSlot]);
	s_dimensionsSlots[fromSlot] = {};
	return {};
}

// ----- Skylanders library / portal manager (CemuBridge.h: cemu_bridge_skylander_*) -----

std::string IOSSkylanders_Inspect(const char* path)
{
	std::ostringstream out;
	const fs::path filePath(path ? path : "");
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(filePath, bytes))
	{
		out << "ok=0\nerror=Unable to read the file.\n";
		return out.str();
	}
	std::vector<std::string> warnings;
	if (std::string error = sky::ValidateForLoad(bytes, &warnings); !error.empty())
	{
		out << "ok=0\nerror=" << Sanitize(error) << '\n';
		return out.str();
	}
	sky::FigureData figure{};
	std::copy_n(bytes.begin(), figure.size(), figure.begin());
	const sky::Report r = sky::Inspect(figure);
	const auto& h = r.header;

	out << "ok=1\n";
	out << "id=" << h.figureId << '\n';
	out << "variant=" << h.variant << '\n';
	out << "name=" << Sanitize(SkylanderDisplayName(h.figureId, h.variant)) << '\n';
	out << "kind=" << sky::KindKey(r.kind) << '\n';
	out << "kindName=" << sky::KindName(r.kind) << '\n';
	out << "game=" << sky::GameKey(r.game) << '\n';
	out << "gameName=" << sky::GameName(r.game) << '\n';
	out << "element=" << sky::ElementName(r.element) << '\n';
	out << "uid=" << fmt::format("{:08X}", h.uid) << '\n';
	out << "headerCrc=" << (h.crcValid() ? 1 : 0) << '\n';
	out << "lightCore=" << (h.isLightCore() ? 1 : 0) << '\n';
	out << "yearCode=" << int(h.yearCode()) << '\n';
	out << "blank=" << (r.blank() ? 1 : 0) << '\n';
	out << "activeArea=" << r.activeArea << '\n';
	for (int i = 0; i < 2; i++)
	{
		const auto& a = r.areas[i];
		out << "area" << i << '=' << (a.used ? 1 : 0) << ',' << int(a.counter) << ',' << ChecksumKey(a.type1) << ','
			<< ChecksumKey(a.type2) << ',' << ChecksumKey(a.type3) << '\n';
	}
	if (r.kind == sky::Kind::Trap)
	{
		out << "villainCount=" << int(r.villainCount) << '\n';
		for (const auto& v : r.villains)
		{
			const char* name = sky::VillainName(v.id);
			out << "villain=" << int(v.id) << '|' << (name ? name : fmt::format("Villain #{}", v.id)) << '|'
				<< (v.evolved ? 1 : 0) << '\n';
		}
	}
	if (r.swapPartner)
		out << "partner=" << *r.swapPartner << '|' << Sanitize(SkylanderDisplayName(*r.swapPartner, h.variant)) << '\n';
	for (const auto& w : warnings)
		out << "warning=" << Sanitize(w) << '\n';
	const int loadedIn = SkylanderSlotHolding(filePath);
	out << "loadedSlot=" << loadedIn << '\n';
	return out.str();
}

std::string IOSSkylanders_PortalStatus()
{
	std::ostringstream out;
	for (size_t i = 0; i < s_skylanderSlots.size(); i++)
	{
		if (i != 0)
			out << '\x1E';
		const auto& s = s_skylanderSlots[i];
		const bool loaded = !s.path.empty() && s.portalSlot != 0xFF;
		const auto info = loaded ? nsyshid::g_skyportal.GetSlotInfo(s.portalSlot) : nsyshid::SkylanderUSB::SlotInfo{};
		out << (loaded ? int(s.portalSlot) : -1) << '\x1F' << (info.present ? 1 : 0) << '\x1F' << int(info.status) << '\x1F'
			<< info.saveCount << '\x1F' << (info.saveFailed ? 1 : 0) << '\x1F' << Sanitize(_pathToUtf8(s.path)) << '\x1F'
			<< Sanitize(s.name);
	}
	return out.str();
}

uint32_t IOSSkylanders_TrapLedColor()
{
	const auto leds = nsyshid::g_skyportal.GetLedColors();
	return uint32_t(leds[2].red) << 16 | uint32_t(leds[2].green) << 8 | leds[2].blue;
}

std::string IOSSkylanders_Backup(const char* path, const char* reason)
{
	std::string error;
	sky::BackupFigure(fs::path(path ? path : ""), reason ? reason : "manual", kSkylanderBackupsToKeep, &error);
	return error;
}

std::string IOSSkylanders_Restore(const char* figurePath, const char* backupPath)
{
	const fs::path target(figurePath ? figurePath : "");
	const fs::path source(backupPath ? backupPath : "");
	if (SkylanderSlotHolding(target) >= 0)
		return "Remove the figure from the portal before restoring a backup.";
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(source, bytes))
		return "Unable to read the backup.";
	if (std::string error = sky::ValidateForLoad(bytes, nullptr); !error.empty())
		return "That backup is not a usable figure: " + error;
	std::string error;
	sky::BackupFigure(target, "before restore", kSkylanderBackupsToKeep, &error);
	if (!error.empty())
		return "Not restored, because the current figure could not be backed up first: " + error;
	if (!sky::AtomicWrite(target, bytes.data(), bytes.size(), &error))
		return "Restore failed: " + error;
	return {};
}

// ----- Toys-to-life catalogs and the Infinity Base (CemuBridge.h) -----

namespace
{
nsyshid::skyfigure::Game GameFromKey(const char* key)
{
	using G = nsyshid::skyfigure::Game;
	const std::string k = key ? key : "";
	for (G g : {G::SpyrosAdventure, G::Giants, G::SwapForce, G::TrapTeam, G::SuperChargers, G::Imaginators})
		if (k == sky::GameKey(g))
			return g;
	return G::Unknown;
}

void AppendSkylanderGroups(std::ostringstream& out, const std::vector<nsyshid::skycatalog::Group>& groups)
{
	namespace cat = nsyshid::skycatalog;
	for (const auto& g : groups)
	{
		out << 'G' << '\x1F' << sky::GameKey(g.game) << '\x1F' << sky::GameName(g.game) << '\x1E';
		for (const auto* e : g.entries)
		{
			out << 'F' << '\x1F' << e->id << '\x1F' << e->variant << '\x1F' << Sanitize(e->name) << '\x1F'
				<< sky::ElementName(cat::ElementOf(*e)) << '\x1F' << sky::KindKey(cat::KindOf(*e)) << '\x1F'
				<< Sanitize(cat::Edition(*e)) << '\x1F' << cat::SeriesNumber(*e) << '\x1F'
				<< sky::GameKey(cat::ReleaseGame(*e)) << '\x1E';
		}
	}
}
} // namespace

std::string IOSSkylanders_GameForTitle(uint64_t titleId)
{
	const auto g = nsyshid::skycatalog::GameForTitleId(titleId);
	return g == nsyshid::skyfigure::Game::Unknown ? std::string{} : sky::GameKey(g);
}

std::string IOSSkylanders_CatalogMenu(const char* gameKey, bool showAll)
{
	namespace cat = nsyshid::skycatalog;
	const auto game = GameFromKey(gameKey);
	std::ostringstream out;
	for (auto el : cat::ElementsFor(game, showAll))
		out << 'E' << '\x1F' << sky::ElementName(el) << '\x1E';
	for (auto k : cat::SpecialKindsFor(game, showAll))
		out << 'K' << '\x1F' << sky::KindKey(k) << '\x1F' << sky::KindName(k) << '\x1E';
	return out.str();
}

std::string IOSSkylanders_CatalogBrowse(const char* gameKey, const char* element, const char* kindKey, bool showAll)
{
	namespace cat = nsyshid::skycatalog;
	const auto game = GameFromKey(gameKey);
	std::ostringstream out;
	if (element && *element)
	{
		for (int i = 1; i <= 11; i++)
			if (std::string(sky::ElementName(sky::Element(i))) == element)
				AppendSkylanderGroups(out, cat::BrowseElement(game, sky::Element(i), showAll));
	}
	else if (kindKey && *kindKey)
	{
		for (int i = 1; i <= 11; i++)
			if (std::string(sky::KindKey(sky::Kind(i))) == kindKey)
				AppendSkylanderGroups(out, cat::BrowseKind(game, sky::Kind(i), showAll));
	}
	return out.str();
}

int IOSInfinity_VersionForTitle(const char* title)
{
	return nsyshid::infcatalog::VersionForTitle(title ? title : "");
}

std::string IOSInfinity_CatalogBrowse(int version, const char* kindKey, bool showAll)
{
	namespace cat = nsyshid::infcatalog;
	std::ostringstream out;
	for (int i = 1; i <= 4; i++)
	{
		const auto kind = inf::Kind(i);
		if (std::string(inf::KindKey(kind)) != (kindKey ? kindKey : ""))
			continue;
		for (const auto& g : cat::Browse(version, kind, showAll))
		{
			out << 'G' << '\x1F' << g.version << '\x1E';
			for (const auto* e : g.entries)
				out << 'F' << '\x1F' << e->number << '\x1F' << Sanitize(e->name) << '\x1F' << Sanitize(e->group) << '\x1F'
					<< Sanitize(e->brand) << '\x1F' << int(e->version) << '\x1E';
		}
	}
	return out.str();
}

std::string IOSInfinity_Inspect(const char* path)
{
	std::ostringstream out;
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(fs::path(path ? path : ""), bytes))
	{
		out << "ok=0\nerror=Unable to read the file.\n";
		return out.str();
	}
	const inf::Identity id = inf::Identify(bytes);
	if (!id.ok)
	{
		out << "ok=0\nerror=" << Sanitize(id.error) << '\n';
		return out.str();
	}
	const auto* entry = nsyshid::infcatalog::Find(id.number);
	out << "ok=1\n";
	out << "number=" << id.number << '\n';
	out << "name=" << Sanitize(entry ? entry->name : nsyshid::g_infinitybase.FindFigure(id.number).second) << '\n';
	out << "version=" << (entry ? int(entry->version) : 0) << '\n';
	out << "kind=" << inf::KindKey(id.kind) << '\n';
	out << "kindName=" << inf::KindName(id.kind) << '\n';
	out << "group=" << Sanitize(entry ? entry->group : "") << '\n';
	out << "brand=" << Sanitize(entry ? entry->brand : "") << '\n';
	out << "catalogued=" << (entry ? 1 : 0) << '\n';
	std::string fits;
	for (int s = 0; s < (int)nsyshid::MAX_FIGURES; s++)
		if (inf::FitsSlot(id.number, s))
			fits += (fits.empty() ? "" : ",") + std::to_string(s);
	out << "fits=" << fits << '\n';
	int loaded = -1;
	for (size_t i = 0; i < s_infinitySlots.size(); i++)
		if (!s_infinitySlots[i].path.empty() && s_infinitySlots[i].path == fs::path(path ? path : ""))
			loaded = (int)i;
	out << "loadedSlot=" << loaded << '\n';
	return out.str();
}

std::string IOSInfinity_BaseStatus()
{
	std::ostringstream out;
	for (size_t i = 0; i < s_infinitySlots.size(); i++)
	{
		if (i != 0)
			out << '\x1E';
		const auto& s = s_infinitySlots[i];
		const auto info = s.path.empty() ? nsyshid::InfinityUSB::SlotInfo{} : nsyshid::g_infinitybase.GetSlotInfo((uint8)i);
		out << (info.present ? 1 : 0) << '\x1F' << info.saveCount << '\x1F' << (info.saveFailed ? 1 : 0) << '\x1F'
			<< Sanitize(_pathToUtf8(s.path)) << '\x1F' << Sanitize(s.name);
	}
	return out.str();
}

std::string IOSInfinity_Restore(const char* figurePath, const char* backupPath)
{
	const fs::path target(figurePath ? figurePath : "");
	for (const auto& s : s_infinitySlots)
		if (!s.path.empty() && s.path == target)
			return "Take the figure off the base before restoring a backup.";
	std::vector<uint8_t> bytes;
	if (!ReadWholeFile(fs::path(backupPath ? backupPath : ""), bytes))
		return "Unable to read the backup.";
	if (const auto id = inf::Identify(bytes); !id.ok)
		return "That backup is not a usable Disney Infinity figure: " + id.error;
	std::string error;
	sky::BackupFigure(target, "before restore", kSkylanderBackupsToKeep, &error);
	if (!error.empty())
		return "Not restored, because the current figure could not be backed up first: " + error;
	if (!sky::AtomicWrite(target, bytes.data(), bytes.size(), &error))
		return "Restore failed: " + error;
	return {};
}