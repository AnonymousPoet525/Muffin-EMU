//
//  iOSAudioAPI.h
//  cemuMain
//
//  Created by Stossy11 on 5/3/2026.
//  Reworked by the MuffinEMU Development Team: one output unit for the whole app (see AudioMixCore.h).
//

#pragma once

#include "IAudioAPI.h"
#include "AudioMixCore.h"
#include "iOSDeviceDescription.h"
#include <TargetConditionals.h>
#include <memory>
#include <string>
#include <vector>

#if defined(__APPLE__) && TARGET_OS_IOS

// One emulated output (TV, GamePad or Skylanders portal speaker). It owns no CoreAudio objects: it is a
// stream inside the app's single output engine (IOSAudioEngine in iOSAudioAPI.mm), which owns the one
// RemoteIO unit and the AVAudioSession setup. Creating or destroying devices never touches the session.
class IOSAudioAPI : public IAudioAPI
{
public:
    IOSAudioAPI(uint32 samplerate,
                uint32 channels,
                uint32 samples_per_block,
                uint32 bits_per_sample,
                muffin_audio::StreamKind kind = muffin_audio::StreamKind::Other);

    virtual ~IOSAudioAPI();

    virtual AudioAPI GetType() const override { return IOSAudio; }
    virtual bool Play() override;
    virtual bool Stop() override;
    virtual bool NeedAdditionalBlocks() const override;
    virtual bool FeedBlock(sint16* data) override;
    virtual void SetVolume(sint32 volume) override;

    static std::vector<IAudioAPI::DeviceDescriptionPtr> GetDevices();

private:
    std::unique_ptr<muffin_audio::AudioMixStream> m_stream;
};

namespace IOSAudio
{
    // Human-readable audio report (output format, every stream's buffer health, peaks, clipping, underruns).
    // Safe from any thread; cheap enough to poll a few times a second.
    std::string DiagnosticsText();
    // Clears the peak meters (not the counters) so the next report shows the peaks since now.
    void ResetPeaks();
    // Whether the Skylanders portal speaker (Trap Team traps) is played through the device. Off by default.
    void SetPortalSpeakerEnabled(bool enabled);
    bool PortalSpeakerEnabled();
}

#endif // TARGET_OS_IOS
