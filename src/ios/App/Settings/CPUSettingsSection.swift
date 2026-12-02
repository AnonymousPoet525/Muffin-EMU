import SwiftUI

/// First section in the Form: whether the recompiler is running is decided by how the app
/// was launched, and matters more to speed than anything below it.
struct CPUSettingsSection: View {
    // Must keep matching GameManager's defaults for the same keys: the engine reads
    // them at title start, and a disagreement here would show a switch in the wrong
    // position.
    @AppStorage("muffin.cpu.recompiler") private var recompilerEnabled = true
    @AppStorage("muffin.cpu.favourAccuracy") private var favourAccuracy = false
    @AppStorage(FavourPerformance.storageKey) private var favourPerformance = FavourPerformance.defaultValue
    @AppStorage(OneCoreMode.storageKey) private var oneCoreMode = OneCoreMode.defaultValue
    @AppStorage(CoreMode.storageKey) private var coreModeRaw = CoreMode.current.rawValue
    @AppStorage(ThermalMonitor.autoThrottleKey) private var autoReduceWhenHot = ThermalMonitor.autoThrottleDefault
    @ObservedObject private var thermal = ThermalMonitor.shared
    @AppStorage(HeatDisplayMode.storageKey) private var heatDisplayMode = HeatDisplayMode.word.rawValue
    @AppStorage(SettingsMode.storageKey) private var settingsModeRaw = SettingsMode.defaultValue.rawValue
    @AppStorage(MemoryProfileSetting.storageKey) private var memoryProfileRaw = MemoryProfileSetting.defaultValue.rawValue
    @AppStorage(CompactJitSetting.storageKey) private var compactJit = CompactJitSetting.defaultValue

    @State private var coreWarning: CoreMode?

    private var advanced: Bool { SettingsMode.isAdvanced(raw: settingsModeRaw) }

    private var selectedModeUnavailable: Bool { advanced && !(CoreMode(rawValue: coreModeRaw)?.isAvailable ?? true) }

    var body: some View {
        Section {
            CPUModeRow()

            // On by default. Without a JIT enabler the bridge falls back to the interpreter.
            Toggle(isOn: $recompilerEnabled) {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Use the recompiler (JIT)")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                    Text("The fast way to run games. Needs a JIT enabler; without one the slow interpreter runs instead.")
                        .font(.system(size: 12))
                        .foregroundColor(MuffinTheme.secondaryText)
                }
            }
            .tint(MuffinTheme.accentText)
            .onChange(of: recompilerEnabled) { newValue in
                cemu_bridge_set_recompiler_enabled(newValue)
            }

            // Advanced mode only: Basic keeps these at their defaults (see AdvancedSettings).
            if advanced {
                Toggle(isOn: $favourAccuracy) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Favour accuracy")
                            .font(.system(size: 15, weight: .semibold, design: .rounded))
                        Text(favourAccuracy
                             ? "Slower but more accurate: one CPU core and stricter GPU syncing."
                             : "Faster, with some accuracy shortcuts.")
                            .font(.system(size: 12))
                            .foregroundColor(MuffinTheme.secondaryText)
                    }
                }
                .tint(MuffinTheme.accentText)
                .onChange(of: favourAccuracy) { newValue in
                    cemu_bridge_set_favour_accuracy(newValue)
                    // Opposite trades, so turning one on turns the other off.
                    if newValue { favourPerformance = false }
                }

                Toggle(isOn: $favourPerformance) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Favour performance")
                            .font(.system(size: 15, weight: .semibold, design: .rounded))
                        Text(favourPerformance
                             ? "As fast as possible: a softer picture, rougher lighting in some games, and shaders that may pop in."
                             : "Off: the normal balance of speed and quality.")
                            .font(.system(size: 12))
                            .foregroundColor(MuffinTheme.secondaryText)
                    }
                }
                .tint(MuffinTheme.accentText)
                .onChange(of: favourPerformance) { newValue in
                    cemu_bridge_set_favour_performance(newValue)
                    if newValue { favourAccuracy = false }
                }

                // See OneCoreMode in RenderScale.swift.
                Toggle(isOn: $oneCoreMode) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("One-core mode")
                            .font(.system(size: 15, weight: .semibold, design: .rounded))
                        Text(oneCoreMode
                             ? "One CPU core, whatever CPU cores is set to below."
                             : "Follows the CPU cores setting below.")
                            .font(.system(size: 12))
                            .foregroundColor(MuffinTheme.secondaryText)
                    }
                }
                .tint(MuffinTheme.accentText)
                .onChange(of: oneCoreMode) { newValue in
                    cemu_bridge_set_low_power_mode(newValue)
                }

                // Auto by default: decides per game from its profile, this device's performance cores and
                // its thermal state, and leans to one core (see CoreMode in RenderScale.swift).
                VStack(alignment: .leading, spacing: 6) {
                    HStack {
                        Text("CPU cores")
                            .font(.system(size: 15, weight: .semibold, design: .rounded))
                        Spacer()
                        Picker("CPU cores", selection: $coreModeRaw) {
                            ForEach(CoreMode.listed) { mode in
                                Text(mode.isAvailable ? mode.title : mode.title + ", may not work").tag(mode.rawValue)
                            }
                        }
                        .pickerStyle(.menu)
                        // The row's own Text is the label; a menu picker in a Form row prints its label as well.
                        .labelsHidden()
                        .tint(MuffinTheme.accentText)
                        .disabled(!CoreMode.hasMultiOption && !advanced)
                    }
                    Text(!CoreMode.hasMultiOption && !advanced
                         ? DeviceCapabilities.oneCoreOnlyText
                         : CoreMode.resolved(CoreMode(rawValue: coreModeRaw) ?? CoreMode.defaultValue).summary
                            + (selectedModeUnavailable ? " May not work on this device." : ""))
                        .font(.system(size: 12))
                        .foregroundColor(selectedModeUnavailable ? .orange : .secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .onChange(of: coreModeRaw) { newValue in
                    let mode = CoreMode(rawValue: newValue) ?? CoreMode.defaultValue
                    cemu_bridge_set_cpu_core_mode(CoreMode.resolved(mode).bridgeValue)
                    if advanced, !mode.isAvailable { coreWarning = mode }
                }
                .alert("May not work on this device", isPresented: Binding(
                    get: { coreWarning != nil },
                    set: { if !$0 { coreWarning = nil } }
                ), presenting: coreWarning) { _ in
                    Button("OK", role: .cancel) { }
                } message: { mode in
                    Text(mode.limitWarning)
                }
                .onAppear {
                    if !advanced, let saved = CoreMode(rawValue: coreModeRaw), !saved.isAvailable {
                        coreModeRaw = CoreMode.resolved(saved).rawValue
                    }
                }
            }

            // On by default. Only acts at .critical, with a short sleep per reschedule on the
            // emulated cores (see ThermalMonitor). It never changes Resolution: that only scales
            // the presented picture and takes no work off the emulation.
            Toggle(isOn: $autoReduceWhenHot) {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Cool down automatically")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                    Text("When iOS reports the device is critically hot, slows the emulated CPU a little until it cools. Resolution is left alone.")
                        .font(.system(size: 12))
                        .foregroundColor(MuffinTheme.secondaryText)
                }
            }
            .tint(MuffinTheme.accentText)
            .onChange(of: autoReduceWhenHot) { _ in
                thermal.settingChanged()
            }

            // Memory profile: real budgets in the core (DeviceCaps::MemoryProfile), applied at the next game start.
            VStack(alignment: .leading, spacing: 4) {
                Picker(selection: $memoryProfileRaw) {
                    ForEach(MemoryProfileSetting.allCases) { profile in
                        Text(profile.title).tag(profile.rawValue)
                    }
                } label: {
                    Text("Memory profile")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                }
                .pickerStyle(.menu)
                .tint(MuffinTheme.accentText)
                .onChange(of: memoryProfileRaw) { newValue in
                    _ = cemu_bridge_set_memory_profile(Int32(newValue)) // applies now if no game is running
                }
                Text((MemoryProfileSetting(rawValue: memoryProfileRaw) ?? .balanced).summary)
                    .font(.system(size: 12))
                    .foregroundColor(MuffinTheme.secondaryText)
                    .fixedSize(horizontal: false, vertical: true)
            }

            // Compact recompiler memory: the dual-mapped code arena on iOS 18 and earlier (CemuBridge.h).
            VStack(alignment: .leading, spacing: 4) {
                Toggle(isOn: $compactJit) {
                    Text("Compact recompiler memory (experimental)")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                }
                .tint(MuffinTheme.accentText)
                Text(CompactJitSetting.summary)
                    .font(.system(size: 12))
                    .foregroundColor(MuffinTheme.secondaryText)
                    .fixedSize(horizontal: false, vertical: true)
            }

            // Memory headroom. If the JIT's memory reservation fails, the recompiler is switched
            // off and the interpreter runs, so the arena size shows whether the memory
            // entitlements were honoured on this device.
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Image(systemName: "memorychip")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(MuffinTheme.brownMid)
                    .frame(width: 20)
                VStack(alignment: .leading, spacing: 2) {
                    Text("Memory")
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                    Text(String(cString: cemu_bridge_memory_headroom_summary()))
                        .font(.system(size: 12))
                        .foregroundColor(MuffinTheme.secondaryText)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }

            // What iOS reports for the device's thermal state.
            HStack(spacing: 10) {
                Image(systemName: "thermometer.medium")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundColor(MuffinTheme.brownMid)
                    .frame(width: 20)
                Text("Device heat")
                    .font(.system(size: 15, weight: .semibold, design: .rounded))
                Spacer(minLength: 12)
                HeatStatusBadge()
            }
            .frame(minHeight: 30)

            // Only shown when a numeric temperature is actually available.
            if HeatStatus.hasRealTemperature {
                Picker("Show as", selection: $heatDisplayMode) {
                    ForEach(HeatDisplayMode.allCases) { mode in
                        Text(mode.title).tag(mode.rawValue)
                    }
                }
                .pickerStyle(.segmented)
            }
        } header: {
            SettingsSectionHeader("CPU", icon: "cpu", accent: .core)
        } footer: {
            InfoButton.footer(
                "Changes to the CPU switches apply the next time you start a game. Cool down automatically only acts when the device is critically hot; One-core mode is the always-on way to run cooler.",
                title: "CPU",
                text: "The recompiler needs a JIT enabler (StikJIT, SideStore or LiveContainer). Without one the interpreter runs instead, which is much slower; the CPU line above shows which you got.\n\nFavour accuracy is slower but can fix a game that glitches, desyncs or crashes. It also builds every shader before it is needed, whatever Compile shaders in the background is set to.\n\nFavour performance is the opposite trade: everything runs as fast as MuffinEMU can make it, and some quality goes. The picture is shown at Balanced at most with linear scaling, so it's softer (this changes only the presented picture, not the resolution the game is drawn at). Shaders skip the Wii U's exact multiply rule, which is faster but can make lighting or shadows look wrong in some games. Shaders always compile in the background, so things can pop in for a moment instead of the game pausing. Crash reports carry less detail. Favour accuracy and Favour performance turn each other off, and a game set to favour accuracy in its own options still does.\n\nCool down automatically acts when iOS reports the device is critically hot (Device heat shows that same state): it slows the emulated CPU a little until the device drops below critical, and tells you when it starts and when the device has cooled. It does not change Resolution, which only sets the size the picture is shown at and would not take any work off the game. When iOS reports Serious, iOS itself is already slowing the device, and MuffinEMU leaves things as they are.\n\nThe recompiler, Favour accuracy, Favour performance, One-core mode and CPU cores apply the next time you start a game.")
        }
        .foregroundColor(MuffinTheme.brownDarkest)
    }
}

/// Reports whether this launch got the PPC recompiler or the interpreter, and why. The
/// bridge decides once at engine init, so a plain `let` read is correct.
private struct CPUModeRow: View {
    private let mode = cemu_bridge_cpu_mode()
    private let detail = String(cString: cemu_bridge_cpu_mode_detail())

    private var title: String {
        switch mode {
        case 2:  return "Recompiler (JIT)"
        case 1:  return "Interpreter"
        default: return "Not decided yet"
        }
    }

    private var tint: Color {
        // Amber rather than red for the interpreter: it is slow, but it works.
        switch mode {
        case 2:  return MuffinTheme.accentText
        case 1:  return MuffinTheme.cautionText
        default: return MuffinTheme.brownMid
        }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("CPU")
                Spacer()
                Text(title)
                    .foregroundColor(tint)
            }
            Text(detail)
                .font(.footnote)
                .foregroundColor(MuffinTheme.brownMid)
                .fixedSize(horizontal: false, vertical: true)

        }
    }
}

/// Settings > CPU > Memory profile. Pushed to the engine before every boot. What each value changes (see
/// DeviceCaps::ComputeBudgets in src/Common/DeviceCapabilities.h, and m_preferUncompressedBC in MetalCommon.h):
///   Low Memory:  buffer cache x3/4, staging chunk and readback ring halved, eviction marks 10 points earlier
///                (critical 5), idle-eviction age 2 s, and so a slightly smaller boot-headroom requirement.
///   Balanced:    the device tier's budgets unchanged.
///   Performance: staging chunk doubled (64 MB cap), eviction marks 5 points later (critical 2), idle-eviction
///                age 10 s, and BC textures decoded to uncompressed instead of re-encoded to ASTC on GPUs
///                without BC support. The buffer cache and readback ring are unchanged.
/// The summaries below must stay in step with those values.
enum MemoryProfileSetting: Int, CaseIterable, Identifiable {
    case lowMemory = 0
    case balanced = 1
    case performance = 2

    static let storageKey = "muffin.memory.profile"
    static let defaultValue = MemoryProfileSetting.balanced

    var id: Int { rawValue }

    var title: String {
        switch self {
        case .lowMemory: return "Low Memory"
        case .balanced: return "Balanced"
        case .performance: return "Performance"
        }
    }

    var summary: String {
        switch self {
        case .lowMemory:
            return "A GPU buffer cache a quarter smaller, half-size upload and readback buffers, and unused textures cleaned up sooner (while more memory is still free, and once idle for 2 seconds instead of 5). Can mean fewer out-of-memory closes in big games, at the cost of reloading textures more often, which can stutter. Applies from the next game you start."
        case .balanced:
            return "Recommended. The memory budgets chosen for this device, unchanged. Applies from the next game you start."
        case .performance:
            return "Upload buffers twice the size (up to 64 MB), unused textures kept longer (cleaned up only when less memory is free, and once idle for 10 seconds instead of 5), and on GPUs without BC texture support (such as the iPhone 11's A13) BC textures loaded uncompressed instead of re-encoded: fewer texture-load hitches, but those textures take 4 to 8 times the memory. The GPU buffer cache stays the same size. Watch for big games closing on their own on 4 GB devices. Applies from the next game you start."
        }
    }

    static func applyToBridge() {
        let raw = UserDefaults.standard.object(forKey: storageKey) as? Int ?? defaultValue.rawValue
        _ = cemu_bridge_set_memory_profile(Int32(clamping: raw))
    }

    /// The game's own memory profile (per-game options) first, Settings' choice underneath.
    static func applyToBridge(for gameID: String) {
        _ = cemu_bridge_set_memory_profile(Int32(PerGameSettingsStore.shared.effectiveMemoryProfile(for: gameID).rawValue))
    }
}
/// Settings > CPU > Compact recompiler memory (experimental). On iOS 18 and earlier the recompiler gives every translated
/// function its own 16 KB pages, which on a big game (Disney Infinity: tens of thousands of functions) can take several
/// hundred MB for far less code. On, it uses the packed code arena iOS 26 uses. Read when the recompiler starts.
enum CompactJitSetting {
    static let storageKey = "muffin.jit.compact"
    static let defaultValue = false

    static let summary = "Packs the recompiled game code together instead of giving every piece its own 16 KB of memory. Can save hundreds of MB in big games. Takes effect the next time MuffinEMU is opened. If games become very slow, your JIT setup does not support it: turn it off again."

    static func applyToBridge() {
        cemu_bridge_set_compact_jit(UserDefaults.standard.object(forKey: storageKey) as? Bool ?? defaultValue)
    }
}
