#pragma once

#if BOOST_OS_WINDOWS
#include <mmreg.h>
#endif

#include "config/CemuConfig.h"

class IAudioAPI
{
	friend class GeneralSettings2;

public:
	class DeviceDescription
	{
	public:
		explicit DeviceDescription(std::wstring name)
			: m_name(std::move(name)) { }

		virtual ~DeviceDescription() = default;
		virtual std::wstring GetIdentifier() const = 0;
		const std::wstring& GetName() const { return m_name; }

		bool operator==(const DeviceDescription& o) const
		{
			return GetIdentifier() == o.GetIdentifier();
		}

	private:
		std::wstring m_name;
	};

	using DeviceDescriptionPtr = std::shared_ptr<DeviceDescription>;

	enum AudioType
	{
		TV = 0,
		Gamepad,
		Portal
	};

	enum AudioAPI
	{
		DirectSound = 0,
		XAudio27,
		XAudio2,
		Cubeb,
        IOSAudio,

		AudioAPIEnd,
	};
	static constexpr uint32 kBlockCount = 24;

	IAudioAPI(uint32 samplerate, uint32 channels, uint32 samples_per_block, uint32 bits_per_sample);
	virtual ~IAudioAPI() = default;
	virtual AudioAPI GetType() const = 0;

	sint32 GetChannels() const { return m_channels; }

	virtual sint32 GetVolume() const { return m_volume; }
	virtual void SetVolume(sint32 volume) { m_volume = volume; }
	virtual void SetInputVolume(sint32 volume) { m_inputVolume = volume; }

	virtual bool NeedAdditionalBlocks() const = 0;
	virtual bool FeedBlock(sint16* data) = 0;
	virtual bool Play() = 0;
	virtual bool Stop() = 0;
	void SetAudioDelayOverride(uint32 delay);
	uint32 GetAudioDelay() const;

	static void PrintLogging();
	static void InitializeStatic();
	static bool IsAudioAPIAvailable(AudioAPI api);
	// False when this platform has been told not to play that output at all (the iOS portal speaker switch).
	static bool IsAudioTypeWanted(AudioType type);

	static std::unique_ptr<IAudioAPI> CreateDeviceFromConfig(AudioType type, sint32 rate, sint32 samples_per_block, sint32 bits_per_sample);
	static std::unique_ptr<IAudioAPI> CreateDeviceFromConfig(AudioType type, sint32 rate, sint32 channels, sint32 samples_per_block, sint32 bits_per_sample);
	static std::unique_ptr<IAudioAPI> CreateDevice(AudioAPI api, const DeviceDescriptionPtr& device, sint32 samplerate, sint32 channels, sint32 samples_per_block, sint32 bits_per_sample);
	static std::vector<DeviceDescriptionPtr> GetDevices(AudioAPI api);

protected:
	uint32 GetTargetQueuedBlocks() const;

#if BOOST_OS_WINDOWS
	WAVEFORMATEXTENSIBLE m_wfx{};
#endif

	uint32 m_samplerate, m_channels, m_samplesPerBlock, m_bitsPerSample;
	uint32 m_bytesPerBlock;

	sint32 m_volume = 0, m_inputVolume = 0;
	bool m_playing = false;

	static std::array<bool, AudioAPIEnd> s_availableApis;
	uint32 m_audioDelayOverride = 0;

private:
	static uint32 s_audioDelay;
	void InitWFX(sint32 samplerate, sint32 channels, sint32 bits_per_sample);
	static AudioChannels AudioTypeToChannels(AudioType type);
	static std::wstring GetDeviceFromType(AudioType type);
	static sint32 GetVolumeFromType(AudioType type);

};

using AudioAPIPtr = std::unique_ptr<IAudioAPI>;
extern std::shared_mutex g_audioMutex;
extern AudioAPIPtr g_tvAudio;

extern AudioAPIPtr g_padAudio;
extern std::atomic_int32_t g_padVolume;

extern AudioAPIPtr g_portalAudio;

// Measured in ax_out.cpp on every AX frame, whether or not GamePad audio is switched on: does the game send
// the GamePad a copy of what it sends the TV? Both mixes belong to the same 3 ms frame, so they are compared
// sample for sample (normalized correlation of the front pair), with no timing guesswork.
struct AudioMirrorStats
{
	std::atomic<uint64_t> framesCompared{0}; // both outputs had sound
	std::atomic<uint64_t> framesMirrored{0}; // GamePad mix was (nearly) a scaled copy of the TV mix
	std::atomic<uint64_t> framesPadOnly{0};  // GamePad had sound while the TV was silent
	std::atomic<uint64_t> framesTvOnly{0};   // TV had sound while the GamePad was silent
	std::atomic<int32_t> lastCorrelationMilli{0};
	std::atomic<uint64_t> padBlocksSkipped{0}; // iOS: mirrored GamePad blocks not played a second time
	std::atomic<uint64_t> padBlocksPlayed{0};
};
extern AudioMirrorStats g_audioMirrorStats;
