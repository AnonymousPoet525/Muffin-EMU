// MuffinEMU — Skylanders library and portal manager: views.
// SPDX-License-Identifier: MPL-2.0
//
// Reached from Emulated Devices (top bar while a game runs, or Settings). Works on the
// same emulated portal and the same figure folder as the slot-based screen there.

import Combine
import SwiftUI
import UniformTypeIdentifiers

// MARK: - Library root

struct SkylandersLibraryView: View {
    @StateObject private var library = SkylanderLibrary()
    @StateObject private var portal = SkylanderPortalModel()
    @State private var category = SkylanderCategory.all
    @State private var search = ""
    @State private var message: String?

    private let ticker = Timer.publish(every: 1, on: .main, in: .common).autoconnect()

    private var shown: [SkylanderFigureInfo] {
        library.figures.filter { f in
            category.contains(f) && (search.isEmpty
                || f.displayName.localizedCaseInsensitiveContains(search)
                || f.name.localizedCaseInsensitiveContains(search)
                || f.element.localizedCaseInsensitiveContains(search)
                || String(f.figureID) == search)
        }
    }

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                SkylanderPortalSection(portal: portal)

                Section {
                    NavigationLink { SkylanderTrapsView(library: library, portal: portal) } label: {
                        Label("Trap Team Traps", systemImage: "hourglass")
                    }
                    NavigationLink { SkylanderImaginatorsView(library: library, portal: portal) } label: {
                        Label("Imaginators: Crystals & Senseis", systemImage: "diamond")
                    }
                    NavigationLink { SkylandersGameSetupView() } label: {
                        Label("Game Setup (all six games)", systemImage: "gamecontroller")
                    }
                }

                Section {
                    Picker("Show", selection: $category) {
                        ForEach(SkylanderCategory.allCases) { Text($0.title).tag($0) }
                    }
                    .pickerStyle(.menu)
                    .tint(MuffinTheme.accentText)

                    if library.isScanning && library.figures.isEmpty {
                        HStack { ProgressView(); Text("Reading figures…").foregroundColor(MuffinTheme.secondaryText) }
                    } else if shown.isEmpty {
                        ScreenEmptyState(
                            systemImage: library.figures.isEmpty ? "tray" : "magnifyingglass",
                            headline: library.figures.isEmpty ? "No figures yet" : "No matches",
                            message: library.figures.isEmpty
                                ? "Import your own .sky dumps with the + button. MuffinEMU doesn't include any figures."
                                : "Nothing in \(category.title) matches."
                        )
                        .listRowBackground(Color.clear)
                    } else {
                        ForEach(shown) { figure in
                            SkylanderFigureRow(figure: figure, portal: portal, library: library)
                        }
                    }
                } header: {
                    Text("\(category.title) · \(shown.count)")
                }
            }
            .searchable(text: $search, prompt: "Search names, elements or IDs")
        }
        .navigationTitle("Skylanders")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        #if os(iOS)
        .navigationBarTitleDisplayMode(.inline)
        #endif
        .toolbar {
            ToolbarItem(placement: .primaryAction) {
                Button { importFigures() } label: { Image(systemName: "plus") }
                    .accessibilityLabel("Import .sky figures")
            }
        }
        .onAppear {
            library.reload()
            portal.refresh()
        }
        .onReceive(ticker) { _ in portal.refresh() }
        .alert("Skylanders", isPresented: Binding(get: { message != nil || portal.lastError != nil },
                                                   set: { if !$0 { message = nil; portal.lastError = nil } })) {
            Button("OK", role: .cancel) { message = nil; portal.lastError = nil }
        } message: {
            Text(message ?? portal.lastError ?? "")
        }
    }

    private func importFigures() {
        DocumentImport.present(contentTypes: [.item], allowsMultipleSelection: true) { result in
            switch result {
            case .failure(let error):
                message = error.localizedDescription
            case .success(let urls):
                guard !urls.isEmpty else { return }
                SkylanderLibrary.importInBackground(urls) { outcomes in
                    var added = 0, existing = 0
                    var problems: [String] = []
                    for outcome in outcomes {
                        switch outcome {
                        case .imported: added += 1
                        case .alreadyInLibrary: existing += 1
                        case .rejected(let reason): problems.append(reason)
                        }
                    }
                    // one rescan (metadata only, cached, off the main thread) instead of a sort per file
                    if added > 0 { library.reload() }
                    var parts: [String] = []
                    if added > 0 { parts.append("Imported \(added) figure\(added == 1 ? "" : "s").") }
                    if existing > 0 { parts.append("\(existing) already in the library (kept as is).") }
                    parts.append(contentsOf: problems.prefix(5))
                    if problems.count > 5 { parts.append("…and \(problems.count - 5) more problems.") }
                    message = parts.joined(separator: "\n")
                }
            }
        }
    }
}

// MARK: - Portal section

struct SkylanderPortalSection: View {
    @ObservedObject var portal: SkylanderPortalModel

    var body: some View {
        Section {
            if !cemu_bridge_emulate_skylander_portal() {
                ScreenStatusCallout(tone: .warning,
                                    message: "The emulated portal is off. Turn on Emulate Device for the Skylanders Portal, then start the game.")
            }
            if portal.occupied.isEmpty {
                Text("No figures on the portal.")
                    .font(.system(size: 14))
                    .foregroundColor(MuffinTheme.secondaryText)
            } else {
                ForEach(portal.occupied) { slot in
                    HStack(spacing: 10) {
                        ScreenSlotBadge(label: slot.portalPosition >= 0 ? "\(slot.portalPosition + 1)" : "–", isFilled: slot.present)
                        VStack(alignment: .leading, spacing: 2) {
                            Text(slot.name.isEmpty ? URL(fileURLWithPath: slot.path).deletingPathExtension().lastPathComponent : slot.name)
                                .font(.system(size: 15, weight: .semibold, design: .rounded))
                            Text(slot.statusText)
                                .font(.system(size: 12))
                                .foregroundColor(slot.saveFailed ? MuffinTheme.alertText : MuffinTheme.secondaryText)
                        }
                        Spacer(minLength: 0)
                        Button("Remove", role: .destructive) { portal.remove(uiSlot: slot.uiSlot) }
                            .buttonStyle(ScreenRowActionStyle(isDestructive: true))
                    }
                }
                if portal.occupied.count > 1 {
                    Button("Remove All", role: .destructive) { portal.removeAll() }
                }
            }
            if portal.trapLightColor != 0 {
                HStack {
                    Circle().fill(Color(rgb: portal.trapLightColor)).frame(width: 14, height: 14)
                    Text("Trap light (set by the game)")
                        .font(.system(size: 12))
                        .foregroundColor(MuffinTheme.secondaryText)
                }
            }
        } header: {
            Text("Portal of Power")
        } footer: {
            Text("Figures are saved after every change the game makes, and backed up before each placement. Swap a figure by removing it and placing another; games notice within a second.")
        }
    }
}

extension Color {
    init(rgb: UInt32) {
        self.init(red: Double((rgb >> 16) & 0xFF) / 255, green: Double((rgb >> 8) & 0xFF) / 255, blue: Double(rgb & 0xFF) / 255)
    }
}

// MARK: - Row

struct SkylanderFigureRow: View {
    let figure: SkylanderFigureInfo
    @ObservedObject var portal: SkylanderPortalModel
    @ObservedObject var library: SkylanderLibrary

    var body: some View {
        let onPortal = portal.slot(holding: figure.url) != nil
        NavigationLink {
            SkylanderFigureDetailView(url: figure.url, library: library, portal: portal)
        } label: {
            HStack(spacing: 10) {
                Image(systemName: figure.systemImage)
                    .frame(width: 24)
                    .foregroundColor(MuffinTheme.accentText)
                VStack(alignment: .leading, spacing: 2) {
                    Text(figure.displayName)
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                    Text(subtitle)
                        .font(.system(size: 12))
                        .foregroundColor(figure.warnings.isEmpty ? MuffinTheme.secondaryText : MuffinTheme.cautionText)
                }
                Spacer(minLength: 0)
                if onPortal {
                    Image(systemName: "dot.radiowaves.left.and.right")
                        .foregroundColor(MuffinTheme.accentText)
                        .accessibilityLabel("On the portal")
                }
            }
        }
        .swipeActions(edge: .trailing) {
            if onPortal {
                Button("Remove") { portal.remove(figure.url) }.tint(.red)
            } else {
                Button("Place") { portal.place(figure.url) }.tint(.green)
            }
        }
    }

    private var subtitle: String {
        if !figure.readable { return figure.error ?? "Unreadable" }
        var parts = [figure.kindName, figure.gameName]
        if figure.element != "Unknown" { parts.append(figure.element) }
        if figure.isTrap {
            parts.append(figure.villains.first.map { "holds \($0.name)" } ?? "empty")
        }
        if !figure.warnings.isEmpty { parts.append("check details") }
        return parts.joined(separator: " · ")
    }
}

// MARK: - Detail

struct SkylanderFigureDetailView: View {
    let url: URL
    @ObservedObject var library: SkylanderLibrary
    @ObservedObject var portal: SkylanderPortalModel
    @State private var info: SkylanderFigureInfo?
    @State private var message: String?

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                if let info {
                    content(info)
                } else {
                    ProgressView()
                }
            }
        }
        .navigationTitle(info?.displayName ?? "Figure")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        #if os(iOS)
        .navigationBarTitleDisplayMode(.inline)
        #endif
        .onAppear(perform: reload)
        .onReceive(portal.$slots) { _ in
            // Saves land on disk as the game writes; re-read so villains/progress are current.
            if let slot = portal.slot(holding: url), slot.saveCount > 0 { reload() }
        }
        .alert("Skylanders", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("OK", role: .cancel) { message = nil }
        } message: { Text(message ?? "") }
    }

    private func reload() {
        let fresh = SkylanderFigureInfo.inspect(url)
        if fresh != info { info = fresh; library.update(url) }
    }

    @ViewBuilder
    private func content(_ f: SkylanderFigureInfo) -> some View {
        let slot = portal.slot(holding: url)

        Section {
            LabeledRow("Figure", f.name.isEmpty ? "Unknown" : f.name)
            LabeledRow("Type", f.kindName)
            LabeledRow("Game", f.gameName)
            if f.element != "Unknown" { LabeledRow("Element", f.element) }
            if f.lightCore { LabeledRow("Edition", "LightCore") }
            LabeledRow("Progress", f.blank ? "Never used in a game" : "Has saved progress")
        }

        Section {
            if let slot {
                LabeledRow("Status", slot.statusText)
                Button("Remove from Portal", role: .destructive) { portal.remove(uiSlot: slot.uiSlot) }
            } else {
                Button("Place on Portal") {
                    if portal.place(url) { message = nil } else { message = portal.lastError }
                }
                .disabled(!f.readable)
            }
        } header: { Text("Portal") }

        if f.isTrap {
            Section {
                if f.villains.isEmpty {
                    Text(f.blank ? "This trap has never been used." : "No villain is stored in this trap.")
                        .foregroundColor(MuffinTheme.secondaryText)
                }
                ForEach(Array(f.villains.enumerated()), id: \.offset) { index, villain in
                    HStack {
                        Text(villain.name)
                            .font(.system(size: 15, weight: index == 0 ? .semibold : .regular, design: .rounded))
                        Spacer()
                        if villain.evolved { Text("Evolved").font(.system(size: 12)).foregroundColor(MuffinTheme.accentText) }
                        if index == 0 { Text("In trap").font(.system(size: 12)).foregroundColor(MuffinTheme.secondaryText) }
                    }
                }
                if f.villainCount > 6 {
                    Text("The trap reports \(f.villainCount) villains; only six slots exist, so the rest are not shown.")
                        .font(.system(size: 12)).foregroundColor(MuffinTheme.cautionText)
                }
            } header: { Text("Captured Villains") } footer: {
                Text("Villains live inside this trap's own file. Whatever the game captures or releases is saved straight back here, and the file is backed up before every placement.")
            }
        }

        if f.isSwapHalf {
            SwapForcePairingSection(figure: f, library: library, portal: portal)
        }

        if f.isCrystal {
            Section {
                Text("Your Imaginator is stored in this crystal's file. Place it in Imaginators to create or play your character; the game saves changes back to this crystal only.")
                    .font(.system(size: 13))
                if f.blank {
                    ScreenStatusCallout(tone: .warning,
                                        message: "This crystal was made in MuffinEMU. Imaginators accepts it only with the Signature Patch on (Imaginators › Signature Patch). Not yet verified on a real iPhone.")
                }
            } header: { Text("Creation Crystal") }
        }

        if !f.warnings.isEmpty {
            Section {
                ForEach(f.warnings, id: \.self) { ScreenStatusCallout(tone: .warning, message: $0) }
            } header: { Text("Checks") }
        }

        Section {
            Button("Back Up Now") {
                message = SkylanderLibrary.backUp(url) ?? "Backed up (or unchanged since the last backup)."
            }
            NavigationLink("Backups & Restore") { SkylanderBackupsView(figure: url, portal: portal) }
            Button("Export Figure…") {
                DocumentImport.presentExport([url]) { result in
                    if case .failure(let error) = result { message = error.localizedDescription }
                }
            }
        } header: { Text("Your Data") }

        Section {
            LabeledRow("Figure ID", "\(f.figureID)")
            LabeledRow("Variant", String(format: "0x%04X", f.variant))
            LabeledRow("Serial", f.uid)
            LabeledRow("Header checksum", f.headerChecksumOK ? "OK" : "Mismatch")
            ForEach(0..<2, id: \.self) { i in
                let a = f.areas[i]
                LabeledRow("Save copy \(i + 1)\(f.activeArea == i ? " (newest)" : "")",
                           a.used ? (a.isHealthy ? "OK · #\(a.counter)" : "Checksum mismatch") : "Empty")
            }
            LabeledRow("File", url.lastPathComponent)
        } header: { Text("Technical") }
    }
}

private struct LabeledRow: View {
    let title: String
    let value: String
    init(_ title: String, _ value: String) { self.title = title; self.value = value }
    var body: some View {
        HStack {
            Text(title).font(.system(size: 14))
            Spacer()
            Text(value).font(.system(size: 14)).foregroundColor(MuffinTheme.secondaryText).multilineTextAlignment(.trailing)
        }
    }
}

// MARK: - Swap Force

private struct SwapForcePairingSection: View {
    let figure: SkylanderFigureInfo
    @ObservedObject var library: SkylanderLibrary
    @ObservedObject var portal: SkylanderPortalModel

    private var wantsKind: String { figure.kind == "swapTop" ? "swapBottom" : "swapTop" }
    private var others: [SkylanderFigureInfo] { library.figures.filter { $0.kind == wantsKind } }

    var body: some View {
        Section {
            if let partner = figure.partnerName {
                LabeledRow("Matching half", partner)
            }
            if others.isEmpty {
                Text("Import a \(wantsKind == "swapTop" ? "top" : "bottom") half to combine with this one.")
                    .foregroundColor(MuffinTheme.secondaryText)
            }
            ForEach(others) { other in
                Button {
                    // Both halves sit on the portal as separate figures; the game combines them.
                    if portal.place(figure.url) { portal.place(other.url) }
                } label: {
                    HStack {
                        Text("Place with \(other.displayName)")
                        Spacer()
                        if portal.slot(holding: other.url) != nil {
                            Image(systemName: "dot.radiowaves.left.and.right")
                        }
                    }
                }
            }
        } header: { Text("Swap Force") } footer: {
            Text("Each half keeps its own file and progress. Any top works with any bottom.")
        }
    }
}

// MARK: - Backups

struct SkylanderBackupsView: View {
    let figure: URL
    @ObservedObject var portal: SkylanderPortalModel
    @State private var backups: [URL] = []
    @State private var pending: URL?
    @State private var message: String?

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                if portal.slot(holding: figure) != nil {
                    ScreenStatusCallout(tone: .warning, message: "Remove the figure from the portal before restoring.")
                }
                if backups.isEmpty {
                    Text("No backups yet. One is made automatically the first time the figure is placed.")
                        .foregroundColor(MuffinTheme.secondaryText)
                }
                ForEach(backups, id: \.self) { backup in
                    Button {
                        pending = backup
                    } label: {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(label(for: backup)).font(.system(size: 14, weight: .semibold, design: .rounded))
                            Text(SkylanderFigureInfo.inspect(backup).villains.first.map { "Trap holds \($0.name)" } ?? backup.lastPathComponent)
                                .font(.system(size: 11)).foregroundColor(MuffinTheme.secondaryText)
                        }
                    }
                }
            }
        }
        .navigationTitle("Backups")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        .onAppear { backups = SkylanderLibrary.backups(for: figure) }
        .confirmationDialog("Restore this backup?", isPresented: Binding(get: { pending != nil }, set: { if !$0 { pending = nil } }),
                            titleVisibility: .visible) {
            Button("Restore") {
                if let pending {
                    message = SkylanderLibrary.restore(figure, from: pending) ?? "Restored. The figure's previous contents were backed up first."
                    backups = SkylanderLibrary.backups(for: figure)
                }
                pending = nil
            }
            Button("Cancel", role: .cancel) { pending = nil }
        } message: {
            Text("The figure's current contents are backed up before they are replaced.")
        }
        .alert("Backups", isPresented: Binding(get: { message != nil }, set: { if !$0 { message = nil } })) {
            Button("OK", role: .cancel) { message = nil }
        } message: { Text(message ?? "") }
    }

    private func label(for url: URL) -> String {
        let stem = figure.deletingPathExtension().lastPathComponent + " - "
        let name = url.deletingPathExtension().lastPathComponent
        let rest = name.hasPrefix(stem) ? String(name.dropFirst(stem.count)) : name
        return rest == "original" ? "Original (first time it was placed)" : rest
    }
}

// MARK: - Trap Team

struct SkylanderTrapsView: View {
    @ObservedObject var library: SkylanderLibrary
    @ObservedObject var portal: SkylanderPortalModel

    private var traps: [SkylanderFigureInfo] { library.figures.filter { $0.isTrap } }
    private var elements: [String] { Array(Set(traps.map { $0.element })).sorted() }

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                SkylanderPortalSection(portal: portal)
                if traps.isEmpty {
                    ScreenEmptyState(systemImage: "hourglass", headline: "No traps",
                                     message: "Import your trap dumps from the library's + button.")
                        .listRowBackground(Color.clear)
                }
                ForEach(elements, id: \.self) { element in
                    Section {
                        ForEach(traps.filter { $0.element == element }) { trap in
                            SkylanderFigureRow(figure: trap, portal: portal, library: library)
                        }
                    } header: { Text("\(element) traps") }
                }
            }
        }
        .navigationTitle("Trap Team Traps")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
    }
}

// MARK: - Imaginators

struct SkylanderImaginatorsView: View {
    @ObservedObject var library: SkylanderLibrary
    @ObservedObject var portal: SkylanderPortalModel
    @State private var patch: SkylandersGraphicPack?
    @State private var patchOn = false
    @State private var creating = false

    private var crystals: [SkylanderFigureInfo] { library.figures.filter { $0.isCrystal } }
    private var senseis: [SkylanderFigureInfo] { library.figures.filter { $0.isSensei } }

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                SkylanderPortalSection(portal: portal)

                Section {
                    if let patch {
                        Toggle("Signature Patch", isOn: $patchOn)
                            .tint(MuffinTheme.accentText)
                            .onChange(of: patchOn) { on in
                                patch.setEnabled(on)
                                self.patch = SkylandersGraphicPack.find(named: "Signature Patch", for: .imaginators)
                            }
                    } else {
                        Text("Download the community graphic packs (Settings › Graphic Packs) to get the Signature Patch.")
                            .foregroundColor(MuffinTheme.secondaryText)
                    }
                } header: { Text("Signature Patch") } footer: {
                    Text("Imaginators only accepts figures carrying a factory signature, which only real, dumped figures have. This community patch (cemu_graphic_packs, for game versions 1.0.0, 1.1.0 and the demo) skips that check so crystals made in MuffinEMU work. It does not change real dumps. Takes effect the next time Imaginators starts.")
                }

                Section {
                    Button { creating = true } label: { Label("New Creation Crystal", systemImage: "plus.diamond") }
                    if crystals.isEmpty {
                        Text("No crystals yet. Import dumps of your own crystals, or make a new one.")
                            .foregroundColor(MuffinTheme.secondaryText)
                    }
                    ForEach(crystals) { SkylanderFigureRow(figure: $0, portal: portal, library: library) }
                } header: { Text("Creation Crystals") } footer: {
                    Text("Every crystal is its own file with its own backups, so a new crystal never replaces another one or the Imaginator stored in it.")
                }

                Section {
                    if senseis.isEmpty {
                        Text("No Senseis imported.").foregroundColor(MuffinTheme.secondaryText)
                    }
                    ForEach(senseis) { SkylanderFigureRow(figure: $0, portal: portal, library: library) }
                } header: { Text("Senseis") }
            }
        }
        .navigationTitle("Imaginators")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
        .onAppear {
            patch = SkylandersGraphicPack.find(named: "Signature Patch", for: .imaginators)
            patchOn = patch?.enabled ?? false
        }
        .sheet(isPresented: $creating) {
            NewCreationCrystalView(library: library, portal: portal)
        }
    }
}

struct NewCreationCrystalView: View {
    @ObservedObject var library: SkylanderLibrary
    @ObservedObject var portal: SkylanderPortalModel
    @Environment(\.dismiss) private var dismiss
    @State private var name = ""
    @State private var crystalID = 680
    @State private var placeNow = true
    @State private var error: String?

    /// Element order of IDs 680-689 (same order as Trap Team traps 210-219).
    static let elements = ["Magic", "Water", "Air", "Undead", "Tech", "Fire", "Earth", "Life", "Dark", "Light"]

    var body: some View {
        NavigationView {
            Form {
                Section {
                    TextField("Name (e.g. My Fire Knight)", text: $name)
                        .autocorrectionDisabled()
                } footer: {
                    Text("The name is just the file name, so you can tell your crystals apart.")
                }
                Section {
                    Picker("Element", selection: $crystalID) {
                        ForEach(Array(Self.elements.enumerated()), id: \.offset) { index, element in
                            Text(element).tag(680 + index)
                        }
                    }
                } footer: {
                    Text("Creation Crystal IDs 680-689 are the ten elements (checked against real crystals).")
                }
                Section {
                    Toggle("Place on the portal now", isOn: $placeNow)
                }
                Section {
                    ScreenStatusCallout(tone: .warning,
                                        message: "Needs the Signature Patch. Crystals made in an emulator have no factory signature. Not yet verified in-game on iPhone.")
                }
                if let error {
                    Section { ScreenStatusCallout(tone: .warning, message: error) }
                }
            }
            .navigationTitle("New Creation Crystal")
            #if os(iOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) { Button("Create") { create() } }
            }
        }
        .navigationViewStyle(.stack)
    }

    private func create() {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        do {
            let element = Self.elements.indices.contains(crystalID - 680) ? Self.elements[crystalID - 680] : "\(crystalID)"
            // Use a real crystal's shape variant for this element (e.g. 0x520F Reactor)
            // rather than 0, which no factory crystal carries.
            let variant = SkylanderCatalog.browse(game: .imaginators, element: nil, kind: "crystal", showAll: true)
                .flatMap { $0.figures }
                .first { $0.id == crystalID }?.variant ?? 0
            let file = try SkylanderLibrary.createFigure(id: UInt16(crystalID), variant: UInt16(variant),
                                                         name: trimmed.isEmpty ? "\(element) Creation Crystal" : trimmed)
            library.update(file)
            if placeNow && !portal.place(file) {
                error = "Crystal created, but it couldn't be placed: \(portal.lastError ?? "unknown error")"
                return
            }
            dismiss()
        } catch {
            self.error = error.localizedDescription
        }
    }
}

// MARK: - Game setup

struct SkylandersGameSetupView: View {
    @State private var refreshToken = 0

    var body: some View {
        ZStack {
            MuffinTheme.backgroundGradient.ignoresSafeArea()
            List {
                ForEach(SkylandersGame.allCases) { game in
                    Section {
                        Text(game.portalNotes).font(.system(size: 13))
                        if let pack = game.portalPack {
                            PackToggleRow(game: game, packName: pack.name, why: pack.why, refreshToken: $refreshToken)
                        }
                        Text("Title IDs: " + game.titleIDs.map { $0.uppercased() }.joined(separator: ", "))
                            .font(.system(size: 11, design: .monospaced))
                            .foregroundColor(MuffinTheme.secondaryText)
                    } header: { Text(game.title) }
                }
            }
        }
        .navigationTitle("Game Setup")
        .muffinOpaqueNavigationBar(MuffinTheme.formGround)
    }
}

private struct PackToggleRow: View {
    let game: SkylandersGame
    let packName: String
    let why: String
    @Binding var refreshToken: Int
    @State private var pack: SkylandersGraphicPack?
    @State private var isOn = false

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            if pack != nil {
                Toggle(packName, isOn: $isOn)
                    .tint(MuffinTheme.accentText)
                    .onChange(of: isOn) { on in
                        pack?.setEnabled(on)
                        refreshToken += 1
                    }
            } else {
                Text("\(packName): not installed. Download the community graphic packs in Settings › Graphic Packs.")
                    .font(.system(size: 13))
                    .foregroundColor(MuffinTheme.cautionText)
            }
            Text(why).font(.system(size: 11)).foregroundColor(MuffinTheme.secondaryText)
        }
        .onAppear {
            pack = SkylandersGraphicPack.find(named: packName, for: game)
            isOn = pack?.enabled ?? false
        }
    }
}
