// MuffinEMU — code by the MuffinEMU Development Team.
// Copyright (c) 2026 MuffinEMU Development Team.
// SPDX-License-Identifier: MPL-2.0
// This notice must be kept in any copy or derivative (MPL-2.0 §3.4).

// MuffinEMU — code by the MuffinEMU Development Team.
// Copyright (c) 2026 MuffinEMU Development Team.
// SPDX-License-Identifier: MPL-2.0
// This notice must be kept in any copy or derivative (MPL-2.0 §3.4).

import Foundation
import Combine
#if os(iOS)
import UIKit
#endif

/// Thermal settings and state that other code reads from anywhere. Outside the main-actor class below
/// so RenderScale.current and the Advanced registry can use them without hopping actors.
enum ThermalSettings {
    /// Where older builds remembered the person's Resolution while they held it at battery saver
    /// when hot. Nothing writes it any more (Resolution only scales the presented picture, so
    /// lowering it never took work off the emulated GPU); ThermalMonitor reads it once at start to
    /// give back a Resolution an older build left at battery saver.
    static let scaleKey = "muffin.thermal.scaleBeforeThrottle"

    /// Whether an older build's remembered Resolution is still stored (until ThermalMonitor restores it).
    static var isHoldingScale: Bool { UserDefaults.standard.string(forKey: scaleKey) != nil }

    /// The "Cool down starts at" choice older builds offered. The cool-down no longer depends on
    /// it (it acts only at `.critical`), and Settings no longer shows it. The key and values stay
    /// so the Advanced registry and settings backups keep accepting them.
    static let thresholdKey = "muffin.thermal.coolDownThreshold"
    static let defaultThreshold = Threshold.serious

    enum Threshold: String, CaseIterable, Identifiable {
        case serious
        case critical

        var id: String { rawValue }

        var title: String {
            switch self {
            case .serious:  return "Serious"
            case .critical: return "Critical"
            }
        }
    }

    static var threshold: Threshold {
        Threshold(rawValue: UserDefaults.standard.string(forKey: thresholdKey) ?? "") ?? defaultThreshold
    }
}

/// Reads `ProcessInfo.thermalState` and, at `.critical`, slows the emulated cores a little
/// (a short sleep per reschedule) until it cools.
///
/// It no longer touches Resolution. Resolution only scales the surface the finished picture
/// is presented into; the emulated GPU draws at the same internal resolution whatever it is
/// set to, so dropping it to battery saver when hot took no work off the emulation and was
/// measured as slightly slower. Core count is not used either: it is fixed when the title's
/// host threads start.
@MainActor
final class ThermalMonitor: ObservableObject {
    static let shared = ThermalMonitor()

    /// Whether the automatic response is armed. On by default.
    static let autoThrottleKey = "muffin.thermal.autoReduceQuality"
    static let autoThrottleDefault = true

    @Published private(set) var state: ProcessInfo.ThermalState = ProcessInfo.processInfo.thermalState

    /// The scale the user chose before an older build held Resolution at battery saver. Only
    /// read (and cleared) at start now; see `restoreScaleIfKilledWhileThrottled`.
    private var userChosenScale: RenderScale? {
        get { RenderScale(rawValue: UserDefaults.standard.string(forKey: Self.scaleBeforeThrottleKey) ?? "") }
        set {
            if let newValue {
                UserDefaults.standard.set(newValue.rawValue, forKey: Self.scaleBeforeThrottleKey)
            } else {
                UserDefaults.standard.removeObject(forKey: Self.scaleBeforeThrottleKey)
            }
        }
    }

    /// Persisted by older builds so a restore survived the app being killed while hot.
    private static let scaleBeforeThrottleKey = ThermalSettings.scaleKey
    /// Whether the cool-down is in effect: set when the critical-state sleep starts, cleared
    /// when the device has stayed below `.critical` for the cool-down delay (the sleep itself
    /// is lifted at once), when the setting is switched off, or when the title stops.
    private var isCoolingDown = false
    private var observing = false

    /// Told, in words for a player, when the automatic response starts or ends. GameManager
    /// shows it over the game. Not called for the title stopping or the setting being
    /// switched off.
    var onNotice: (@MainActor (String) -> Void)?

    private init() {}

    var autoThrottleEnabled: Bool {
        UserDefaults.standard.object(forKey: Self.autoThrottleKey) as? Bool ?? Self.autoThrottleDefault
    }

    /// Human-readable, for the device report and the launch log.
    var description: String {
        switch state {
        case .nominal:  return "nominal"
        case .fair:     return "fair"
        case .serious:  return "serious (iOS is throttling)"
        case .critical: return "critical (iOS is throttling hard)"
        @unknown default: return "unknown"
        }
    }

    /// Undoes a battery-saver hold an older build never got to release. If the key is set on a
    /// cold start, that run was killed mid-throttle and the stored render scale is the old
    /// build's, not the person's. This build never sets the key, so this runs at most once.
    private func restoreScaleIfKilledWhileThrottled() {
        guard let chosen = userChosenScale else { return }
        UserDefaults.standard.set(chosen.rawValue, forKey: RenderScale.storageKey)
        userChosenScale = nil
        cemu_bridge_log_line("iOS thermal: last run ended while throttled; restored render scale to \(chosen.rawValue)")
    }

    /// "Cool down automatically" was switched in Settings: apply it to the state the device is
    /// in now, so switching it off mid-cool-down lifts the slow-down at once.
    func settingChanged() {
        applyAutoThrottleIfNeeded()
    }

    /// Idempotent.
    func startObserving() {
        guard !observing else { return }
        observing = true
        // Before anything reads Render Scale.
        restoreScaleIfKilledWhileThrottled()
        state = ProcessInfo.processInfo.thermalState
        NotificationCenter.default.addObserver(
            forName: ProcessInfo.thermalStateDidChangeNotification,
            object: nil,
            queue: .main) { [weak self] _ in
                // Hop to the main actor rather than assuming the delivery queue.
                Task { @MainActor in self?.thermalStateChanged() }
            }
        cemu_bridge_log_line("iOS thermal: monitoring started, state \(description)")
        // A device that is already critical when monitoring starts sends no change
        // notification, so act on the state it is in now.
        applyAutoThrottleIfNeeded()
    }

    private func thermalStateChanged() {
        let newState = ProcessInfo.processInfo.thermalState
        guard newState != state else { return }
        state = newState
        cemu_bridge_log_line("iOS thermal: state changed to \(description)")
        applyAutoThrottleIfNeeded()
    }

    /// Microseconds of sleep per reschedule for each emulated core. `.serious` doesn't sleep:
    /// iOS has already lowered the clocks there. `.critical` uses a small sleep to get out of
    /// the danger zone quickly.
    private func throttleMicros(for state: ProcessInfo.ThermalState) -> UInt32 {
        switch state {
        case .serious:  return 0
        case .critical: return 125
        default:        return 0
        }
    }

    private func applyAutoThrottleIfNeeded() {
        guard autoThrottleEnabled else {
            // Turning the setting off mid-cool-down has to unwind, not freeze in place.
            cooldownTask?.cancel()
            cooldownTask = nil
            if isCoolingDown { unwind(reason: "auto cool-down turned off") }
            return
        }

        // Re-applied on every change, so the sleep starts at .critical and is lifted as soon
        // as the device drops below it.
        let micros = throttleMicros(for: state)
        cemu_bridge_set_thermal_throttle_micros(micros)

        if micros > 0 {
            cooldownTask?.cancel()
            cooldownTask = nil
            if !isCoolingDown {
                isCoolingDown = true
                cemu_bridge_log_line("iOS thermal: slowing the emulated cores (\(micros) us per reschedule) while \(description)")
                onNotice?("The device is very hot, so MuffinEMU is slowing the game a little to let it cool. It goes back to full speed when the device cools.")
            }
        } else if isCoolingDown && cooldownTask == nil {
            // The sleep is already lifted above; the notice waits until the device has stayed
            // below critical for a while, so a device hovering at the edge doesn't flood the screen.
            cooldownTask = Task { @MainActor [weak self] in
                try? await Task.sleep(nanoseconds: 30_000_000_000)
                guard let self, !Task.isCancelled else { return }
                self.cooldownTask = nil
                guard self.isCoolingDown else { return }
                self.unwind(reason: "cooled to \(self.description)")
                self.onNotice?("The device has cooled down. The game is back to full speed.")
            }
        }
    }

    private var cooldownTask: Task<Void, Never>?

    /// Ends the cool-down. Shared by cooling down and the setting being switched off.
    private func unwind(reason: String) {
        cemu_bridge_set_thermal_throttle_micros(0)
        isCoolingDown = false
        cemu_bridge_log_line("iOS thermal: released the governor (\(reason))")
    }

    /// Called when a title stops (and before a settings reset), so the governor is never left
    /// armed for the next title.
    func titleStopped() {
        cooldownTask?.cancel()
        cooldownTask = nil
        // Cleared unconditionally: the governor is a C++ atomic that outlives any one title.
        cemu_bridge_set_thermal_throttle_micros(0)
        guard isCoolingDown else { return }
        isCoolingDown = false
        cemu_bridge_log_line("iOS thermal: title stopped during a cool-down; governor released")
    }
}
