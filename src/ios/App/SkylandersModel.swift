// MuffinEMU — Skylanders library and portal manager: model layer.
// SPDX-License-Identifier: MPL-2.0
//
// Figure identification, checksums, backups and atomic saving all happen in the core
// (src/Cafe/OS/libs/nsyshid/SkylanderFigure.cpp, reached through
// cemu_bridge_skylander_*). This file only parses what the bridge reports and keeps the
// on-disk library in Documents/Emulated Devices/Skylanders Portal/ organised.

import Foundation
import SwiftUI

// MARK: - Figure metadata

struct SkylanderVillain: Hashable {
    let id: Int
    let name: String
    let evolved: Bool
}

/// One save area's checksum state as reported by the core.
struct SkylanderAreaState: Hashable {
    var used = false
    var counter = 0
    var type1 = "empty"
    var type2 = "empty"
    var type3 = "empty"

    var isHealthy: Bool { !used || ([type1, type2, type3].allSatisfy { $0 != "bad" }) }

    init() {}
    init(_ raw: String) {
        let f = raw.split(separator: ",", omittingEmptySubsequences: false).map(String.init)
        guard f.count == 5 else { return }
        used = f[0] == "1"
        counter = Int(f[1]) ?? 0
        type1 = f[2]; type2 = f[3]; type3 = f[4]
    }
}

struct SkylanderFigureInfo: Identifiable, Hashable {
    let url: URL
    var id: String { url.path }

    var readable = false
    var error: String?
    var figureID = 0
    var variant = 0
    var name = ""
    var kind = "unknown"
    var kindName = "Unknown"
    var game = "unknown"
    var gameName = "Unknown"
    var element = "Unknown"
    var uid = ""
    var headerChecksumOK = false
    var lightCore = false
    var blank = true
    var activeArea = -1
    var areas = [SkylanderAreaState(), SkylanderAreaState()]
    var villainCount = 0
    var villains: [SkylanderVillain] = []
    var partnerID: Int?
    var partnerName: String?
    var warnings: [String] = []

    var isTrap: Bool { kind == "trap" }
    var isCrystal: Bool { kind == "crystal" }
    var isSensei: Bool { kind == "sensei" }
    var isSwapHalf: Bool { kind == "swapTop" || kind == "swapBottom" }
    var isVehicle: Bool { kind == "vehicle" }
    var fileName: String { url.deletingPathExtension().lastPathComponent }

    /// The name shown in lists: the user's own file name for Creation Crystals (several
    /// crystals share one figure ID, and the custom Imaginator is what tells them apart),
    /// the identified figure name otherwise.
    var displayName: String { isCrystal ? fileName : (name.isEmpty ? fileName : name) }

    var systemImage: String {
        switch kind {
        case "trap": return "hourglass"
        case "crystal": return "diamond"
        case "sensei": return "graduationcap"
        case "vehicle": return "car"
        case "swapTop", "swapBottom": return "arrow.up.arrow.down"
        case "item", "adventure": return "wand.and.stars"
        case "trophy": return "trophy"
        default: return "person.crop.circle"
        }
    }

    /// Parses cemu_bridge_skylander_inspect's key=value report. Safe to call off the main
    /// thread: the bridge keeps its result in thread-local storage.
    static func inspect(_ url: URL) -> SkylanderFigureInfo {
        var info = SkylanderFigureInfo(url: url)
        let raw = url.path.withCString { String(cString: cemu_bridge_skylander_inspect($0)) }
        for line in raw.split(separator: "\n") {
            guard let eq = line.firstIndex(of: "=") else { continue }
            let key = String(line[..<eq])
            let value = String(line[line.index(after: eq)...])
            switch key {
            case "ok": info.readable = value == "1"
            case "error": info.error = value
            case "id": info.figureID = Int(value) ?? 0
            case "variant": info.variant = Int(value) ?? 0
            case "name": info.name = value
            case "kind": info.kind = value
            case "kindName": info.kindName = value
            case "game": info.game = value
            case "gameName": info.gameName = value
            case "element": info.element = value
            case "uid": info.uid = value
            case "headerCrc": info.headerChecksumOK = value == "1"
            case "lightCore": info.lightCore = value == "1"
            case "blank": info.blank = value == "1"
            case "activeArea": info.activeArea = Int(value) ?? -1
            case "area0": info.areas[0] = SkylanderAreaState(value)
            case "area1": info.areas[1] = SkylanderAreaState(value)
            case "villainCount": info.villainCount = Int(value) ?? 0
            case "villain":
                let f = value.split(separator: "|", omittingEmptySubsequences: false).map(String.init)
                if f.count == 3, let id = Int(f[0]) {
                    info.villains.append(SkylanderVillain(id: id, name: f[1], evolved: f[2] == "1"))
                }
            case "partner":
                let f = value.split(separator: "|", maxSplits: 1, omittingEmptySubsequences: false).map(String.init)
                if f.count == 2 { info.partnerID = Int(f[0]); info.partnerName = f[1] }
            case "warning": info.warnings.append(value)
            default: break
            }
        }
        return info
    }
}

// MARK: - Categories

enum SkylanderCategory: String, CaseIterable, Identifiable {
    case all, spyrosAdventure, giants, swapForce, trapTeam, superChargers, imaginators
    case senseis, creationCrystals, traps, magicItems, vehicles

    var id: String { rawValue }

    var title: String {
        switch self {
        case .all: return "All Figures"
        case .spyrosAdventure: return "Spyro's Adventure"
        case .giants: return "Giants"
        case .swapForce: return "Swap Force"
        case .trapTeam: return "Trap Team"
        case .superChargers: return "SuperChargers"
        case .imaginators: return "Imaginators"
        case .senseis: return "Senseis"
        case .creationCrystals: return "Creation Crystals"
        case .traps: return "Traps"
        case .magicItems: return "Magic Items"
        case .vehicles: return "Vehicles"
        }
    }

    func contains(_ f: SkylanderFigureInfo) -> Bool {
        switch self {
        case .all: return true
        case .spyrosAdventure: return f.game == "ssa"
        case .giants: return f.game == "giants"
        case .swapForce: return f.game == "swapforce"
        case .trapTeam: return f.game == "trapteam"
        case .superChargers: return f.game == "superchargers"
        case .imaginators: return f.game == "imaginators"
        case .senseis: return f.isSensei
        case .creationCrystals: return f.isCrystal
        case .traps: return f.isTrap
        case .magicItems: return ["item", "adventure", "trophy"].contains(f.kind)
        case .vehicles: return f.isVehicle
        }
    }
}

// MARK: - Per-game configuration

/// The six Wii U games, with the title IDs the community graphic packs list for them
/// (cemu_graphic_packs rules.txt; regions are not stated there) and the packs that
/// matter for the portal.
enum SkylandersGame: String, CaseIterable, Identifiable {
    case spyrosAdventure, giants, swapForce, trapTeam, superChargers, imaginators

    var id: String { rawValue }

    var title: String {
        switch self {
        case .spyrosAdventure: return "Spyro's Adventure"
        case .giants: return "Giants"
        case .swapForce: return "Swap Force"
        case .trapTeam: return "Trap Team"
        case .superChargers: return "SuperChargers"
        case .imaginators: return "Imaginators"
        }
    }

    var titleIDs: [String] {
        switch self {
        case .spyrosAdventure: return ["0005000010142d00"]
        case .giants: return ["000500001010d700", "0005000010116000"]
        case .swapForce: return ["0005000010139200", "0005000010140400"]
        case .trapTeam: return ["000500001017c600", "0005000010181f00"]
        case .superChargers: return ["00050000101bfc00", "00050000101b8500"]
        case .imaginators: return ["00050000101f4d00", "00050000101fb100", "0005000010205e00"]
        }
    }

    /// The graphic pack this game needs for portal features, if any.
    var portalPack: (name: String, why: String)? {
        switch self {
        case .swapForce:
            return ("Portal Stability Fix",
                    "Fixes the Swap Force scanning screen: the game polls the portal in a way Cemu cannot emulate exactly. On by default in Cemu.")
        case .imaginators:
            return ("Signature Patch",
                    "Needed only for Creation Crystals and figures created in MuffinEMU. The game checks a factory signature that only real, dumped figures carry.")
        default:
            return nil
        }
    }

    var portalNotes: String {
        switch self {
        case .spyrosAdventure:
            return "Characters, magic items and adventure packs. Later-generation figures work as their Spyro's Adventure selves where the game supports them."
        case .giants:
            return "Adds Giants and LightCore figures. Spyro's Adventure figures keep working."
        case .swapForce:
            return "Swap Force figures are two separate halves; put a top and a bottom on the portal together to combine them. Turn on Portal Stability Fix."
        case .trapTeam:
            return "Traps hold captured villains inside the trap's own file. Place the trap to use the villains stored in it; captures are saved back to that trap."
        case .superChargers:
            return "Vehicles are figures of their own and keep their mods and progress in their file."
        case .imaginators:
            return "Senseis load like any figure. Creation Crystals need the Signature Patch unless they are dumps of real crystals."
        }
    }
}

// MARK: - Graphic pack switches (Signature Patch, Portal Stability Fix)

struct SkylandersGraphicPack {
    let index: Int32
    let name: String
    let enabled: Bool

    /// Finds the pack named `name` whose title IDs include any of `titleIDs` in the
    /// core's current graphic pack list. Record layout: index, name, description,
    /// enabled, title IDs (see cemu_bridge_graphic_packs_list).
    static func find(named name: String, for game: SkylandersGame) -> SkylandersGraphicPack? {
        let raw = String(cString: cemu_bridge_graphic_packs_list())
        guard !raw.isEmpty else { return nil }
        let wanted = Set(game.titleIDs)
        for record in raw.components(separatedBy: "\u{1E}") {
            let f = record.components(separatedBy: "\u{1F}")
            guard f.count >= 5, let index = Int32(f[0]), f[1] == name else { continue }
            let ids = Set(f[4].lowercased().split(separator: ",").map(String.init))
            if !ids.isDisjoint(with: wanted) {
                return SkylandersGraphicPack(index: index, name: f[1], enabled: f[3] == "1")
            }
        }
        return nil
    }

    func setEnabled(_ on: Bool) {
        cemu_bridge_graphic_pack_set_enabled(index, on)
    }
}

// MARK: - Portal state

struct SkylanderPortalSlot: Identifiable, Hashable {
    let uiSlot: Int
    var id: Int { uiSlot }
    var portalPosition = -1
    var present = false
    var status = 0
    var saveCount = 0
    var saveFailed = false
    var path = ""
    var name = ""

    var isOccupied: Bool { !path.isEmpty }

    var statusText: String {
        if saveFailed { return "Save failed - check free space" }
        switch status {
        case 3: return "Placing on portal…"
        case 2: return "Lifting off…"
        case 1: return saveCount > 0 ? "On portal · \(saveCount) change\(saveCount == 1 ? "" : "s") saved" : "On portal"
        default: return isOccupied ? "Waiting for the game" : "Empty"
        }
    }
}

final class SkylanderPortalModel: ObservableObject {
    @Published private(set) var slots: [SkylanderPortalSlot] = []
    @Published private(set) var trapLightColor: UInt32 = 0
    @Published var lastError: String?

    var occupied: [SkylanderPortalSlot] { slots.filter { $0.isOccupied } }

    func refresh() {
        let raw = String(cString: cemu_bridge_skylander_portal_status())
        var parsed: [SkylanderPortalSlot] = []
        for (i, record) in raw.components(separatedBy: "\u{1E}").enumerated() {
            let f = record.components(separatedBy: "\u{1F}")
            var slot = SkylanderPortalSlot(uiSlot: i)
            if f.count >= 7 {
                slot.portalPosition = Int(f[0]) ?? -1
                slot.present = f[1] == "1"
                slot.status = Int(f[2]) ?? 0
                slot.saveCount = Int(f[3]) ?? 0
                slot.saveFailed = f[4] == "1"
                slot.path = f[5]
                slot.name = f[6]
            }
            parsed.append(slot)
        }
        if parsed != slots { slots = parsed }
        let led = cemu_bridge_skylander_trap_led_color()
        if led != trapLightColor { trapLightColor = led }
    }

    func slot(holding url: URL) -> SkylanderPortalSlot? {
        let target = Self.canonical(url.path)
        return slots.first { $0.isOccupied && Self.canonical($0.path) == target }
    }

    @discardableResult
    func place(_ url: URL) -> Bool {
        refresh()
        if slot(holding: url) != nil { return true }
        guard let free = slots.first(where: { !$0.isOccupied }) else {
            lastError = "The portal is full. Remove a figure first."
            return false
        }
        let error = url.path.withCString {
            cemu_bridge_usb_device_load(CEMU_BRIDGE_USB_DEVICE_SKYLANDERS, Int32(free.uiSlot), $0)
        }
        lastError = error.map { String(cString: $0) }
        refresh()
        return lastError == nil
    }

    func remove(uiSlot: Int) {
        let error = cemu_bridge_usb_device_clear(CEMU_BRIDGE_USB_DEVICE_SKYLANDERS, Int32(uiSlot))
        lastError = error.map { String(cString: $0) }
        refresh()
    }

    func remove(_ url: URL) {
        if let slot = slot(holding: url) { remove(uiSlot: slot.uiSlot) }
    }

    func removeAll() {
        for slot in occupied { remove(uiSlot: slot.uiSlot) }
    }

    static func canonical(_ path: String) -> String {
        URL(fileURLWithPath: path).resolvingSymlinksInPath().standardizedFileURL.path
    }
}

// MARK: - Library store

/// The Skylanders figure library: every .sky file under the existing
/// Documents/Emulated Devices/Skylanders Portal/ folder (one UUID folder per figure, the
/// layout EmulatedFigureStore already uses), excluding Backups folders.
final class SkylanderLibrary: ObservableObject {
    @Published private(set) var figures: [SkylanderFigureInfo] = []
    @Published private(set) var isScanning = false

    static var root: URL { EmulatedFigureStore.directory(for: .skylanders) }
    static let figureExtensions: Set<String> = ["sky", "bin", "dmp", "dump"]

    func reload() {
        isScanning = true
        DispatchQueue.global(qos: .userInitiated).async {
            let found = Self.scan()
            DispatchQueue.main.async {
                self.figures = found
                self.isScanning = false
            }
        }
    }

    func update(_ url: URL) {
        let info = SkylanderFigureInfo.inspect(url)
        if let i = figures.firstIndex(where: { $0.url == url }) {
            figures[i] = info
        } else {
            figures.append(info)
            figures.sort { $0.displayName.localizedCaseInsensitiveCompare($1.displayName) == .orderedAscending }
        }
    }

    /// Imported figures by "id:variant" - several physical copies of one figure each keep
    /// their own entry.
    var byCatalogKey: [String: [SkylanderFigureInfo]] {
        Dictionary(grouping: figures.filter { $0.readable }, by: { "\($0.figureID):\($0.variant)" })
    }

    /// Parsed metadata cache keyed by path and modification date, so reopening the
    /// library doesn't re-read every dump. Only metadata is kept, never figure data.
    private static var cache: [String: (Date, SkylanderFigureInfo)] = [:]
    private static let cacheLock = NSLock()

    private static func scan() -> [SkylanderFigureInfo] {
        let fm = FileManager.default
        guard let walker = fm.enumerator(at: root, includingPropertiesForKeys: [.isDirectoryKey, .fileSizeKey, .contentModificationDateKey],
                                         options: [.skipsHiddenFiles]) else { return [] }
        var result: [SkylanderFigureInfo] = []
        for case let url as URL in walker {
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .fileSizeKey, .contentModificationDateKey])
            if values?.isDirectory == true {
                if url.lastPathComponent == "Backups" { walker.skipDescendants() }
                continue
            }
            guard figureExtensions.contains(url.pathExtension.lowercased()), (values?.fileSize ?? 0) >= 1024 else { continue }
            let modified = values?.contentModificationDate ?? .distantPast
            cacheLock.lock()
            let cached = cache[url.path]
            cacheLock.unlock()
            if let cached, cached.0 == modified {
                result.append(cached.1)
                continue
            }
            let info = SkylanderFigureInfo.inspect(url)
            cacheLock.lock()
            cache[url.path] = (modified, info)
            cacheLock.unlock()
            result.append(info)
        }
        return result.sorted { $0.displayName.localizedCaseInsensitiveCompare($1.displayName) == .orderedAscending }
    }

    enum ImportOutcome {
        case imported(URL)
        case alreadyInLibrary(URL)
        case rejected(String)
    }

    /// Exact-content index of the Skylanders library, for duplicate checks during an import.
    static func contentIndex() -> FigureContentIndex {
        FigureContentIndex(root: root) { url, size in figureExtensions.contains(url.pathExtension.lowercased()) && size >= 1024 }
    }

    /// Copies a user-picked dump into its own new folder. Never overwrites: an identical
    /// file already in the library is reused; a different file with the same name gets
    /// its own folder, so two crystals or traps called the same thing stay separate.
    /// Pass one `index` for a whole batch: it is built once and kept up to date, so a folder of a thousand
    /// figures doesn't re-read the library for every file. Call off the main thread.
    static func importFigure(_ source: URL, index: FigureContentIndex? = nil) -> ImportOutcome {
        let accessing = source.startAccessingSecurityScopedResource()
        defer { if accessing { source.stopAccessingSecurityScopedResource() } }
        guard let data = try? Data(contentsOf: source) else { return .rejected("Couldn't read \(source.lastPathComponent).") }
        guard data.count >= 1024 else {
            return .rejected("\(source.lastPathComponent) is \(data.count) bytes; Skylanders dumps are 1024 bytes.")
        }

        let fm = FileManager.default
        // Same content already imported?
        let index = index ?? contentIndex()
        if let existing = index.existing(data) {
            return .alreadyInLibrary(existing)
        }

        let name = source.deletingPathExtension().lastPathComponent
        guard let destination = EmulatedFigureStore.newFileURL(for: .skylanders, name: name) else {
            return .rejected("Couldn't create a folder for \(source.lastPathComponent).")
        }
        do {
            try data.write(to: destination, options: .atomic)
        } catch {
            return .rejected("Couldn't save \(source.lastPathComponent): \(error.localizedDescription)")
        }
        let info = SkylanderFigureInfo.inspect(destination)
        if !info.readable {
            try? fm.removeItem(at: destination.deletingLastPathComponent())
            return .rejected("\(source.lastPathComponent): \(info.error ?? "not a Skylanders figure.")")
        }
        index.add(data, at: destination)
        return .imported(destination)
    }

    /// Builds an index on a background queue, imports every URL with it, then reports on the main queue.
    static func importInBackground(_ urls: [URL], completion: @escaping ([ImportOutcome]) -> Void) {
        DispatchQueue.global(qos: .userInitiated).async {
            let index = contentIndex()
            let outcomes = urls.map { importFigure($0, index: index) }
            DispatchQueue.main.async { completion(outcomes) }
        }
    }

    struct LibraryError: LocalizedError {
        let message: String
        var errorDescription: String? { message }
    }

    /// Creates a new figure file in its own folder (used for new Creation Crystals and
    /// blank figures). A fresh random UID and folder every time, so a new crystal can never
    /// overwrite an existing one.
    static func createFigure(id: UInt16, variant: UInt16, name: String) throws -> URL {
        guard let file = EmulatedFigureStore.newFileURL(for: .skylanders, name: name) else {
            throw LibraryError(message: "Couldn't create a folder in Documents/Emulated Devices.")
        }
        if let error = file.path.withCString({ cemu_bridge_usb_device_create(CEMU_BRIDGE_USB_DEVICE_SKYLANDERS, UInt32(id), variant, $0) }) {
            try? FileManager.default.removeItem(at: file.deletingLastPathComponent())
            throw LibraryError(message: String(cString: error))
        }
        return file
    }

    // MARK: Backups

    static func backups(for figure: URL) -> [URL] {
        let dir = figure.deletingLastPathComponent().appendingPathComponent("Backups", isDirectory: true)
        let stem = figure.deletingPathExtension().lastPathComponent + " - "
        let files = (try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil)) ?? []
        return files.filter { $0.lastPathComponent.hasPrefix(stem) }
            .sorted { $0.lastPathComponent > $1.lastPathComponent } // newest first; "original" sorts last
    }

    static func backUp(_ figure: URL, reason: String = "manual") -> String? {
        let error = figure.path.withCString { path in reason.withCString { cemu_bridge_skylander_backup(path, $0) } }
        return error.map { String(cString: $0) }
    }

    static func restore(_ figure: URL, from backup: URL) -> String? {
        let error = figure.path.withCString { f in backup.path.withCString { cemu_bridge_skylander_restore(f, $0) } }
        return error.map { String(cString: $0) }
    }
}

/// Exact-content index of one figure library folder (Backups excluded), used to spot a figure that is
/// already imported. Built once per import batch and kept up to date as files are added, so importing a
/// folder of N figures reads the library once instead of N times. Holds only file bytes of a few hundred
/// bytes to 1 KB each (about 1 MB for a thousand figures) and is dropped when the import finishes.
/// Not thread-safe: one batch uses it from one queue.
final class FigureContentIndex {
    private var byContent: [Data: URL] = [:]

    init(root: URL, include: (URL, Int) -> Bool) {
        guard let walker = FileManager.default.enumerator(at: root, includingPropertiesForKeys: [.isDirectoryKey, .fileSizeKey],
                                                          options: [.skipsHiddenFiles]) else { return }
        for case let url as URL in walker {
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .fileSizeKey])
            if values?.isDirectory == true {
                if url.lastPathComponent == "Backups" { walker.skipDescendants() }
                continue
            }
            guard include(url, values?.fileSize ?? 0), let data = try? Data(contentsOf: url) else { continue }
            if byContent[data] == nil { byContent[data] = url }
        }
    }

    func existing(_ data: Data) -> URL? { byContent[data] }

    func add(_ data: Data, at url: URL) {
        if byContent[data] == nil { byContent[data] = url }
    }
}
