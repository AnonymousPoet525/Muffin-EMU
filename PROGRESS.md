# MuffinEMU performance overhaul — progress

Resume here after any interruption: read this file, run `git log --oneline -15` and `git status` on
`skylanders-portal`, check for running agents/workflows, then continue at **Current step**.

## Objective

Sustained, genuine 30 FPS (33.3 ms frames) in demanding gameplay of Skylanders: Swap Force (title
0005000010139200) and Disney Infinity 1.0 (0005000010132900, v49 update) on an iPhone 11 (iPhone12,1,
A13: 2 performance + 4 efficiency cores, 4 GB RAM, Apple6 GPU without mesh shaders, iOS 18.7.8).
Worst scenes drive the work; averages are not the success metric. No frame duplication, frame
skipping or counter tricks. Shared Cemu/Metal improvements first, game-specific ones second.

Rules in force: push only `skylanders-portal` to the personal fork, never main or upstream, no
releases, no game files, keys, firmware or figure dumps in commits, no-reply commit identity.
Builds only when the user says so (latest instruction: commit, do not build yet).

## Status of earlier problems (do not reinvestigate)

- Disney Infinity intros, loading, Toy Box and menus: fixed (RECTS vertex fallback, 58ca43e). Confirmed on device.
- Swap Force audio: fixed in build 46796203924 (commit 1c646a6). Confirmed by the user on 2026-12-01.
  The change set that fixed it is 537e458 (guest timebase = core cycles / 20 like upstream Cemu, and
  paired-single loads/stores plus fmsub compiled on ARM64 instead of interpreted). Do not touch the
  audio pipeline; re-check SF audio after shared-core changes.
- In-app audio recorder: fixed (8baee6f + 1c646a6); "46.0 s recorded, 46.0 s readable" on device.

## Baselines (device logs from build 46796203924 / 1c646a6)

Disney Infinity, Toy Box castle (log Inf.txt, 2026-12-01 22:00-22:16, no ice pack, thermal serious after 3 min,
render scale auto-reduced to battery saver from 22:03):

| Scene | FPS | Draws/frame | Per-draw CPU | Of which binding | GPU ms/frame | Limit |
|---|---|---|---|---|---|---|
| Castle, facing it (worst) | 7.7-12 | 2,900-4,600 | 23-27 us | 21-25 us | 23-28 | GPU thread (CPU) |
| Toy Box, busy views | 13-21 | 1,600-2,400 | 21-30 us | 18-26 us | 22-36 | GPU thread (CPU) |
| GPU-bound stretch 22:06:16-46 | 11-22 | 1,400-2,000 | 27-33 us | 23-29 us | 41-66 (91-95% busy) | GPU |
| Light areas / hub | 29-30 | 520-700 | 7-14 us | 5-9 us | 19-27 | frame cap |

- Memory plateau about 2,170 MB of a ~2,348 MB limit (about 175 MB free); stable after 10 min.
- GPU textures 110-140 MB under the balanced profile with 11,000+ evictions in 15 min.
- Texture decode on the GPU thread: 45 s total in the session, bursts up to 3.9 s per 5 s window
  (BC1/BC3 256-512 px re-encoded to ASTC; disk cache was empty because the app was reinstalled
  into a new data container).
- PPC thread 60-90 % (one emulated core mode, chosen by Auto on this device).
- Quitting DI stalls after "IOSU-FSA: released ..." (no "clean slate" line) on two builds.

Swap Force (log "Skyaudiolog .txt", ~50 s: intro and first seconds of gameplay, thermal serious from the start):
30 FPS at 340-470 draws/frame, binding 1.5-2.2 us per draw, GPU 12-14 ms/frame. No demanding SF
gameplay has been logged yet, so its worst scenes are unknown.

## Findings

1. DI uses GX2 uniform registers (renderer thread sampled in GX2SetVertexUniformReg /
   GX2SetPixelUniformReg 16 of 60 times). The decompiler packs them into the per-stage support
   buffer, which sat in the Metal argument buffer, so nearly every draw re-encoded the whole argument
   buffer (all textures and samplers). Swap Force binds 10x cheaper because it does not do this.
   Fixed in 26b7d28 (support buffer bound directly at buffer index 1).

## Commits not yet built (on top of build 46796203924 = 1c646a6)

- 26b7d28 Metal: support buffer bound directly; "perf bind" breakdown line; ASTC cache hit/convert
  counts; title-stop step logging; perf sampler ignores the frame-counter reset at stop.

## Current step

Phase: parallel subsystem investigation (workflow), then adversarial verification, then
implementation by a single integrator, review, local commit. No push/build until the user says so.

PAUSED by the user on 2026-12-02 (workflow stopped mid-investigation; nothing implemented from it yet).
Resume only when asked. Paused: workflow `muffin-perf-investigation`, run wf_d58b721a-46a (8 read-only investigators:
metal-draw, latte-core, cpu-jit, gpu-metal, shaders-pipelines, memory-textures, resolution-scaling,
swap-force; one skeptic per top finding; an integration planner). If interrupted, resume it with
Workflow({scriptPath: <session workflows/scripts/muffin-perf-investigation-wf_d58b721a-46a.js>,
resumeFromRunId: "wf_d58b721a-46a"}); finished agents return from cache.

## Remaining tasks (priority order)

1. Finish per-draw cost map after 26b7d28 (what remains of ~23 us binding, draw_execute rest, sequences).
2. Texture decode/eviction stalls on the GPU thread (DI).
3. Shader/pipeline: Metal binary archive save fails every time ("missing 'vertex' stage") -> pipelines
   recompiled each session.
4. GPU-bound stretches (41-66 ms/frame): what is expensive; internal resolution scaling feasibility.
5. DI quit stall: read the new title-stop step lines in the next log.
6. Swap Force demanding-scene logs needed (combat, many enemies, character swap) for its worst scenes.

## Failed or disproven approaches (do not repeat)

- FSA read starvation as the SF audio cause (reads are fast, worst 6 ms).
- Three emulated cores on the A13 (SF froze after ~2 min).
- "Favour accuracy" as the DI fps cause (sync was 0 %).

## Tests

- No local compiler (Windows); the iOS CI build is the compile check. Device tests are run by the user.
