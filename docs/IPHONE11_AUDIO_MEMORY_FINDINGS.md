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

## 7. Third cycle: what the first iPhone 11 logs showed

Two device logs from build f9a21dd were read line by line: Swap Force and Disney Infinity 1.0, about 2 minutes each,
with Diagnostics on. What they establish, and what they don't:

### Swap Force audio

| Observation (log) | What it means |
| --- | --- |
| `TV stream 48000 Hz, 1 ch, 576 frames per block` | TV channels was set to Mono on the device. The tester reports that every TV and GamePad channel setting sounds the same, so Mono is **not** the cause. |
| `GamePad mix vs TV 0 frames compared` | GamePad audio was off. The mirror handling from cycle 2 never ran, so it can't be the cause either. |
| `CPU cores: one core` | All three emulated cores share one host thread on the A13, including FMOD's mixer thread. |
| `thermal serious` from launch | iOS was already throttling when the session started; the device was still hot from the previous session. |

The emulated mixer (snd_core: ax_mix, ax_ist, ax_aux, ax_voice) was compared with current upstream Cemu. Apart from how
the static buffers are declared, it is identical, and upstream lists no Swap Force audio problem. The iOS output path
passes 48 kHz audio through bit-exactly at the default volume (unit-tested).

That leaves two places the distortion can come from. The logs couldn't separate them, because the per-stream
statistics were only shown on screen.

1. **The game's own mix on this device.** Swap Force and Disney Infinity mix in FMOD. They play the result through
   looping AX voices whose buffers FMOD refills just behind the read position. If FMOD's mixer thread runs late (one
   host thread for three emulated cores, plus a throttled CPU), the voice wraps round and plays the previous pass
   again. That sounds exactly like the reported symptoms: layered, echo-like, smeared and boomy.
2. **Clipping inside the console mix.** ax_out.cpp cuts the 32-bit mix down to 16 bits, which would sound loud,
   harsh and blown out.

This build measures both directly:

- `Game audio streams: N streamed voices; P loop passes, S replayed old samples …`
  - A streamed voice is one whose loop buffer the game rewrites.
  - A pass counts as "replayed" when, at the wrap, most of the first half of the loop still holds the previous pass's
    samples.
  - Looped sound effects, whose buffers never change, are never counted.
  - The comparison is `muffin_audio::LoopPassTracker` in AudioMixCore.h, covered by new unit tests.
- `Game audio (AX): F frames/s (real time is 333), up to V voices, mix peak X% of full scale, C samples clipped inside the console mix`
  measures clipping before any iOS code touches the sound.
- The full iOS output block is now written to the log every 15 s, not only shown on screen: route, rate, queue depth,
  underruns, overruns, trims, limiter and rail samples.

The HOME menu's **Record audio** taps the TV mix before the iOS output stage. If a recording sounds as bad as the
speaker, the emulated mix is wrong; if it sounds right, the output stage is.

### Disney Infinity 1.0

| Observation | What it means |
| --- | --- |
| `Video (system H.264 decoder): 0 sessions opened` throughout | The studio intros don't use H.264. |
| ~90 texture decodes per second during the intros, GPU otherwise idle | Three surfaces are re-uploaded per frame: a software video decoder's Y/U/V planes. |
| Game files: 104 `.bik` files; the intros are `assets/fmv/avlogo.bik`, `logo_hi_wiu.bik` and `fe_attract.bik` | The intros are Bink video, decoded by the game on the CPU and drawn through ordinary textures and a YUV→RGB shader. The black intros are a texture-format, shader or render-target problem in the Metal path, not a video-decoder problem. |
| After the 102-1021 dialog: 22.5 fps, PPC thread 94% busy, `GPU: idle`, no new JIT blocks, no texture decodes | The game is running, not deadlocked, and not loading anything. |
| `[Octane] GameThread` RUNNING in the same system call in every report; Renderer READY | One thread is spinning on a call. The report printed bare addresses, so the call couldn't be named. |
| `Infinity Base: … last 0xa1, 0 unknown`; one 0xA1 every 2.5 s; nothing queued | The base answers every command, and the game polls for figures normally. |
| `Network (nlibcurl): 0 requests` | The Disney account step doesn't go through nlibcurl. |

New in the hang report for the next run:

- **Every guest thread with its system function and callers by name**, from Cemu's import symbol table (for example
  `coreinit.OSSleepTicks <- game-m2+0x1a2b3c`), plus its share of emulated CPU time since the previous report.
- **Unimplemented system calls**, with call counts.
  - The ARM64 recompiler used to answer these with 0 silently; they're now logged on first use.
  - A title waiting for one of them to succeed spins exactly like the GameThread above.
- **File activity:** files opened and read, and megabytes read since the last report, which shows whether the game is
  still loading.
- **Texture formats and sizes decoded** since the last report. During the intros this names the Bink planes' formats,
  so the Metal mapping for exactly those can be checked.

The Cemu wiki lists Disney Infinity 1.0 as "Loads" on Cemu 1.22 to 2.0 (stuck at an ErrEula before the main menu) and
"Playable" on 2.7. The local dump has no update installed (base title only; see below), and the wiki doesn't record
which update the 2.7 tester used.

### Gameplay stutter: texture eviction thrash (fixed)

Both logs show `Metal: memory is low (~520 MB left), deleted 2 unused textures` every half second for minutes, and one
5-second window shows `texture decodes 662 (1266 ms)`.

- **Cause.** Both games sat between the low mark (~650 MB free) and the critical mark (~400 MB) with a stable working
  set. Every pass threw out textures unused for only three frames. The game then needed them again and decoded them
  again, with a hitch each time.
- **Fix, between the two marks:**
  - Only textures idle for the memory profile's minimum age are evicted: 2 s for Low Memory, 5 s for Balanced, 10 s
    for Performance.
  - A pass that frees less than 16 MB backs off, starting at 1 s and doubling up to 30 s, until free memory drops by
    another 48 MB.
- **Unchanged:** below the critical mark, and on an iOS memory warning, eviction is still immediate.

### Perf line fixes

- **`vsync 0.0 (speed 0%)` in every window.** The count came from `LatteGPUState.flipCounter`, which only moves for
  one title. Emulated vsyncs are now counted where they are signalled.
- **New per-window figures:** average frame time, worst frame, frames over 50 ms, and the session's average FPS. They
  appear in the log line and in the Diagnostics overlay, which now also shows the shader, pipeline and texture-decode
  counts.

### Local game files (test inputs, never committed or uploaded)

| File | Size (bytes) | SHA-256 | ZArchive check |
| --- | --- | --- | --- |
| Disney Infinity (USA) (En,Fr,Es,Pt).wua | 9,390,626,015 | 9dfb9357a6f21d501a683d4cab10f1f8bb8c7907ee332e3e026c8b641cf113c1 | footer valid, embedded hash matches |
| Skylanders - Swap Force (USA) (En,Fr,Es,Pt).wua | 13,469,765,512 | 299740a5f8ba6a246c17c37229c434d67f6bd823484c573c0b372bd9fe79742e | footer valid, embedded hash matches |

- **Contents.** Each archive holds a single base title (`0000000000000000_v0`), with no update and no DLC.
  - Disney Infinity: the device log reports title 00050000-10132900, title version v1 in app.xml, USA.
  - Swap Force: the device log reports title 00050000-10139200, v0, USA.
  - Both booted on the iPhone from these same files.
- **Keys.** WUA archives are already decrypted, so no keys are involved.
- **What was read.** A read-only ZArchive lister written for this (kept outside the repository) read the file trees,
  the sizes and the embedded integrity hash.
- **What wasn't read.** File *contents* are zstd-compressed, and no zstd library that a native Windows program can use
  is installed here. So the RPX, the Bink headers and FMOD's settings weren't read.
- **No desktop comparison.** Desktop Cemu isn't installed on this PC.

### Desktop Cemu comparison (tester's own PC, same game files)

| Problem | Desktop Cemu | iPhone 11 | Consequence |
| --- | --- | --- | --- |
| Disney Infinity 1.0 stays on the IN loading screen | **Same stall** | Stall | A shared Cemu/game-compatibility problem, not the A13 or Metal. Look at system-service emulation, account/offline paths and the base first. |
| Swap Force bass-heavy, muddy, layered audio | Sounds right | Wrong | Something that differs on the phone. This is either the iOS output stage or how the emulated game runs on the phone. |

The tester's desktop Cemu version and settings are not recorded yet: version, Infinity Base emulation on or off, any figure placed, online mode.

**Swap Force: the iOS output stage was re-read end to end.**

- The RemoteIO input format is interleaved float32 stereo at 48 kHz, written to buffer 0.
- The render callback clears the buffer before any stream adds into it. Nothing is summed twice.
- Each stream is added once.
- At 48 kHz, samples pass through untouched at the default volume (unit-tested).
- The session is Playback, so no voice processing is applied.
- The default level is unity on iOS and half (volume/100) on desktop, so the phone is 6 dB louder at the same setting. That changes loudness, not tone, and the game's 16-bit mix never exceeds full scale on its own.

No defect was found by reading.

The other phone-only difference is how the game runs: all three emulated cores share one host thread, and the device was thermally throttled. The single-core time slice is the same as upstream (45,000 instructions), and gameplay CPU load was 40–85%, so starvation is plausible but not shown.

The next device log decides it:

- `Game audio streams … replayed old samples` above a few percent means the game's mix is starving.
- Zero means the cause is downstream of the emulated mix.

A **Record audio** capture (HOME menu) taps the TV mix before the iOS output stage: if the recording is clean, the output stage is at fault.

**Disney Infinity 1.0: upstream status.**

- [cemu-project/Cemu#1620](https://github.com/cemu-project/Cemu/issues/1620): the maintainers say the 102-1021 dialog is expected (Disney's service is gone) and unrelated to the black screen, which is a known graphics issue. That graphics issue is what PR #2007 (already ported here, narrowed) addresses.
- The Cemu wiki lists 1.0 as Playable on Cemu 2.7 with an emulated base.
- [#2135](https://github.com/cemu-project/Cemu/issues/2135) (all libcurl requests sent as GET) was fixed upstream. Disney Infinity 1.0 made no nlibcurl requests in the iPhone log, so it isn't involved here.
- [PR #2010](https://github.com/cemu-project/Cemu/pull/2010) (GX2SetTVEnable/DRCEnable/TVScale) only removes log noise; its author states behaviour is unchanged.

**Game files read with zstd** (zstd 1.6.0 source from the official facebook/zstd release, SHA-256 checked, built locally; kept outside the repository).

- Metadata from `app.xml`:
  - Disney Infinity: title 00050000-10132900, title version 1, SDK 2.08.11, base only.
  - Swap Force: title 00050000-10139200, version 0, SDK 2.08.13, base only.
- Bink headers:

| File | Format | Size | Frame rate | Frames | Alpha plane | Audio tracks |
| --- | --- | --- | --- | --- | --- | --- |
| Disney Infinity `avlogo.bik` | Bink 1 "i" | 1280×720 | 29.97 | 302 | no | 1 |
| Disney Infinity `logo_hi_wiu.bik` | Bink 1 "i" | 640×480 | 30 | 261 | no | 1 |
| Disney Infinity `fe_attract.bik` | Bink 1 "i" | 1280×720 | 29.97 | 1396 | no | 2 |
| Swap Force `NovaLogo.bik` | Bink 1 "i" | 1280×720 | 29.97 | 223 | no | 1 |

  Both games use the same Bink revision and the same frame layout, and no black intros were reported in Swap Force. So a general Bink or YUV-texture problem in the Metal path is unlikely. Disney Infinity's black intros more likely pass through its own scene pipeline, such as the auto-exposure multiply that PR #2007 is about. To check:
  - whether the intros are black on desktop Cemu too
  - the texture-format line in the next hang report

- **System functions the executables import that Cemu does not implement.** Each of these returns 0 without doing anything, on desktop and iOS alike.
  - Disney Infinity:
    - `nn_fp GetMyPresence`, `nn_fp ResultToErrorCode`
    - `UCOpen`/`UCClose`, `OSGetCurrentContext`, `NSSLInit`/`NSSLFinish`
    - `GX2SetTVEnable`/`GX2SetDRCEnable`/`GX2SetTVScale`
    - `AXSetMaxVoices`, `AXRegisterExceedCallback`
    - shutdown and debug calls
  - Swap Force: the same family, plus `ACConnect`, `OSSendAppSwitchRequest` and the tessellation setters.

  `GetMyPresence` is the most plausible link to an account/online loop: Cemu's friend service has the data but doesn't export the call. It is unconfirmed until the new hang report shows which call the game thread spins on.

### Disney Infinity 1.0 loading stall: traced on desktop Cemu 2.6 (same game file)

Disney Infinity 1.0 was run on the tester's desktop Cemu 2.6 with extra logging, reversible test graphic packs and
Cemu's GDB stub, which records every guest thread's position and call stack during the stall.

1. **The GameSpy check at "Connecting" is not a hang.** The game sends a UDP query to
   `diwiiu.available.gs.nintendowifi.net:27900`. That name no longer resolves. The game gives up after about 32 s and
   continues.
2. **`nn::fp::UpdateGameMode` failed every frame (fixed, commit 2bc115b).**
   - Cemu's friend service returned a fatal error whenever there is no friend-server session (online mode off).
   - The game calls it every frame after the start-up dialogs and retries forever. The game has one call site at
     `0x0352F580`. The iPhone hang report caught the game thread returning to `0x0352F584`.
   - The presence is now kept locally and the call succeeds, like the read-only friend calls Cemu already answers
     offline. Upstream Cemu still has the old code.
   - A one-instruction test pack proved the loop is gone on desktop.
3. **Next, the online layer.**
   - Cemu always reports the console as connected, so the game starts its NetZ/NEX online layer: UDP ports 9100 and
     9409, the GameSpy master server, and a "CafeAcquireIndependentServiceTokenThread". It keeps sending heartbeats that
     are never answered.
   - A test pack made `nn::ac::GetConnectStatus` report "failed", as on a console without internet. The game then
     shows its network error (blank in desktop Cemu, which has no system files), skips the account prompts, and reaches
     the title screen.
4. **After "Press Start" it still spins.**
   - No file is opened or read after Start, and the save folder stays empty.
   - Every helper thread is idle: renderer, sound, particles, job workers, the Storage System (its idle loop at
     `0x02063E4C`), the base update thread and FMOD.
   - The GameThread runs its normal main loop every frame (`0x0205D138` → `0x0208DD00` → `0x0208CBD8`), so the game is
     waiting on a condition that nothing produces.
   - Placing a character or a Play Set on the virtual base changes nothing.
5. **The dump is the disc version.**
   - The tester's dump is title version 1 with no update. Disney Infinity 1.0's last update is v49 (title
     0005000E10132900).
   - The Cemu wiki reports were made with "the latest patch", and the one Playable report (Cemu 2.7) does not say
     whether online mode was on.
   - The next test is the same file with the v49 update from the tester's own console installed.

The test packs live only in the tester's Cemu folder, with copies and a manifest under
`Muffin-Emu-Testing/Patched/graphicPacks/`. The game files were not modified.

**Result with the v49 update (title 0005000E10132900, US, product WUP-U-ADSE).** The same game file, with the tester's
v49 update installed in desktop Cemu 2.6 and no test packs applied (they match only the v1 executable):

- The game logs in to its game server, fails ("AcquireNexServiceTokenResult a071fe80", "DataStore ERROR"), logs out
  and continues. The UpdateGameMode loop no longer occurs.
- After Start it loads normally: 500+ files, including the Toy Box hub intro, scripts, UI and GamePad interface. It
  reaches the Toy Box intro with Aladdin narrating.
- **The loading stall is the v1 executable's behaviour offline. The v49 update is required.**
- The picture is black while the narration plays. This is the auto-exposure readback problem described in
  cemu-project/Cemu PR 2007: a 1x8 R32F brightness value is never copied back, so the game multiplies the scene by
  zero. Cemu 2.6 does not have that fix and it is not merged upstream. MuffinEMU has it (LatteTexture.cpp, narrowed
  port), so the iPhone with v49 installed is the place to verify it.
- An EUR v49 update (0005000E10136F00, WUP-U-ADSP) does not apply to the US game.

## 8. Disney Infinity 1.0: black intros, frozen loading image, menus that stay on screen

Symptoms on the iPhone 11 (v49 update installed, past the old infinite load): the studio intros are black or
frozen, the Toy Box loading image freezes behind "use L to move your spark", and the pause menu stays drawn after it
closes. Audio and the game itself keep running. Desktop Cemu shows the intros.

What the logs showed: the movie frames do reach the GPU (about 19 colour-plane uploads per second, 1280x720 and
640x360 R8, during the intros), no shader or pipeline failed to build, and no draw or copy was refused by the Metal
guards. So the draws that put those frames and the 3D scene on screen were being thrown away without a trace.

Cause: Wii U games draw full-screen passes (movie frames, the composite of the 3D scene) as RECTS, a primitive with
three corners per rectangle. The Metal renderer drew RECTS through a mesh-shader stage that builds the fourth corner.
Mesh shaders need an Apple7 GPU (A14 or later); on the A13 `draw_execute` returned before issuing any RECTS draw. Only
the UI drawn with triangles reached the screen, and nothing ever painted over it.

Fix: on GPUs without mesh shaders, RECTS go through the vertex stage (`UseRectVertexFallback`). The draw issues six
vertices per rectangle; each vertex runs the game's vertex shader for the rectangle's three corners (fetching them
itself, indexed or not) and returns the corner it stands for, with the fourth extrapolated exactly as the mesh-shader
emulation does. A14 and later, and desktop GPUs, keep the mesh path unchanged. Draws with a real geometry shader still
need mesh shaders and are still skipped on the A13; the log now says so once per session ("draws that use a geometry
shader are skipped"), and the fallback logs once when it is used.
