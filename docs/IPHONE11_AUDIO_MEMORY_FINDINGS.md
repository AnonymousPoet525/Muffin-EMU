# iPhone 11: audio, memory and hardware findings

Investigation of `skylanders-portal` at f72b3ad (MuffinEMU v11.8 base 80f216c). Cemu core: an older
snapshot of cemu-project/Cemu squashed into the base commit, so there is no upstream revision hash in the
history. Its `snd_core` TV path is the same as current upstream Cemu apart from upstream's later
refactors.

Primary test device, corrected on 2026-12-01: **iPhone 11** (iPhone12,1, A13 Bionic: 2 performance + 4
efficiency cores, 4-core GPU, 4 GB RAM, 1792×828).

Status labels used below:

- **Code evidence**: read from the source.
- **Likely**: the code makes it possible, but it is not measured on a device.
- **Unverified**: needs the iPhone.

---

## 1. Audio pipeline as it exists

```
guest AX voices ─► snd_core mixer (ax_mix.cpp, int32 per channel)
                 ─► AXOut_SubmitTVFrame / SubmitDRCFrame (ax_out.cpp)
                      clamp to int16, 144 frames per 3 ms AX frame, 4 frames grouped
                 ─► IAudioAPI::FeedBlock (576 frames, 16-bit signed, interleaved)
                      g_tvAudio     48 kHz, 2 ch (6 if TV channels = Surround)
                      g_padAudio    48 kHz, 2 ch (only if GamePad audio is on; off by default)
Skylander portal ─► SkylanderPortalDevice::Write (Skylander.cpp)
                      g_portalAudio 8 kHz, 1 ch, 32 frames per block (Trap Team speaker)
                 ─► IOSAudioAPI (iOSAudioAPI.mm), one per device:
                      its own AVAudioSession setup + its own RemoteIO output unit
                      + its own lock-free ring buffer + its own render callback
                 ─► iOS mixes every RemoteIO unit ─► speaker / headphones
```

Other things that touch audio: `IOSAudioRecorder::Tap` (copies the TV mix, read-only),
`IOSAudioInputAPI` (microphone, a fourth RemoteIO unit, only when "Use iPhone microphone" is on) and
`MenuMusic` (AVAudioPlayer, menus only; it stops when a game starts).

## 2. Audio root causes found

Correction made during the investigation: on iOS the portal audio device is **never created**.
`portal_device` is empty, and `IAudioAPI::CreateDeviceFromConfig` returns nothing for an empty device name.
So the portal's 8 kHz stream and its session reconfiguration (point 2 below) are a latent bug, not what you
heard. The ranking below accounts for that.

1. **More than one output engine plays at the same time (code evidence).** Every `IOSAudioAPI` creates its
   own RemoteIO output unit. With **GamePad audio** on (a toggle in Settings → Audio; off by default), the
   TV unit and the GamePad unit both play. Most games send the same sound to both.
   - The two units have independent buffers, so the copies arrive a few to tens of milliseconds apart.
   - Summing a signal with a delayed copy of itself is a comb filter. Low frequencies add up (+6 dB:
     **bass-heavy**), higher frequencies partly cancel (**muddy**). The sum exceeds full scale (**blown
     out**), and longer offsets are heard as **doubled sounds**.
   - This happens on any output route, which matches "speaker and headphones."
   - **Best match for all four symptoms. Unverified:** it requires GamePad audio to have been on during
     your test. The new diagnostics show how many streams are playing.
2. **Second most likely: the emulator running below full speed.** The game's own streaming voices then
   loop stale buffer contents (repeated fragments), and the output underruns. This is a speed problem, not
   a pipeline bug. The diagnostics overlay shows game FPS and underruns side by side to tell.
3. **Latent: the portal device would reconfigure the whole session (code evidence).** Its constructor
   calls `setPreferredSampleRate:8000` and a 4 ms I/O buffer on the shared `AVAudioSession`. On routes
   that honour it, everything would play through an 8 kHz path. Not active on iOS today (see above).
4. **No mixing headroom and hard clipping.**
   - Each unit hard-clamps after its own gain (volume 100 is 2×).
   - The OS sum of two or three full-scale units can exceed full scale.
   - Volume above 50 clips square-wave style instead of being limited.
5. **The microphone path also changes the session rate.** `IOSAudioInputAPI::ConfigureSession` sets the
   preferred rate to the mic's 32 kHz. Its RemoteIO unit also leaves the output element enabled, so it is
   another output-capable unit.
6. **Latency can grow and stay high.** After an emulation stall, the AX timer catches up in a burst (up
   to ~216 ms). The ring buffer holds it, so TV audio can run up to ~200 ms behind the picture until the
   next game launch. Nothing trims it back.
7. **Underruns hard-cut to zero** with no fade, which gives clicks. Overruns (ring full) drop a whole
   block silently, and nothing counts either.

Checked and **not** a cause:

- AX mixing math (same as upstream Cemu).
- The int16 endianness swap (correct).
- Stereo interleaving (correct).
- The recorder tap (read-only).
- Menu music (stopped while a game runs).
- Double registration of callbacks: each device registers once, and `AXOut_reset` destroys all three on
  title exit, so units do not outlive a game.
- Interruption observers: they check a live-device set before touching a device.

Unverified on device: whether the iPhone 11's speaker and headphone routes actually drop to 8 kHz. The
new diagnostics report the real hardware rate so the next test answers it.

## 3. The "~2,100 MB" memory reading

Source: Settings → CPU → **Memory**, text built by `cemu_bridge_memory_headroom_summary()`
(`src/ios/Bridge/CemuBridge.mm`). The same number appears in the device report ("MB available to this
app before iOS kills it").

- It is `os_proc_available_memory()`: how much more this process may allocate before iOS terminates it,
  sampled when the Settings screen is drawn.
- It is **not** free RAM, not memory in use, not reserved emulator memory and not "overhead".
- Read in the menus (small footprint), it is close to the app's whole memory limit. ~2,100 MB on a 4 GB
  iPhone 11 matches the standard per-app limit for 4 GB iPhones. That suggests the
  `increased-memory-limit` entitlement is not taking effect with the current signing. **Unverified:**
  confirm by reading the number in a game; it should fall as the footprint rises.
- Practical budget on the iPhone 11: **game + emulator + GPU + app must stay under ~2.1 GB total.** The
  emulated Wii U alone can touch over 1 GB of guest memory, so memory is the tightest constraint on this
  phone.

The in-game overlay's "RAM" line uses `resident_size` (`SystemInfoMac.cpp`). That undercounts what iOS
bills (`phys_footprint`, which includes Metal/IOSurface memory), and it divides by 1,000,000 rather than
2^20. It can show far less than the number that gets the app killed.

## 4. Hardware assumptions (survey)

**Device tiers.** `DeviceCaps` (`src/Common/DeviceCapabilities.h`) puts every device under 4.5 GiB, the
iPhone 11 included, in the **Low** tier:

- buffer cache 128 MB, staging 16 MB, JIT arena 256 MB
- one host thread for the emulated cores, with no growth from free memory
- the game refuses to start below a minimum free-memory level

Nothing in the code assumes an A14. Model detection reads `hw.machine` (iPhone12,1 = iPhone 11) and the
GPU family.

**Resolution.** The "Resolution" presets (`RenderScale.swift`) only size the surface the finished picture
is shown on (1792×828 on the iPhone 11). They do not change the emulated internal resolution. That is
correct for accuracy, but it means the setting saves little GPU time.

**Thermal.** `ThermalMonitor` lowers that presentation scale on its own when the phone gets hot. It is on
by default (`muffin.thermal.autoReduceQuality`). At "critical" it also adds a 125 µs sleep per emulated
core reschedule, which changes game timing. Both can be switched off in Settings → CPU.

**Memory.**

- The memory-warning handler only logged.
- Texture eviction exists and runs on every frame, but the warning did not trigger it.
- Shutdown releases the buffer, texture and shader caches and the renderer.

**Pause.** While paused, the GPU thread kept spinning and yielding on a full core.

**Figure library.** Browsing reads metadata only, off the main thread. Imports ran on the main thread and
re-read the whole library for every imported file.

## 5. Changes made in this update

| Area | Change | Files |
|---|---|---|
| Audio | One RemoteIO unit for the whole app. TV, GamePad and portal are streams in one mixer (float, 48 kHz). The session is configured once, by the engine only. No device constructor touches `AVAudioSession` any more. | `src/audio/iOSAudioAPI.{h,mm}`, `src/audio/AudioMixCore.h` |
| Audio | Peak limiter with a ceiling at full scale. A lone stream at default volume is bit-exact. Summed streams and volume above 50 are limited instead of hard-clipped. | `AudioMixCore.h` |
| Audio | 8 kHz portal audio is converted to 48 kHz with cubic interpolation and a DC blocker. The portal speaker is now a setting (off by default) instead of depending on a desktop device name. | `AudioMixCore.h`, `IAudioAPI.{h,cpp}`, `Skylander.cpp` |
| Audio | Underruns fade out over ~1 ms and re-buffer before resuming. Backlog after a stall is trimmed back to the target, so sound stays in sync. Overruns are counted. | `AudioMixCore.h` |
| Audio | The microphone no longer requests 32 kHz for the whole session, and its unit's output element is disabled. | `src/audio/iOSAudioInputAPI.mm` |
| Audio | A warning appears under the GamePad audio toggle while TV audio is also on. | `AudioSettingsSection.swift` |
| Audio | `g_portalAudio` is created, fed and torn down under `g_audioMutex` (it was unsynchronised). | `Skylander.cpp`, `CemuBridge.mm` |
| Diagnostics | Settings → Performance Overlay → **Diagnostics**. It shows: the output (rate, channels, buffer, route); the number of output units (0 or 1); for each stream, queued ms, overruns, underruns, trims, input peak, samples already clipped by the core, DC offset and volume; the mix's peak, limiter and clip counters; memory in use, peak, left and limit; warnings; the GPU breakdown; the JIT arena; heat; game FPS. | `NativeCoreOverlayView.swift`, `OverlaySettingsSection.swift`, `CemuBridge.{h,mm}` |
| Memory | An iOS memory warning now triggers the renderer's restorable-texture eviction on the next frame. | `CemuBridge.mm` |
| Memory | The overlay RAM line uses `phys_footprint` in MiB (it was `resident_size`, ÷1,000,000). Settings → CPU → Memory now says "in use", "left before iOS closes the app" and the limit. | `SystemInfoMac.cpp`, `LatteOverlay.cpp`, `CemuBridge.mm` |
| Battery | While paused, the GPU thread sleeps 2 ms per idle loop instead of spinning a core. | `LatteCommandProcessor.cpp` |
| Library | Imports run off the main thread. A content index reads the library once per batch instead of once per imported file. | `SkylandersModel.swift`, `ToysToLifeView.swift`, `SkylandersLibraryView.swift`, `EmulatedDevicesView.swift` |
| Build | `import Combine` added to `SkylandersLibraryView.swift` and `ToysToLifeView.swift`; the audio tests run in CI. | `.github/workflows/build-ios-app.yml` |

**Not changed, on purpose:**

- **JIT and Metal.** There is no profiling data from an A13. The survey found no obvious per-frame waits
  that are safe to remove blind.
- **Thermal defaults.**
- **Performance profiles.** Real memory profiles need the per-process budgets (`DeviceCaps::GetBudgets`,
  computed once) to become per-launch. That is proposed, not done.


---

## 6. Second cycle: Swap Force audio, Disney Infinity 1.0, profiles

### Swap Force audio

**Research.**

- The Cemu wiki and issue tracker list no audio issue for Swap Force on any Cemu version.
- Cemu's unimplemented reverb (`AXFXReverb*`) silences the effect send rather than passing it back dry, so
  it cannot double sound.

**Upstream audio fixes ported (MPL-2.0, from cemu-project/Cemu):**

| Commit | Fix |
|---|---|
| ac8379ba6 | `AXSetVoiceMix`, `AXSetVoiceDRCMix` and `AXSetMultiVoiceDeviceMix` were not exported; games calling them got a stub. Also updates `AXSetVoiceDeviceMix`. |
| 0e4fc41f2 | DRC (GamePad) mix mask indexed per device |
| c571fd1af | `AXDecodeAdpcmData` |
| 87f57ff0b | Multi-voice channel order; Wii Remote aux callbacks; DRC remix matrix check |

- The Wii Remote device check is fixed too.
- From 9bfdf8163: snd_user MIX state is reset per title (game switching).

**Instrumentation that proves or disproves mirroring** (`ax_out.cpp`, `AudioMixCore.h CompareMixes`):

- Every AX frame, the TV and GamePad mixes of the same 3 ms are compared (normalized correlation of the
  front pair). This runs whether or not GamePad audio is on.
- Counts appear in the Diagnostics overlay and the hang report: frames with both, copies, GamePad-only,
  TV-only.
- On iOS, a GamePad block that is entirely a copy of the TV mix (r ≥ 0.90) or silent is replaced by silence,
  so it is not played twice. Blocks with GamePad-only sound still play.

**Status.** Whether Swap Force mirrors, and whether that was your symptom, is **unverified until a device
run**. The overlay line "GamePad mix vs TV" answers it.

### Disney Infinity 1.0

Two separate problems.

**1. Black studio intros and black scenes.**

- Upstream issue #1620 reports a black screen in all three Infinity games on desktop Cemu, a known
  graphics bug.
- PR #2007 (unmerged; diagnosed on Disney Infinity 1.0 US 0005000010132900 with RenderDoc) found the cause:
  the game's auto-exposure reduction ends in a 1x8 R32_FLOAT render target that the CPU reads back. It is
  1D-tiled, so Cemu never mirrored it to guest memory. The game read 0 and multiplied every lit pixel by 0;
  the HUD, drawn afterwards, stayed visible.
- **Ported** (`LatteTexture.cpp`), narrowed to 1D-tiled, non-depth, 32-bit float targets of 64×64 or
  smaller. The tiled readback path supports exactly that format.
- **Is the H.264 decoder at fault? Probably not.** `h264_avc` matches upstream, and the ARM64 decoder is
  built the same way as upstream's working macOS ARM build. Upstream's Nov 2026 ih264d fix (display
  reorder cap, 8e4eb1e5e) is ported.
- **New log lines** show whether the intros go through the system decoder at all ("H264: the title opened
  a video decoder session", "first decoded video frame…"), plus counts in the hang report.
- **Unverified:** whether the intros are H.264 or drawn by the game.

**2. The endless IN loading animation.** Three code-level causes found:

1. **Error-dialog buttons inverted** (`erreula.cpp`). `IsDecideSelectLeft/RightButtonError` used `!=`, so
   after you press OK on 102-1021 the game reads the other button. Fixed; same as Cemu PR #2008, whose
   author found it on Disney Infinity's missing-NNID dialog.
2. **No network timeouts** (`nlibcurl.cpp`).
   - 102-1021 is ACT "not a network account", expected with online mode off. The game then contacts
     Disney's service.
   - Cemu's libcurl does real HTTP with no timeout unless the game sets one, and the calling game thread
     is held until it returns. A dead host that accepts and never answers froze it forever.
   - Now: connect timeout 20 s, and abort below 1 byte/s for 45 s. The game's own timeouts still apply.
3. **Infinity Base transport** (`Infinity.cpp`):
   - A malformed second endpoint descriptor (every field one byte early) is fixed.
   - Reads longer than the 32-byte reply copied past it; they are now bounded.
   - The reply and figure-event queues were touched by three threads without a lock; they now have one.
   - Reads wait on a condition variable instead of polling every 100 ms.
   - Unknown commands are logged and answered with an acknowledgement for their sequence number.

**Hang report.** Written to the log every 15 s while Diagnostics is on (`IOSHangReport.cpp`):

- every guest thread: state, priority, IP/LR, wait queue, name
- GPU wait reason, PM4 packets, frames presented, command buffers
- network requests waiting on a server
- Infinity Base commands and unread replies
- H.264 sessions and frames
- TV/GamePad mirror counts

It distinguishes "still loading" from "stuck", and which part is stuck.

**Status.** Whether the game now reaches the menu and gameplay is **unverified until a device run**. If it
still stalls, the hang report names the waiting thread.

### Memory profiles (Settings → CPU → Memory profile)

These are real core budgets (`DeviceCaps::MemoryProfile`). They are applied at game start and logged at
boot.

| Profile | iPhone 11 (Low tier) | Eviction |
|---|---|---|
| Low Memory | buffer cache 96 MB, staging 8 MB, readback 16 MB | starts 10 points earlier |
| Balanced (default) | 128 / 16 / 32 MB | unchanged |
| Performance | staging 32 MB | 5 points later (textures stay resident longer) |

### Not changed: internal resolution

Cemu renders at the game's native resolution: 1280×720 for most titles, below the iPhone 11's 1792×828
panel. "Resolution" only scales presentation. Rendering above native would need resolution graphic packs.
Rendering below native would change game output, so it was not done.
