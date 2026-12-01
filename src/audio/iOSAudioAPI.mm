//
//  iOSAudioAPI.mm
//  cemuMain
//
//  Created by Stossy11 on 5/3/2026.
//  Reworked by the MuffinEMU Development Team.
//
// The iOS audio output. Before this rework every emulated output (TV, GamePad, portal) created its own
// RemoteIO unit and re-configured the shared AVAudioSession (category, preferred sample rate, I/O buffer)
// from its own constructor, so up to three units played at once and iOS summed them with no headroom. Now:
//
//   - IOSAudioEngine: one per process. Owns the only RemoteIO output unit, configures the session once, and
//     handles interruptions, route changes, media-services resets and returning to the foreground.
//   - IOSAudioAPI: one per emulated output. A stream (AudioMixCore.h) registered with the engine's mixer.
//
// The unit is fed 48 kHz float32 stereo; RemoteIO converts that to whatever the current route negotiated
// (speaker, wired or Bluetooth headphones), so no hardware format is ever forced.

#include <TargetConditionals.h>

#if defined(__APPLE__) && TARGET_OS_IOS

#include "iOSAudioAPI.h"
#include "iOSDeviceDescription.h"
#include "iOSAudioRecorder.h"
#include "config/CemuConfig.h"
#include "Cemu/Logging/CemuLogging.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <UIKit/UIKit.h>

#if MUFFIN_AUDIT_HOOKS
// MuffinEMU Audit (tools/audit-app): measures what reaches the device. Defined in ios/Bridge/IOSAuditHooks.cpp.
extern "C" void cemu_audit_audio_note_render(const void* device, const int16_t* samples, uint32_t bytesValid,
                                             uint32_t bytesRequested, uint32_t channels, uint32_t bitsPerSample);
extern "C" void cemu_audit_audio_note_feed_reject(void);
#endif

using namespace muffin_audio;

namespace
{
    std::atomic<bool> s_portalSpeaker{false};

    class IOSAudioEngine
    {
    public:
        static IOSAudioEngine& Get()
        {
            // Never destroyed: streams can be torn down from emulator threads during process exit.
            static IOSAudioEngine* engine = new IOSAudioEngine();
            return *engine;
        }

        void Attach(AudioMixStream* stream)
        {
            std::lock_guard lock(m_control);
            if (!m_unit)
                CreateUnitLocked();
            m_mixer.Add(stream);
        }

        // Blocks until the render thread is done with `stream`.
        void Detach(AudioMixStream* stream)
        {
            std::lock_guard lock(m_control);
            m_mixer.Remove(stream);
            UpdateRunStateLocked();
        }

        void UpdateRunState()
        {
            std::lock_guard lock(m_control);
            UpdateRunStateLocked();
        }

        AudioMixer& Mixer() { return m_mixer; }

        struct OutputInfo
        {
            double sampleRate = 0, ioBufferMs = 0;
            long channels = 0;
            std::string route, category;
            bool unitRunning = false;
            uint32_t unitsAlive = 0;
            uint64_t unitsCreated = 0, restarts = 0, routeChanges = 0, interruptions = 0;
        };

        OutputInfo Info()
        {
            OutputInfo info;
            AVAudioSession* session = [AVAudioSession sharedInstance];
            info.sampleRate = session.sampleRate;
            info.ioBufferMs = session.IOBufferDuration * 1000.0;
            info.channels = (long)session.outputNumberOfChannels;
            NSMutableArray<NSString*>* names = [NSMutableArray array];
            for (AVAudioSessionPortDescription* port in session.currentRoute.outputs)
                [names addObject:port.portType ?: @"?"];
            info.route = [[names componentsJoinedByString:@"+"] UTF8String] ?: "";
            info.category = session.category ? [session.category UTF8String] : "";
            {
                std::lock_guard lock(m_control);
                info.unitRunning = m_running;
                info.unitsAlive = m_unit ? 1 : 0;
            }
            info.unitsCreated = m_unitsCreated.load();
            info.restarts = m_restarts.load();
            info.routeChanges = m_routeChanges.load();
            info.interruptions = m_interruptions.load();
            return info;
        }

    private:
        IOSAudioEngine()
        {
            NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
            [center addObserverForName:AVAudioSessionInterruptionNotification object:nil
                                 queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* note) {
                NSNumber* type = note.userInfo[AVAudioSessionInterruptionTypeKey];
                if (!type)
                    return;
                if (type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan)
                {
                    m_interruptions.fetch_add(1);
                    std::lock_guard lock(m_control);
                    m_running = false; // iOS stopped the unit
                    return;
                }
                Restart("interruption ended", false);
            }];
            [center addObserverForName:AVAudioSessionRouteChangeNotification object:nil
                                 queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) {
                m_routeChanges.fetch_add(1);
                // RemoteIO follows the new route and converts our 48 kHz stream to its rate on its own; only a
                // unit that stopped needs a nudge.
                Restart("route changed", true);
                AVAudioSession* session = [AVAudioSession sharedInstance];
                cemuLog_log(LogType::Force, "iOS audio: route now {} at {} Hz, {} output channel(s)",
                            Info().route, (int)session.sampleRate, (long)session.outputNumberOfChannels);
            }];
            [center addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil
                                 queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) {
                // every audio object the app held is now invalid: build the unit again
                std::lock_guard lock(m_control);
                if (m_unit)
                {
                    AudioComponentInstanceDispose(m_unit);
                    m_unit = nullptr;
                    m_running = false;
                }
                CreateUnitLocked();
                UpdateRunStateLocked();
                cemuLog_log(LogType::Force, "iOS audio: media services were reset, output rebuilt");
            }];
            // An interruption that ends while the app is in the background does not always post "ended".
            [center addObserverForName:UIApplicationDidBecomeActiveNotification object:nil
                                 queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) {
                Restart("app became active", true);
            }];
        }

        static void ConfigureSession()
        {
            NSError* error = nil;
            AVAudioSession* session = [AVAudioSession sharedInstance];
            if (GetConfig().microphone_enabled)
            {
                // Keep in step with IOSAudioInputAPI::ConfigureSession (default mode: no earpiece routing, no
                // ducking; A2DP so Bluetooth headphones stay high quality).
                [session setCategory:AVAudioSessionCategoryPlayAndRecord
                                mode:AVAudioSessionModeDefault
                             options:AVAudioSessionCategoryOptionMixWithOthers |
                                     AVAudioSessionCategoryOptionDefaultToSpeaker |
                                     AVAudioSessionCategoryOptionAllowBluetoothA2DP
                               error:&error];
            }
            else if ([[NSUserDefaults standardUserDefaults] boolForKey:@"muffin.audio.respectSilentMode"])
            {
                // Settings > Audio > Respect silent mode: muted by the Ring/Silent switch, like any game.
                [session setCategory:AVAudioSessionCategoryAmbient error:&error];
            }
            else
            {
                [session setCategory:AVAudioSessionCategoryPlayback
                         withOptions:AVAudioSessionCategoryOptionMixWithOthers
                               error:&error];
            }
            // Hints only. 48 kHz is the Wii U's rate and every iPhone route supports it; if a route runs at
            // another rate (Bluetooth), RemoteIO converts. ~10 ms keeps latency low without starving an A13.
            [session setPreferredSampleRate:kMixRate error:nil];
            [session setPreferredIOBufferDuration:0.010 error:nil];
            [session setActive:YES error:&error];
            cemuLog_log(LogType::Force, "iOS audio: session {} at {} Hz, I/O buffer {:.1f} ms, {} output channel(s){}",
                        [session.category UTF8String], (int)session.sampleRate, session.IOBufferDuration * 1000.0,
                        (long)session.outputNumberOfChannels, error ? " (activation reported an error)" : "");
        }

        void CreateUnitLocked()
        {
            ConfigureSession();
            AudioComponentDescription desc{};
            desc.componentType = kAudioUnitType_Output;
            desc.componentSubType = kAudioUnitSubType_RemoteIO;
            desc.componentManufacturer = kAudioUnitManufacturer_Apple;
            AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
            AudioUnit unit = nullptr;
            if (!comp || AudioComponentInstanceNew(comp, &unit) != noErr)
                throw std::runtime_error("can't initialize iOS audio unit");

            AudioStreamBasicDescription format{};
            format.mSampleRate = kMixRate;
            format.mFormatID = kAudioFormatLinearPCM;
            format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
            format.mChannelsPerFrame = 2;
            format.mBitsPerChannel = 32;
            format.mFramesPerPacket = 1;
            format.mBytesPerFrame = 2 * sizeof(float);
            format.mBytesPerPacket = format.mBytesPerFrame;

            AURenderCallbackStruct callback{};
            callback.inputProc = RenderCallback;
            callback.inputProcRefCon = this;

            if (AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof(format)) != noErr ||
                AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, sizeof(callback)) != noErr ||
                AudioUnitInitialize(unit) != noErr)
            {
                AudioComponentInstanceDispose(unit);
                throw std::runtime_error("can't set up the iOS audio unit");
            }
            m_unit = unit;
            m_unitsCreated.fetch_add(1);
        }

        void UpdateRunStateLocked()
        {
            if (!m_unit)
                return;
            const bool want = m_mixer.AnyPlaying();
            if (want && !m_running)
                m_running = AudioOutputUnitStart(m_unit) == noErr;
            else if (!want && m_running)
            {
                AudioOutputUnitStop(m_unit);
                m_running = false;
            }
        }

        void Restart(const char* why, bool onlyIfStopped)
        {
            std::lock_guard lock(m_control);
            if (!m_unit || !m_mixer.AnyPlaying())
                return;
            if (onlyIfStopped)
            {
                UInt32 running = 0;
                UInt32 size = sizeof(running);
                if (AudioUnitGetProperty(m_unit, kAudioOutputUnitProperty_IsRunning, kAudioUnitScope_Global, 0, &running, &size) == noErr && running)
                    return;
            }
            NSError* error = nil;
            [[AVAudioSession sharedInstance] setActive:YES error:&error];
            // Stop then start: after an interruption the unit can report itself running while producing nothing.
            AudioOutputUnitStop(m_unit);
            m_running = AudioOutputUnitStart(m_unit) == noErr;
            m_restarts.fetch_add(1);
            cemuLog_log(LogType::Force, "iOS audio: output restarted ({}): session {}, unit {}", why,
                        error ? "could not be reactivated" : "active", m_running ? "running" : "failed to start");
        }

        static OSStatus RenderCallback(void* inRefCon, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                                       UInt32, UInt32 inNumberFrames, AudioBufferList* ioData)
        {
            auto* self = static_cast<IOSAudioEngine*>(inRefCon);
            if (!ioData || ioData->mNumberBuffers == 0)
                return noErr;
            AudioBuffer& buf = ioData->mBuffers[0];
            const UInt32 frames = std::min<UInt32>(inNumberFrames, buf.mDataByteSize / (2 * sizeof(float)));
            self->m_mixer.Render(static_cast<float*>(buf.mData), frames);
            for (UInt32 i = 1; i < ioData->mNumberBuffers; ++i)
                std::memset(ioData->mBuffers[i].mData, 0, ioData->mBuffers[i].mDataByteSize);
            return noErr;
        }

        std::mutex m_control; // unit lifetime and start/stop; never taken by the render thread
        AudioUnit m_unit = nullptr;
        bool m_running = false;
        AudioMixer m_mixer;
        std::atomic<uint64_t> m_unitsCreated{0}, m_restarts{0}, m_routeChanges{0}, m_interruptions{0};
    };

    AudioMixStream::Config StreamConfigFor(StreamKind kind, uint32 rate, uint32 channels, uint32 framesPerBlock, uint32 targetBlocks)
    {
        AudioMixStream::Config c;
        c.kind = kind;
        c.sampleRate = rate;
        c.channels = channels;
        c.framesPerBlock = framesPerBlock;
        if (kind == StreamKind::Portal)
        {
            // 4 ms USB packets with no pacing guarantee: a deeper cushion, and a cap so it can't drift behind.
            c.blockCount = 64;             // 256 ms
            c.startFrames = framesPerBlock * 8;   // 32 ms
            c.maxQueuedFrames = framesPerBlock * 40; // 160 ms
            c.dcBlock = true;
        }
        else
        {
            // AX streams: paced by the emulator's audio timer. Start once the configured delay is queued, and
            // if a stall made the timer catch up in a burst, trim back so sound stays in sync with the picture
            // instead of lagging by up to ~200 ms for the rest of the session.
            c.blockCount = IAudioAPI::kBlockCount;
            c.startFrames = framesPerBlock * std::max<uint32>(targetBlocks, 1);
            c.maxQueuedFrames = framesPerBlock * (std::max<uint32>(targetBlocks, 1) + 4);
        }
        return c;
    }
}

IOSAudioAPI::IOSAudioAPI(uint32 samplerate, uint32 channels, uint32 samples_per_block, uint32 bits_per_sample, StreamKind kind)
    : IAudioAPI(samplerate, channels, samples_per_block, bits_per_sample)
{
    if (bits_per_sample != 16)
        throw std::runtime_error("iOS audio: only 16-bit PCM is supported");
    m_stream = std::make_unique<AudioMixStream>(StreamConfigFor(kind, samplerate, channels, samples_per_block, GetTargetQueuedBlocks()));
    IOSAudioEngine::Get().Attach(m_stream.get());
    cemuLog_log(LogType::Force, "iOS audio: {} stream {} Hz, {} ch, {} frames per block", StreamKindName(kind), samplerate, channels, samples_per_block);
}

IOSAudioAPI::~IOSAudioAPI()
{
    m_stream->SetPlaying(false);
    IOSAudioEngine::Get().Detach(m_stream.get()); // waits for the render thread to let go of it
}

bool IOSAudioAPI::Play()
{
    if (m_stream->IsPlaying())
        return true;
    m_stream->SetPlaying(true);
    IOSAudioEngine::Get().UpdateRunState();
    return true;
}

bool IOSAudioAPI::Stop()
{
    if (!m_stream->IsPlaying())
        return true;
    m_stream->SetPlaying(false);
    IOSAudioEngine::Get().UpdateRunState();
    return true;
}

void IOSAudioAPI::SetVolume(sint32 volume)
{
    IAudioAPI::SetVolume(volume);
    m_stream->SetVolume(volume); // 50 = the game's own level; the mixer's limiter keeps boosts from clipping
}

bool IOSAudioAPI::NeedAdditionalBlocks() const
{
    return m_stream->QueuedFrames() < (size_t)GetTargetQueuedBlocks() * m_samplesPerBlock;
}

bool IOSAudioAPI::FeedBlock(sint16* data)
{
    // "Record audio": a copy of the TV mix, taken before it is queued so playback is untouched.
    if (IOSAudioRecorder::IsActive() && this == g_tvAudio.get())
        IOSAudioRecorder::Tap(data, m_samplesPerBlock, m_channels, m_samplerate);
    const bool accepted = m_stream->Feed(data, m_samplesPerBlock);
#if MUFFIN_AUDIT_HOOKS
    if (!accepted)
        cemu_audit_audio_note_feed_reject();
#endif
    return accepted;
}

std::vector<IAudioAPI::DeviceDescriptionPtr> IOSAudioAPI::GetDevices()
{
    std::vector<DeviceDescriptionPtr> devs;
    devs.push_back(std::make_shared<IOSDeviceDescription>());
    return devs;
}

namespace IOSAudio
{
    void SetPortalSpeakerEnabled(bool enabled) { s_portalSpeaker.store(enabled); }
    bool PortalSpeakerEnabled() { return s_portalSpeaker.load(); }

    void ResetPeaks() { IOSAudioEngine::Get().Mixer().ResetPeaks(); }

    static double Db(double linear) { return linear > 0.0 ? 20.0 * std::log10(linear) : -120.0; }

    std::string DiagnosticsText()
    {
        auto& engine = IOSAudioEngine::Get();
        const auto info = engine.Info();
        auto& ms = engine.Mixer().Stats();

        // callback rate over the time since the previous report
        static std::mutex s_rateMutex;
        static uint64_t s_lastCallbacks = 0;
        static auto s_lastTime = std::chrono::steady_clock::now();
        double callbackHz = 0.0;
        {
            std::lock_guard lock(s_rateMutex);
            const auto now = std::chrono::steady_clock::now();
            const double secs = std::chrono::duration<double>(now - s_lastTime).count();
            const uint64_t cb = ms.callbacks.load();
            if (secs > 0.05)
            {
                callbackHz = (double)(cb - s_lastCallbacks) / secs;
                s_lastCallbacks = cb;
                s_lastTime = now;
            }
        }

        std::string out;
        char line[256];
        snprintf(line, sizeof(line), "Audio out: %.0f Hz, %ld ch, %.1f ms buffer, %s%s",
                 info.sampleRate, info.channels, info.ioBufferMs, info.route.c_str(), info.unitRunning ? "" : " (stopped)");
        out += line;
        snprintf(line, sizeof(line), "\nMix: 48000 Hz float32 stereo; output units %u (created %llu), streams %u playing %u",
                 info.unitsAlive, (unsigned long long)info.unitsCreated, ms.streams.load(), ms.playingStreams.load());
        out += line;
        snprintf(line, sizeof(line), "\nCallbacks %.0f/s, %u frames; peak %.1f dBFS (pre-limit %.1f); limited %llu frames, clipped %llu",
                 callbackHz, ms.lastCallbackFrames.load(), Db(ms.peakOutMilli.load() / 1000.0), Db(ms.peakMixMilli.load() / 1000.0),
                 (unsigned long long)ms.limitedFrames.load(), (unsigned long long)ms.clippedSamples.load());
        out += line;
        engine.Mixer().ForEachStream([&](AudioMixStream& s) {
            const auto& c = s.GetConfig();
            const auto& st = s.Stats();
            const double queuedMs = 1000.0 * (double)s.QueuedFrames() / (double)c.sampleRate;
            snprintf(line, sizeof(line),
                     "\n%s %u Hz %u ch s16%s: queued %.0f ms, fed %llu blocks, overruns %llu, underruns %llu (%llu frames), "
                     "trims %llu, peak %.1f dBFS, at rail %llu, DC %.3f, vol %d",
                     StreamKindName(c.kind), c.sampleRate, c.channels, s.IsPlaying() ? "" : " (paused)", queuedMs,
                     (unsigned long long)st.blocksFed.load(), (unsigned long long)st.overrunBlocks.load(),
                     (unsigned long long)st.underrunEvents.load(), (unsigned long long)st.underrunFrames.load(),
                     (unsigned long long)st.latencyTrims.load(), Db(st.peakIn.load() / 32768.0),
                     (unsigned long long)st.railSamples.load(), st.dcMilli.load() / 1000.0, s.GetVolume());
            out += line;
        });
        {
            // What the game itself sends the GamePad, measured in the emulated audio hardware (ax_out.cpp).
            const auto& m = g_audioMirrorStats;
            const uint64_t compared = m.framesCompared.load();
            const double pct = compared ? 100.0 * (double)m.framesMirrored.load() / (double)compared : 0.0;
            snprintf(line, sizeof(line),
                     "\nGamePad mix vs TV: %llu frames with both, %.0f%% copies (last r=%.2f), GamePad-only %llu, TV-only %llu; "
                     "GamePad blocks played %llu, copies skipped %llu",
                     (unsigned long long)compared, pct, m.lastCorrelationMilli.load() / 1000.0,
                     (unsigned long long)m.framesPadOnly.load(), (unsigned long long)m.framesTvOnly.load(),
                     (unsigned long long)m.padBlocksPlayed.load(), (unsigned long long)m.padBlocksSkipped.load());
            out += line;
        }
        if (info.restarts || info.routeChanges || info.interruptions || ms.busyCallbacks.load())
        {
            snprintf(line, sizeof(line), "\nRestarts %llu, route changes %llu, interruptions %llu, busy callbacks %llu",
                     (unsigned long long)info.restarts, (unsigned long long)info.routeChanges,
                     (unsigned long long)info.interruptions, (unsigned long long)ms.busyCallbacks.load());
            out += line;
        }
        return out;
    }
}

#endif
