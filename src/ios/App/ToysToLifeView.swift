// MuffinEMU — toys-to-life menus: the game-aware Skylanders figure menu and the Disney
// Infinity base menu, opened from Emulated Devices while a game runs.
// SPDX-License-Identifier: MPL-2.0
//
// Catalog data and compatibility rules live in the core (SkylanderCatalog.cpp,
// InfinityCatalog.cpp); this file only presents them and connects a choice to the real
// emulated portal/base through the same bridge calls the slot screens use.

import Combine
import SwiftUI
import UniformTypeIdentifiers

// MARK: - Which toys-to-life game is running

struct ToysToLifeContext {
    let skylandersGame: SkylandersGame?
    let infinityVersion: Int // 0 when not Disney Infinity

    init(titleID: UInt64?, title: String?) {
        if let titleID {
            let key = String(cString: cemu_bridge_skylander_game_for_title(titleID))
            skylandersGame = SkylandersGame(gameKey: key)
        } else {
            skylandersGame = nil
        }
        infinityVersion = (title ?? "").withCString { Int(cemu_bridge_infinity_version_for_title($0)) }
    }
}

extension SkylandersGame {
    /// The core's game keys (SkylanderFigure.cpp GameKey).
    var gameKey: String {
        switch self {
        case .spyrosAdventure: return "ssa"
        case .giants: return "giants"
        case .swapForce: return "swapforce"
        case .trapTeam: return "trapteam"
        case .superChargers: return "superchargers"
        case .imaginators: return "imaginators"
        }
    }

    init?(gameKey: String) {
        guard let match = SkylandersGame.allCases.first(where: { $0.gameKey == gameKey }) else { return nil }
        self = match
    }
}

// MARK: - Import (files or whole folders, both systems)

enum ToysImport {
    struct Summary {
        var skylanders = 0, infinity = 0, alreadyThere = 0, skipped = 0
        var problems: [String] = []
        var text: String {
            var parts: [String] = []
            if skylanders > 0 { parts.append("Imported \(skylanders) Skylanders figure\(skylanders == 1 ? "" : "s").") }
            if infinity > 0 { parts.append("Imported \(infinity) Disney Infinity figure\(infinity == 1 ? "" : "s").") }
            if alreadyThere > 0 { parts.append("\(alreadyThere) already in your library (kept as is).") }
            if skipped > 0 { parts.append("\(skipped) file\(skipped == 1 ? "" : "s") skipped: not a 1024-byte Skylanders or 320-byte Disney Infinity dump.") }
            parts.append(contentsOf: problems.prefix(5))
            if problems.count > 5 { parts.append("…and \(problems.count - 5) more problems.") }
            return parts.isEmpty ? "Nothing to import." : parts.joined(separator: "\n")
        }
    }

    /// Imports picked files and every file inside picked folders. Files are told apart by
    /// size and content, never by extension: 1024 bytes go to the Skylanders library, 320
    /// to the Disney Infinity library, everything else is skipped. Originals are copied,
    /// never moved or changed. Reads each library once for duplicate checks (see FigureContentIndex);
    /// call off the main thread, or use runInBackground.
    static func run(_ urls: [URL]) -> Summary {
        var summary = Summary()
        var files: [URL] = []
        var indexes = Indexes()
        for url in urls {
            let accessing = url.startAccessingSecurityScopedResource()
            defer { if accessing { url.stopAccessingSecurityScopedResource() } }
            if (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                let walker = FileManager.default.enumerator(at: url, includingPropertiesForKeys: [.isRegularFileKey],
                                                            options: [.skipsHiddenFiles])
                while let child = walker?.nextObject() as? URL {
                    if (try? child.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true { files.append(child) }
                }
                for file in files { summary.add(importOne(file, &indexes)) }
                files.removeAll()
            } else {
                summary.add(importOne(url, &indexes))
            }
        }
        return summary
    }

    /// Imports on a background queue (a folder of a thousand figures must not freeze the app) and hands the
    /// summary back on the main queue.
    static func runInBackground(_ urls: [URL], completion: @escaping (Summary) -> Void) {
        DispatchQueue.global(qos: .userInitiated).async {
            let summary = run(urls)
            DispatchQueue.main.async { completion(summary) }
        }
    }

    /// Each library's index is built the first time that library is needed in this batch.
    fileprivate struct Indexes {
        private var skylanders: FigureContentIndex?
        private var infinity: FigureContentIndex?
        mutating func forSkylanders() -> FigureContentIndex {
            if let skylanders { return skylanders }
            let index = SkylanderLibrary.contentIndex()
            skylanders = index
            return index
        }
        mutating func forInfinity() -> FigureContentIndex {
            if let infinity { return infinity }
            let index = InfinityLibrary.contentIndex()
            infinity = index
            return index
        }
    }

    fileprivate enum Outcome { case skylanders, infinity, existing, skipped, problem(String) }

    fileprivate static func importOne(_ url: URL, _ indexes: inout Indexes) -> Outcome {
        let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
        if size == 1024 || (size > 1024 && url.pathExtension.lowercased() == "sky") {
            switch SkylanderLibrary.importFigure(url, index: indexes.forSkylanders()) {
            case .imported: return .skylanders
            case .alreadyInLibrary: return .existing
            case .rejected(let reason): return .problem(reason)
            }
        }
        if size == 320 {
            switch InfinityLibrary.importFigure(url, index: indexes.forInfinity()) {
            case .imported: return .infinity
            case .alreadyInLibrary: return .existing
            case .rejected(let reason): return .problem(reason)
            }
        }
        return .skipped
    }
}

private extension ToysImport.Summary {
    mutating func add(_ outcome: ToysImport.Outcome) {
        switch outcome {
        case .skylanders: skylanders += 1
        case .infinity: infinity += 1
        case .existing: alreadyThere += 1
        case .skipped: skipped += 1
        case .problem(let p): problems.append(p)
        }
    }
}

// MARK: - Skylanders catalog model

/// One physical figure from the catalog. Not Identifiable on purpose: `id` is the figure
/// ID, shared by every variant; lists key on `key` ("id:variant").
struct SkylanderCatalogFigure: Hashable {
    let id: Int
    let variant: Int
    let name: String
    let element: String
    let kind: String
    let edition: String
    let series: Int
    let releaseGame: String
    var key: String { "\(id):\(variant)" }
}

struct SkylanderCatalogGroup: Identifiable {
    let gameKey: String
    let gameName: String
    var figures: [SkylanderCatalogFigure]
    var id: String { gameKey }
}

enum SkylanderCatalog {
    static func menu(game: SkylandersGame, showAll: Bool) -> (elements: [String], kinds: [(key: String, name: String)]) {
        let raw = game.gameKey.withCString { String(cString: cemu_bridge_skylander_catalog_menu($0, showAll)) }
        var elements: [String] = []
        var kinds: [(String, String)] = []
        for record in raw.components(separatedBy: "\u{1E}") where !record.isEmpty {
            let f = record.components(separatedBy: "\u{1F}")
            if f.first == "E", f.count >= 2 { elements.append(f[1]) }
            if f.first == "K", f.count >= 3 { kinds.append((f[1], f[2])) }
        }
        return (elements, kinds)
    }

    static func browse(game: SkylandersGame, element: String?, kind: String?, showAll: Bool) -> [SkylanderCatalogGroup] {
        let raw = game.gameKey.withCString { g in
            (element ?? "").withCString { e in
                (kind ?? "").withCString { k in String(cString: cemu_bridge_skylander_catalog_browse(g, e, k, showAll)) }
            }
        }
        var groups: [SkylanderCatalogGroup] = []
        for record in raw.components(separatedBy: "\u{1E}") where !record.isEmpty {
            let f = record.components(separatedBy: "\u{1F}")
            if f.first == "G", f.count >= 3 {
                groups.append(SkylanderCatalogGroup(gameKey: f[1], gameName: f[2], figures: []))
            } else if f.first == "F", f.count >= 9, !groups.isEmpty, let id = Int(f[1]), let variant = Int(f[2]) {
                groups[groups.count - 1].figures.append(SkylanderCatalogFigure(
                    id: id, variant: variant, name: f[3], element: f[4], kind: f[5], edition: f[6],
                    series: Int(f[7]) ?? 0, releaseGame: f[8]))
            }
        }
        return groups
    }
}

// MARK: - Skylanders game menu

/// The Skylanders menu for the game that is running: choose an element (or a special
/// category such as Traps or Creation Crystals), then browse figures grouped by the game
/// they were released with, newest first. Remembers the last category per game.
struct SkylandersGameMenuView: View {
    let game: SkylandersGame
    @StateObject private var portal = SkylanderPortalModel()
    @StateObject private var library = SkylanderLibrary()
    @AppStorage("toys.skylanders.showAll") private var showAll = false
    @AppStorage("toys.skylanders.lastCategory") private var lastCategory = ""
    @State private var openCategory: String?
    @State private var restored = false
    @State private var menu: (elements: [String], kinds: [(key: String, name: String)]) = ([], [])
    private let ticker = Timer.publish(every: 1, on: .main, in: .common).autoconnect()

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                SkylanderPortalSection(portal: portal)

                Section {
                    LazyVGrid(columns: [GridItem(.adaptive(minimum: 96), spacing: 8)], spacing: 8) {
                        ForEach(menu.elements, id: \.self) { element in
                            NavigationLink(tag: "\(game.gameKey)|E|\(element)", selection: $openCategory) {
                                SkylanderCatalogListView(game: game, title: element, element: element, kind: nil,
                                                         portal: portal, library: library)
                            } label: {
                                Text(element)
                                    .font(.system(size: 15, weight: .semibold, design: .rounded))
                                    .frame(maxWidth: .infinity, minHeight: 44)
                                    .screenRowActionChrome()
                            }
                            .buttonStyle(.plain)
                        }
                    }
                    .padding(.vertical, 4)
                } header: {
                    Text("Elements")
                } footer: {
                    Text("Figures \(game.title) accepts, grouped by the game they came out with, newest first.")
                }

                if !menu.kinds.isEmpty {
                    Section {
                        ForEach(menu.kinds, id: \.key) { kind in
                            NavigationLink(tag: "\(game.gameKey)|K|\(kind.key)", selection: $openCategory) {
                                SkylanderCatalogListView(game: game, title: kind.name, element: nil, kind: kind.key,
                                                         portal: portal, library: library)
                            } label: {
                                Text(kind.name).font(.system(size: 15, weight: .semibold, design: .rounded))
                            }
                        }
                    } header: { Text("Special") }
                }

                Section {
                    Toggle("Show all figures", isOn: $showAll).tint(MuffinTheme.accentText)
                    NavigationLink("Your Skylanders Library") { SkylandersLibraryView() }
                } footer: {
                    Text("Show all figures also lists figures \(game.title) may not accept: later releases, and items from other games. Use it if a figure you own is missing.")
                }
            }
        }
        .navigationTitle(game.title)
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        #if os(iOS)
        .navigationBarTitleDisplayMode(.inline)
        #endif
        .onAppear {
            menu = SkylanderCatalog.menu(game: game, showAll: showAll)
            library.reload()
            portal.refresh()
            // Reopen the category the player was last browsing in this game - once per
            // visit, so going back to this menu doesn't bounce straight into it again.
            if !restored {
                restored = true
                if lastCategory.hasPrefix(game.gameKey + "|") { openCategory = lastCategory }
            }
        }
        .onChange(of: showAll) { _ in menu = SkylanderCatalog.menu(game: game, showAll: showAll) }
        .onChange(of: openCategory) { value in if let value { lastCategory = value } }
        .onReceive(ticker) { _ in portal.refresh() }
    }
}

struct SkylanderCatalogListView: View {
    let game: SkylandersGame
    let title: String
    let element: String?
    let kind: String?
    @ObservedObject var portal: SkylanderPortalModel
    @ObservedObject var library: SkylanderLibrary
    @AppStorage("toys.skylanders.showAll") private var showAll = false
    @AppStorage("toys.skylanders.collapsed") private var collapsedRaw = ""
    @State private var groups: [SkylanderCatalogGroup] = []
    @State private var search = ""
    @State private var message: String?

    private var collapsed: Set<String> { Set(collapsedRaw.split(separator: ",").map(String.init)) }

    var body: some View {
        let owned = library.byCatalogKey
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                if groups.isEmpty {
                    ScreenEmptyState(systemImage: "tray", headline: "Nothing here",
                                     message: "\(game.title) accepts no figures in this category.")
                        .listRowBackground(Color.clear)
                }
                ForEach(groups) { group in
                    let figures = group.figures.filter { search.isEmpty || $0.name.localizedCaseInsensitiveContains(search) }
                    if !figures.isEmpty {
                        Section {
                            DisclosureGroup(isExpanded: expansion(for: group.gameKey)) {
                                ForEach(figures, id: \.key) { figure in
                                    SkylanderCatalogRow(figure: figure, owned: owned[figure.key] ?? [], portal: portal,
                                                        library: library, message: $message)
                                }
                            } label: {
                                HStack {
                                    Text(group.gameName).font(.system(size: 16, weight: .bold, design: .rounded))
                                    Spacer()
                                    let have = figures.filter { owned[$0.key] != nil }.count
                                    Text("\(have)/\(figures.count) imported")
                                        .font(.system(size: 12)).foregroundColor(MuffinTheme.secondaryText)
                                }
                            }
                        } footer: {
                            if group.gameKey != game.gameKey && SkylandersGame(gameKey: group.gameKey).map({ $0.rawOrder > game.rawOrder }) == true {
                                Text("Released after \(game.title); shown because Show all figures is on.")
                            }
                        }
                    }
                }
            }
            .searchable(text: $search, prompt: "Search \(title)")
        }
        .navigationTitle(title)
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        #if os(iOS)
        .navigationBarTitleDisplayMode(.inline)
        #endif
        .onAppear { groups = SkylanderCatalog.browse(game: game, element: element, kind: kind, showAll: showAll) }
        .alert("Skylanders", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("OK", role: .cancel) { message = nil }
        } message: { Text(message ?? "") }
    }

    private func expansion(for gameKey: String) -> Binding<Bool> {
        let token = "\(game.gameKey)/\(element ?? kind ?? "")/\(gameKey)"
        return Binding(get: { !collapsed.contains(token) }, set: { open in
            var set = collapsed
            if open { set.remove(token) } else { set.insert(token) }
            collapsedRaw = set.sorted().joined(separator: ",")
        })
    }
}

extension SkylandersGame {
    var rawOrder: Int { SkylandersGame.allCases.firstIndex(of: self) ?? 0 }
}

/// One catalog figure: who it is, whether you have a dump of it, and the actions to put
/// it on the portal (or swap it with what is there).
private struct SkylanderCatalogRow: View {
    let figure: SkylanderCatalogFigure
    let owned: [SkylanderFigureInfo]
    @ObservedObject var portal: SkylanderPortalModel
    @ObservedObject var library: SkylanderLibrary
    @Binding var message: String?

    var body: some View {
        let onPortal = owned.contains { portal.slot(holding: $0.url) != nil }
        Menu {
            if owned.isEmpty {
                Button("Import a Dump of This Figure…") { importDump() }
                if figure.kind != "crystal" {
                    Button("Create a New Blank Figure") { createBlank() }
                }
            }
            ForEach(owned, id: \.url) { copy in
                let label = owned.count > 1 ? "\(copy.fileName) (\(copy.blank ? "unused" : "has progress"))" : "Place on Portal"
                if portal.slot(holding: copy.url) != nil {
                    Button("Remove \(owned.count > 1 ? copy.fileName : "from Portal")", role: .destructive) { portal.remove(copy.url) }
                } else {
                    Button(label) { if !portal.place(copy.url) { message = portal.lastError } }
                    ForEach(portal.occupied) { slot in
                        Button("Swap with \(slot.name)") {
                            portal.remove(uiSlot: slot.uiSlot)
                            if !portal.place(copy.url) { message = portal.lastError }
                        }
                    }
                }
            }
        } label: {
            HStack(spacing: 10) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(figure.name)
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                        .foregroundColor(owned.isEmpty ? MuffinTheme.secondaryText : MuffinTheme.brownDarkest)
                    Text(subtitle).font(.system(size: 11)).foregroundColor(MuffinTheme.secondaryText)
                }
                Spacer(minLength: 0)
                if onPortal {
                    Image(systemName: "dot.radiowaves.left.and.right").foregroundColor(MuffinTheme.accentText)
                } else if owned.isEmpty {
                    Text("Missing").font(.system(size: 11, weight: .semibold)).foregroundColor(MuffinTheme.secondaryText)
                } else if owned.count > 1 {
                    Text("×\(owned.count)").font(.system(size: 12, weight: .semibold)).foregroundColor(MuffinTheme.accentText)
                }
            }
            .contentShape(Rectangle())
        }
    }

    private var subtitle: String {
        var parts = [figure.edition]
        if figure.element != "Unknown" { parts.append(figure.element) }
        parts.append("ID \(figure.id) · variant \(String(format: "%04X", figure.variant))")
        if let first = owned.first {
            parts.append(first.blank ? "imported, unused" : "imported, has progress")
            if !SkylanderLibrary.backups(for: first.url).isEmpty { parts.append("backed up") }
        }
        return parts.joined(separator: " · ")
    }

    private func importDump() {
        DocumentImport.present(contentTypes: [.item]) { result in
            guard case .success(let urls) = result, let url = urls.first else { return }
            SkylanderLibrary.importInBackground([url]) { outcomes in
                switch outcomes.first {
                case .imported(let file), .alreadyInLibrary(let file):
                    let info = SkylanderFigureInfo.inspect(file)
                    library.update(file)
                    if info.figureID != figure.id || info.variant != figure.variant {
                        message = "Imported, but that file is \(info.displayName) (ID \(info.figureID), variant \(String(format: "%04X", info.variant))), not \(figure.name). It is in your library under its own name."
                    }
                case .rejected(let reason):
                    message = reason
                case nil:
                    break
                }
            }
        }
    }

    private func createBlank() {
        do {
            let file = try SkylanderLibrary.createFigure(id: UInt16(figure.id), variant: UInt16(figure.variant), name: figure.name)
            library.update(file)
            message = "Created a new, unused \(figure.name). It has its own file and progress. Imaginators needs the Signature Patch for figures made in MuffinEMU."
        } catch {
            message = error.localizedDescription
        }
    }
}

// MARK: - Disney Infinity library and base

struct InfinityFigureInfo: Identifiable, Hashable {
    let url: URL
    var id: String { url.path }
    var readable = false
    var error: String?
    var number = 0
    var name = ""
    var version = 0
    var kind = "unknown"
    var kindName = ""
    var group = ""
    var brand = ""
    var fits: [Int] = []

    static func inspect(_ url: URL) -> InfinityFigureInfo {
        var info = InfinityFigureInfo(url: url)
        let raw = url.path.withCString { String(cString: cemu_bridge_infinity_inspect($0)) }
        for line in raw.split(separator: "\n") {
            guard let eq = line.firstIndex(of: "=") else { continue }
            let key = String(line[..<eq]), value = String(line[line.index(after: eq)...])
            switch key {
            case "ok": info.readable = value == "1"
            case "error": info.error = value
            case "number": info.number = Int(value) ?? 0
            case "name": info.name = value
            case "version": info.version = Int(value) ?? 0
            case "kind": info.kind = value
            case "kindName": info.kindName = value
            case "group": info.group = value
            case "brand": info.brand = value
            case "fits": info.fits = value.split(separator: ",").compactMap { Int($0) }
            default: break
            }
        }
        return info
    }
}

/// Disney Infinity figures live apart from Skylanders, in the folder the existing base
/// screen already uses: Documents/Emulated Devices/Disney Infinity Base/<uuid>/.
final class InfinityLibrary: ObservableObject {
    @Published private(set) var figures: [InfinityFigureInfo] = []
    static var root: URL { EmulatedFigureStore.directory(for: .infinity) }

    var byNumber: [Int: [InfinityFigureInfo]] { Dictionary(grouping: figures.filter { $0.readable }, by: { $0.number }) }

    func reload() {
        DispatchQueue.global(qos: .userInitiated).async {
            var found: [InfinityFigureInfo] = []
            if let walker = FileManager.default.enumerator(at: Self.root, includingPropertiesForKeys: [.isDirectoryKey, .fileSizeKey]) {
                for case let url as URL in walker {
                    if url.lastPathComponent == "Backups" { walker.skipDescendants(); continue }
                    if (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) == 320 { found.append(.inspect(url)) }
                }
            }
            DispatchQueue.main.async { self.figures = found }
        }
    }

    /// Exact-content index of the Disney Infinity library (320-byte files only), for duplicate checks.
    static func contentIndex() -> FigureContentIndex {
        FigureContentIndex(root: root) { _, size in size == 320 }
    }

    /// Pass one `index` for a whole batch (see SkylanderLibrary.importFigure). Call off the main thread.
    static func importFigure(_ source: URL, index: FigureContentIndex? = nil) -> SkylanderLibrary.ImportOutcome {
        let accessing = source.startAccessingSecurityScopedResource()
        defer { if accessing { source.stopAccessingSecurityScopedResource() } }
        guard let data = try? Data(contentsOf: source), data.count == 320 else {
            return .rejected("\(source.lastPathComponent) is not a 320-byte Disney Infinity dump.")
        }
        let index = index ?? contentIndex()
        if let existing = index.existing(data) { return .alreadyInLibrary(existing) }
        guard let destination = EmulatedFigureStore.newFileURL(for: .infinity, name: source.deletingPathExtension().lastPathComponent) else {
            return .rejected("Couldn't create a folder for \(source.lastPathComponent).")
        }
        guard (try? data.write(to: destination, options: .atomic)) != nil else {
            return .rejected("Couldn't save \(source.lastPathComponent).")
        }
        let info = InfinityFigureInfo.inspect(destination)
        if !info.readable {
            try? FileManager.default.removeItem(at: destination.deletingLastPathComponent())
            return .rejected("\(source.lastPathComponent): \(info.error ?? "not a Disney Infinity figure.")")
        }
        index.add(data, at: destination)
        return .imported(destination)
    }
}

struct InfinityBasePosition: Identifiable, Hashable {
    let slot: Int
    var id: Int { slot }
    var present = false
    var saveCount = 0
    var saveFailed = false
    var path = ""
    var name = ""
    var isOccupied: Bool { !path.isEmpty }

    static let labels = EmulatedDevice.infinity.slotLabels
    var label: String { Self.labels.indices.contains(slot) ? Self.labels[slot] : "Position \(slot + 1)" }
}

final class InfinityBaseModel: ObservableObject {
    @Published private(set) var positions: [InfinityBasePosition] = []
    @Published var lastError: String?

    func refresh() {
        let raw = String(cString: cemu_bridge_infinity_base_status())
        var parsed: [InfinityBasePosition] = []
        for (i, record) in raw.components(separatedBy: "\u{1E}").enumerated() {
            let f = record.components(separatedBy: "\u{1F}")
            var p = InfinityBasePosition(slot: i)
            if f.count >= 5 {
                p.present = f[0] == "1"; p.saveCount = Int(f[1]) ?? 0; p.saveFailed = f[2] == "1"
                p.path = f[3]; p.name = f[4]
            }
            parsed.append(p)
        }
        if parsed != positions { positions = parsed }
    }

    func position(holding url: URL) -> InfinityBasePosition? {
        let target = SkylanderPortalModel.canonical(url.path)
        return positions.first { $0.isOccupied && SkylanderPortalModel.canonical($0.path) == target }
    }

    @discardableResult
    func place(_ url: URL, slot: Int) -> Bool {
        let error = url.path.withCString { cemu_bridge_usb_device_load(CEMU_BRIDGE_USB_DEVICE_INFINITY, Int32(slot), $0) }
        lastError = error.map { String(cString: $0) }
        refresh()
        return lastError == nil
    }

    func remove(slot: Int) {
        let error = cemu_bridge_usb_device_clear(CEMU_BRIDGE_USB_DEVICE_INFINITY, Int32(slot))
        lastError = error.map { String(cString: $0) }
        refresh()
    }
}

struct InfinityBaseSection: View {
    @ObservedObject var base: InfinityBaseModel

    var body: some View {
        Section {
            if !cemu_bridge_emulate_infinity_base() {
                ScreenStatusCallout(tone: .warning, message: "The emulated Infinity Base is off. Turn on Emulate Device for the Disney Infinity Base, then start the game.")
            }
            let occupied = base.positions.filter { $0.isOccupied }
            if occupied.isEmpty {
                Text("Nothing on the base.").font(.system(size: 14)).foregroundColor(MuffinTheme.secondaryText)
            }
            ForEach(occupied) { p in
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(p.name).font(.system(size: 15, weight: .semibold, design: .rounded))
                        Text(p.saveFailed ? "\(p.label) · save failed" : "\(p.label)\(p.saveCount > 0 ? " · \(p.saveCount) changes saved" : "")")
                            .font(.system(size: 12))
                            .foregroundColor(p.saveFailed ? MuffinTheme.alertText : MuffinTheme.secondaryText)
                    }
                    Spacer()
                    Button("Remove", role: .destructive) { base.remove(slot: p.slot) }
                        .buttonStyle(ScreenRowActionStyle(isDestructive: true))
                }
            }
        } header: { Text("Infinity Base") } footer: {
            Text("Every figure is backed up before it goes on the base, and every change the game makes is saved safely to its own file.")
        }
    }
}

// MARK: - Disney Infinity game menu

struct InfinityCatalogFigure: Identifiable, Hashable {
    let number: Int
    let name: String
    let group: String
    let brand: String
    let version: Int
    var id: Int { number }
}

struct InfinityCatalogGroup: Identifiable {
    let version: Int
    var figures: [InfinityCatalogFigure]
    var id: Int { version }
}

struct InfinityGameMenuView: View {
    let version: Int
    @StateObject private var base = InfinityBaseModel()
    @StateObject private var library = InfinityLibrary()
    @AppStorage("toys.infinity.showAll") private var showAll = false
    @AppStorage("toys.infinity.lastCategory") private var lastCategory = ""
    @State private var openCategory: String?
    @State private var restored = false
    private let ticker = Timer.publish(every: 1, on: .main, in: .common).autoconnect()

    private static let categories: [(key: String, title: String, icon: String)] = [
        ("character", "Characters", "person.2"),
        ("playset", "Play Sets", "map"),
        ("roundDisc", "Power Discs (round)", "circle"),
        ("hexDisc", "Power Discs (hexagonal)", "hexagon"),
    ]

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                InfinityBaseSection(base: base)
                Section {
                    ForEach(Self.categories, id: \.key) { c in
                        NavigationLink(tag: "\(version)|\(c.key)", selection: $openCategory) {
                            InfinityCatalogListView(version: version, kind: c.key, title: c.title, base: base, library: library)
                        } label: { Label(c.title, systemImage: c.icon) }
                    }
                } footer: {
                    Text("Disney Infinity \(version).0 figures first, then older versions it accepts. Play sets and power discs are listed under their own version.")
                }
                Section {
                    Toggle("Show all figures", isOn: $showAll).tint(MuffinTheme.accentText)
                }
            }
        }
        .navigationTitle("Disney Infinity \(version).0")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        #if os(iOS)
        .navigationBarTitleDisplayMode(.inline)
        #endif
        .onAppear {
            library.reload(); base.refresh()
            if !restored {
                restored = true
                if lastCategory.hasPrefix("\(version)|") { openCategory = lastCategory }
            }
        }
        .onChange(of: openCategory) { value in if let value { lastCategory = value } }
        .onReceive(ticker) { _ in base.refresh() }
    }
}

struct InfinityCatalogListView: View {
    let version: Int
    let kind: String
    let title: String
    @ObservedObject var base: InfinityBaseModel
    @ObservedObject var library: InfinityLibrary
    @AppStorage("toys.infinity.showAll") private var showAll = false
    @State private var groups: [InfinityCatalogGroup] = []
    @State private var search = ""
    @State private var message: String?

    var body: some View {
        let owned = library.byNumber
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                ForEach(groups) { group in
                    let figures = group.figures.filter { search.isEmpty || $0.name.localizedCaseInsensitiveContains(search) || $0.group.localizedCaseInsensitiveContains(search) }
                    // Sub-group by brand and franchise (characters/play sets) or disc type.
                    let sub = Dictionary(grouping: figures, by: { [$0.brand, $0.group].filter { !$0.isEmpty }.joined(separator: " · ") })
                    ForEach(sub.keys.sorted(), id: \.self) { heading in
                        Section {
                            ForEach(sub[heading] ?? []) { figure in
                                InfinityCatalogRow(figure: figure, owned: owned[figure.number] ?? [], kind: kind, base: base, message: $message)
                            }
                        } header: {
                            Text("\(group.version).0\(heading.isEmpty ? "" : " · \(heading)")")
                        }
                    }
                }
            }
            .searchable(text: $search, prompt: "Search \(title)")
        }
        .navigationTitle(title)
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        .onAppear(perform: load)
        .alert("Disney Infinity", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("OK", role: .cancel) { message = nil }
        } message: { Text(message ?? "") }
    }

    private func load() {
        let raw = kind.withCString { String(cString: cemu_bridge_infinity_catalog_browse(Int32(version), $0, showAll)) }
        var out: [InfinityCatalogGroup] = []
        for record in raw.components(separatedBy: "\u{1E}") where !record.isEmpty {
            let f = record.components(separatedBy: "\u{1F}")
            if f.first == "G", f.count >= 2, let v = Int(f[1]) {
                out.append(InfinityCatalogGroup(version: v, figures: []))
            } else if f.first == "F", f.count >= 6, !out.isEmpty, let n = Int(f[1]) {
                out[out.count - 1].figures.append(InfinityCatalogFigure(number: n, name: f[2], group: f[3], brand: f[4], version: Int(f[5]) ?? 0))
            }
        }
        groups = out
    }
}

private struct InfinityCatalogRow: View {
    let figure: InfinityCatalogFigure
    let owned: [InfinityFigureInfo]
    let kind: String
    @ObservedObject var base: InfinityBaseModel
    @Binding var message: String?

    /// Positions this kind of piece goes in (InfinityFigure.cpp FitsSlot).
    private var targets: [(slot: Int, label: String)] {
        switch kind {
        case "character": return [(3, "Player One"), (6, "Player Two")]
        case "playset": return [(0, "Play Set / Power Disc")]
        case "hexDisc": return [(0, "Hexagon 1"), (1, "Hexagon 2"), (2, "Hexagon 3")]
        case "roundDisc": return [(4, "Player One, ability 1"), (5, "Player One, ability 2"), (7, "Player Two, ability 1"), (8, "Player Two, ability 2")]
        default: return []
        }
    }

    var body: some View {
        let onBase = owned.contains { base.position(holding: $0.url) != nil }
        Menu {
            if owned.isEmpty {
                Text("No dump of \(figure.name) imported. Import it from Emulated Devices › Skylanders Library's + or the base screen.")
            }
            ForEach(owned, id: \.url) { copy in
                if let p = base.position(holding: copy.url) {
                    Button("Remove from \(p.label)", role: .destructive) { base.remove(slot: p.slot) }
                } else {
                    ForEach(targets, id: \.slot) { t in
                        let occupant = base.positions.first { $0.slot == t.slot && $0.isOccupied }
                        Button(occupant.map { "Swap into \(t.label) (replaces \($0.name))" } ?? "Place on \(t.label)") {
                            if !base.place(copy.url, slot: t.slot) { message = base.lastError }
                        }
                    }
                }
            }
        } label: {
            HStack {
                VStack(alignment: .leading, spacing: 2) {
                    Text(figure.name)
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                        .foregroundColor(owned.isEmpty ? MuffinTheme.secondaryText : MuffinTheme.brownDarkest)
                    Text("\(figure.version).0 · #\(figure.number)\(owned.isEmpty ? "" : " · imported")")
                        .font(.system(size: 11)).foregroundColor(MuffinTheme.secondaryText)
                }
                Spacer()
                if onBase { Image(systemName: "dot.radiowaves.left.and.right").foregroundColor(MuffinTheme.accentText) }
                else if owned.isEmpty { Text("Missing").font(.system(size: 11, weight: .semibold)).foregroundColor(MuffinTheme.secondaryText) }
            }
            .contentShape(Rectangle())
        }
    }
}

/// Pick any of the nine games by hand (no game running, or browsing another game).
struct ToysGamePickerView: View {
    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                Section("Skylanders") {
                    ForEach(SkylandersGame.allCases) { game in
                        NavigationLink(game.title) { SkylandersGameMenuView(game: game) }
                    }
                }
                Section("Disney Infinity") {
                    ForEach(1...3, id: \.self) { v in
                        NavigationLink("Disney Infinity \(v).0") { InfinityGameMenuView(version: v) }
                    }
                }
            }
        }
        .navigationTitle("Choose a Game")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
    }
}

// MARK: - Entry point used by Emulated Devices

/// The top of Emulated Devices while a toys-to-life game runs: a direct link to the
/// right menu for that game, plus folder/multi-file import for both systems.
struct ToysToLifeEntrySection: View {
    let context: ToysToLifeContext
    @State private var message: String?
    @State private var importing = false

    var body: some View {
        Section {
            if let game = context.skylandersGame {
                NavigationLink { SkylandersGameMenuView(game: game) } label: {
                    Label("Skylanders \(game.title): Choose Figures", systemImage: "sparkles")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                }
            }
            if context.infinityVersion > 0 {
                NavigationLink { InfinityGameMenuView(version: context.infinityVersion) } label: {
                    Label("Disney Infinity \(context.infinityVersion).0: Choose Figures", systemImage: "hexagon")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                }
            }
            NavigationLink { ToysGamePickerView() } label: {
                Label(context.skylandersGame == nil && context.infinityVersion == 0 ? "Choose a Game's Figures" : "Browse Another Game's Figures",
                      systemImage: "books.vertical")
            }
            Button {
                DocumentImport.present(contentTypes: [.item, .folder], allowsMultipleSelection: true) { result in
                    switch result {
                    case .success(let urls) where !urls.isEmpty:
                        importing = true
                        ToysImport.runInBackground(urls) { summary in
                            importing = false
                            message = summary.text
                        }
                    case .failure(let error): message = error.localizedDescription
                    default: break
                    }
                }
            } label: {
                if importing {
                    HStack(spacing: 8) {
                        ProgressView()
                        Text("Importing…")
                    }
                } else {
                    Label("Import Figures or Folders…", systemImage: "square.and.arrow.down")
                }
            }
            .disabled(importing)
        } header: {
            Text("Toys-to-Life")
        } footer: {
            Text("Import your own dumps: 1024-byte Skylanders files (.sky, .dump, .bin) and 320-byte Disney Infinity files (.bin). Each figure gets its own folder and backups; your originals are only copied.")
        }
        .alert("Import", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("OK", role: .cancel) { message = nil }
        } message: { Text(message ?? "") }
    }
}
