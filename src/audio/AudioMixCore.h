// MuffinEMU — code by the MuffinEMU Development Team.
// Copyright (c) 2026 MuffinEMU Development Team.
// SPDX-License-Identifier: MPL-2.0
// This notice must be kept in any copy or derivative (MPL-2.0 §3.4).
//
// The one audio mix path of the iOS build, kept free of Apple APIs so it can be unit tested on any host
// (tests/audio). The iOS backend owns exactly one output unit and one AudioMixer; every emulated output
// (TV, GamePad, Skylanders portal speaker) is an AudioMixStream inside it.
//
//   producer thread (AX / portal)          render thread (CoreAudio)
//   AudioMixStream::Feed  ──ring──►  AudioMixer::Render ─► AudioMixStream::RenderAdd (convert, resample,
//                                                         gain) ─► sum ─► limiter ─► float32 stereo out
//
// Mix format: 48 kHz (the Wii U's own rate), stereo, float32, interleaved. The output unit converts that to
// whatever rate and layout the current iOS route negotiated, so nothing here forces a hardware format.
#pragma once

#include "AudioRingBuffer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace muffin_audio
{
	constexpr uint32_t kMixRate = 48000;
	constexpr uint32_t kMaxStreamChannels = 6;

	enum class StreamKind : uint32_t
	{
		TV = 0,
		GamePad = 1,
		Portal = 2,
		Other = 3,
	};

	inline const char* StreamKindName(StreamKind k)
	{
		switch (k)
		{
		case StreamKind::TV: return "TV";
		case StreamKind::GamePad: return "GamePad";
		case StreamKind::Portal: return "Portal";
		default: return "Other";
		}
	}

	// Lock-free counters. Written by one thread each (noted per field), read by anyone for diagnostics.
	struct StreamStats
	{
		// producer
		std::atomic<uint64_t> blocksFed{0};
		std::atomic<uint64_t> framesFed{0};
		std::atomic<uint64_t> overrunBlocks{0};   // Feed found the ring full: the block was dropped
		std::atomic<uint32_t> peakIn{0};          // largest |sample| fed since the last ResetPeaks (0..32768)
		std::atomic<uint64_t> railSamples{0};     // samples fed at the int16 rail: clipped before they reached us
		std::atomic<int32_t> dcMilli{0};          // running mean of fed samples, in 1/1000 of full scale
		// consumer
		std::atomic<uint64_t> framesRendered{0};
		std::atomic<uint64_t> underrunEvents{0};  // times the stream ran dry while playing
		std::atomic<uint64_t> underrunFrames{0};  // output frames that had no data
		std::atomic<uint64_t> latencyTrims{0};    // backlog cut back to the target (sync restored)
		std::atomic<uint64_t> trimmedFrames{0};
	};

	inline void AtomicMax(std::atomic<uint32_t>& a, uint32_t v)
	{
		uint32_t cur = a.load(std::memory_order_relaxed);
		while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
	}

	// One emulated output. Feed() is called by exactly one producer thread, RenderAdd() by the render thread.
	class AudioMixStream
	{
	public:
		struct Config
		{
			StreamKind kind = StreamKind::Other;
			uint32_t sampleRate = kMixRate;
			uint32_t channels = 2;
			uint32_t framesPerBlock = 576;
			uint32_t blockCount = 24;      // ring capacity in blocks
			uint32_t startFrames = 0;      // after a start or an underrun, wait until this much is queued
			uint32_t maxQueuedFrames = 0;  // backlog above this is trimmed back to startFrames; 0 = never
			bool dcBlock = false;          // remove a constant offset (the portal stream)
		};

		explicit AudioMixStream(const Config& cfg)
			: m_cfg(Sanitize(cfg)),
			  m_ring((size_t)m_cfg.framesPerBlock * m_cfg.channels * sizeof(int16_t) * m_cfg.blockCount)
		{
			m_step = (double)m_cfg.sampleRate / (double)kMixRate;
		}

		AudioMixStream(const AudioMixStream&) = delete;
		AudioMixStream& operator=(const AudioMixStream&) = delete;

		const Config& GetConfig() const { return m_cfg; }
		StreamStats& Stats() { return m_stats; }
		const StreamStats& Stats() const { return m_stats; }

		// 0..100; 50 is unity (the level the game itself produced), 100 is +6 dB (limited, never wrapped).
		void SetVolume(int volume) { m_volume.store(std::clamp(volume, 0, 100), std::memory_order_relaxed); }
		int GetVolume() const { return m_volume.load(std::memory_order_relaxed); }

		void SetPlaying(bool playing) { m_playing.store(playing, std::memory_order_release); }
		bool IsPlaying() const { return m_playing.load(std::memory_order_acquire); }

		size_t QueuedFrames() const { return m_ring.size() / FrameBytes(); }
		size_t CapacityFrames() const { return (size_t)m_cfg.framesPerBlock * m_cfg.blockCount; }

		// Producer side. `frames` interleaved frames of signed 16-bit PCM in the stream's own rate and layout.
		bool Feed(const int16_t* data, uint32_t frames)
		{
			if (!data || frames == 0)
				return true;
			const size_t samples = (size_t)frames * m_cfg.channels;
			uint32_t peak = 0;
			uint64_t rail = 0;
			int64_t sum = 0;
			for (size_t i = 0; i < samples; ++i)
			{
				const int32_t s = data[i];
				const uint32_t mag = (uint32_t)(s < 0 ? -s : s);
				peak = std::max(peak, mag);
				rail += (s >= 32767 || s <= -32768) ? 1 : 0;
				sum += s;
			}
			AtomicMax(m_stats.peakIn, peak);
			if (rail)
				m_stats.railSamples.fetch_add(rail, std::memory_order_relaxed);
			// slow running mean (about one second at 48 kHz blocks): reveals a stream with a constant offset
			const double mean = (double)sum / (double)samples / 32768.0;
			m_dcAvg += (mean - m_dcAvg) * 0.02;
			m_stats.dcMilli.store((int32_t)std::lround(m_dcAvg * 1000.0), std::memory_order_relaxed);

			const bool ok = m_ring.write(reinterpret_cast<const uint8_t*>(data), samples * sizeof(int16_t));
			if (ok)
			{
				m_stats.blocksFed.fetch_add(1, std::memory_order_relaxed);
				m_stats.framesFed.fetch_add(frames, std::memory_order_relaxed);
			}
			else
				m_stats.overrunBlocks.fetch_add(1, std::memory_order_relaxed);
			return ok;
		}

		// Render side: converts `frames` output frames (48 kHz stereo float) and ADDS them into `out`.
		void RenderAdd(float* out, uint32_t frames)
		{
			if (!IsPlaying())
			{
				// paused or stopped: nothing is consumed, so resuming continues exactly where it stopped
				m_lastL = m_lastR = 0.0f;
				return;
			}
			TrimBacklog();
			const float gain = (float)m_volume.load(std::memory_order_relaxed) / 50.0f;
			uint32_t dry = 0;
			for (uint32_t i = 0; i < frames; ++i)
			{
				float l, r;
				if (!NextOutputFrame(l, r))
				{
					// ran dry: decay from the last value instead of cutting to zero (no click), and wait for a
					// refill before playing again (one clean gap instead of a stutter)
					if (!m_starving)
					{
						m_starving = true;
						m_stats.underrunEvents.fetch_add(1, std::memory_order_relaxed);
					}
					m_lastL *= 0.92f;
					m_lastR *= 0.92f;
					out[i * 2] += m_lastL;
					out[i * 2 + 1] += m_lastR;
					++dry;
					continue;
				}
				l *= gain * m_env;
				r *= gain * m_env;
				if (m_env < 1.0f)
					m_env = std::min(1.0f, m_env + kFadeStep);
				m_lastL = l;
				m_lastR = r;
				out[i * 2] += l;
				out[i * 2 + 1] += r;
			}
			m_stats.framesRendered.fetch_add(frames, std::memory_order_relaxed);
			if (dry)
				m_stats.underrunFrames.fetch_add(dry, std::memory_order_relaxed);
		}

		void ResetPeaks() { m_stats.peakIn.store(0, std::memory_order_relaxed); }

	private:
		static constexpr float kFadeStep = 1.0f / 96.0f; // 2 ms fade-in after a gap
		static constexpr uint32_t kChunkFrames = 256;

		static Config Sanitize(Config c)
		{
			c.channels = std::clamp<uint32_t>(c.channels, 1, kMaxStreamChannels);
			c.sampleRate = std::clamp<uint32_t>(c.sampleRate, 1000, 192000);
			c.framesPerBlock = std::max<uint32_t>(c.framesPerBlock, 1);
			c.blockCount = std::max<uint32_t>(c.blockCount, 2);
			const uint32_t cap = c.framesPerBlock * c.blockCount;
			c.startFrames = std::min(c.startFrames, cap / 2);
			if (c.maxQueuedFrames != 0)
				c.maxQueuedFrames = std::clamp(c.maxQueuedFrames, c.startFrames + c.framesPerBlock, cap);
			return c;
		}

		size_t FrameBytes() const { return (size_t)m_cfg.channels * sizeof(int16_t); }

		void TrimBacklog()
		{
			if (m_cfg.maxQueuedFrames == 0)
				return;
			const size_t queued = QueuedFrames() + (m_chunkCount - m_chunkPos);
			if (queued <= m_cfg.maxQueuedFrames)
				return;
			// keep the newest audio, so the sound lines up with the picture again
			size_t drop = queued - std::max<size_t>(m_cfg.startFrames, m_cfg.framesPerBlock);
			const size_t fromChunk = std::min(drop, (size_t)(m_chunkCount - m_chunkPos));
			m_chunkPos += (uint32_t)fromChunk;
			size_t left = drop - fromChunk;
			uint8_t scratch[1024];
			while (left > 0)
			{
				const size_t want = std::min(left * FrameBytes(), sizeof(scratch) / FrameBytes() * FrameBytes());
				const size_t got = m_ring.read(scratch, want);
				if (got == 0)
					break;
				left -= got / FrameBytes();
			}
			m_stats.latencyTrims.fetch_add(1, std::memory_order_relaxed);
			m_stats.trimmedFrames.fetch_add(drop - left, std::memory_order_relaxed);
		}

		// One source frame, already mapped to stereo float. False when the ring is empty (or still refilling).
		bool PullSourceFrame(float& l, float& r)
		{
			if (m_chunkPos >= m_chunkCount)
			{
				if (m_starving && QueuedFrames() < std::max<uint32_t>(m_cfg.startFrames, 1))
					return false;
				const size_t got = m_ring.read(reinterpret_cast<uint8_t*>(m_chunk.data()), (size_t)kChunkFrames * FrameBytes());
				m_chunkCount = (uint32_t)(got / FrameBytes());
				m_chunkPos = 0;
				if (m_chunkCount == 0)
					return false;
				if (m_starving)
				{
					m_starving = false;
					m_env = 0.0f; // fade back in
				}
			}
			const int16_t* s = m_chunk.data() + (size_t)m_chunkPos * m_cfg.channels;
			++m_chunkPos;
			MapToStereo(s, l, r);
			if (m_cfg.dcBlock)
			{
				// one-pole DC blocker: y = x - x1 + R*y1 (corner a few Hz at 8 kHz)
				const float yl = l - m_dcXl + 0.995f * m_dcYl;
				const float yr = r - m_dcXr + 0.995f * m_dcYr;
				m_dcXl = l; m_dcXr = r; m_dcYl = yl; m_dcYr = yr;
				l = yl; r = yr;
			}
			return true;
		}

		void MapToStereo(const int16_t* s, float& l, float& r) const
		{
			constexpr float k = 1.0f / 32768.0f;
			switch (m_cfg.channels)
			{
			case 1:
				l = r = s[0] * k;
				break;
			case 2:
				l = s[0] * k;
				r = s[1] * k;
				break;
			case 6:
			{
				// ax_out.cpp order: FL FR FC LFE BL BR. ITU-R BS.775 downmix, LFE omitted; the limiter catches the
				// rare sum above full scale.
				constexpr float c = 0.70710678f;
				l = (s[0] + c * s[2] + c * s[4]) * k;
				r = (s[1] + c * s[2] + c * s[5]) * k;
				break;
			}
			default:
				l = s[0] * k;
				r = s[1] * k;
				break;
			}
		}

		bool NextOutputFrame(float& l, float& r)
		{
			if (m_cfg.sampleRate == kMixRate)
				return PullSourceFrame(l, r);
			// Rate conversion to 48 kHz: 4-point cubic Hermite between h[1] and h[2].
			while (m_frac >= 1.0 || !m_primed)
			{
				float nl, nr;
				if (!PullSourceFrame(nl, nr))
					return false;
				for (int i = 0; i < 3; ++i)
				{
					m_hl[i] = m_hl[i + 1];
					m_hr[i] = m_hr[i + 1];
				}
				m_hl[3] = nl;
				m_hr[3] = nr;
				if (!m_primed)
				{
					if (++m_primeCount < 4)
						continue;
					m_primed = true;
					m_frac = 0.0;
					break;
				}
				m_frac -= 1.0;
			}
			const float t = (float)m_frac;
			l = Hermite(m_hl, t);
			r = Hermite(m_hr, t);
			m_frac += m_step;
			return true;
		}

		static float Hermite(const float* y, float t)
		{
			const float c0 = y[1];
			const float c1 = 0.5f * (y[2] - y[0]);
			const float c2 = y[0] - 2.5f * y[1] + 2.0f * y[2] - 0.5f * y[3];
			const float c3 = 0.5f * (y[3] - y[0]) + 1.5f * (y[1] - y[2]);
			return ((c3 * t + c2) * t + c1) * t + c0;
		}

		Config m_cfg;
		AudioRingBuffer m_ring;
		StreamStats m_stats;
		std::atomic<int> m_volume{50};
		std::atomic<bool> m_playing{false};

		// producer-only
		double m_dcAvg = 0.0;

		// render-only
		std::array<int16_t, kChunkFrames * kMaxStreamChannels> m_chunk{};
		uint32_t m_chunkPos = 0, m_chunkCount = 0;
		bool m_starving = true; // a new stream waits for startFrames before it plays
		float m_env = 0.0f;
		float m_lastL = 0.0f, m_lastR = 0.0f;
		double m_step = 1.0, m_frac = 0.0;
		bool m_primed = false;
		int m_primeCount = 0;
		float m_hl[4]{}, m_hr[4]{};
		float m_dcXl = 0, m_dcXr = 0, m_dcYl = 0, m_dcYr = 0;
	};

	// TV vs GamePad mix of the same AX frame (ax_out.cpp): does each have sound, and how alike are they? Normalized
	// correlation of the front left/right pair: 1.0 for an identical or scaled copy, about 0 for unrelated sound.
	// `byteSwapped`: the samples are stored big-endian (the emulated DMA buffers).
	struct MixComparison
	{
		bool tvSound = false, padSound = false;
		double correlation = 0.0;
		bool IsCopy() const { return tvSound && padSound && correlation >= 0.90; }
	};

	inline MixComparison CompareMixes(const int16_t* tv, uint32_t tvStride, const int16_t* pad, uint32_t padStride, uint32_t frames,
									  bool byteSwapped)
	{
		auto sample = [byteSwapped](const int16_t* p) -> double {
			const uint16_t raw = (uint16_t)*p;
			return (double)(int16_t)(byteSwapped ? (uint16_t)((raw >> 8) | (raw << 8)) : raw);
		};
		double dot = 0.0, eTv = 0.0, ePad = 0.0;
		for (uint32_t i = 0; i < frames; ++i)
		{
			for (uint32_t c = 0; c < 2; ++c)
			{
				const double t = sample(tv + (size_t)i * tvStride + std::min(c, tvStride - 1));
				const double p = sample(pad + (size_t)i * padStride + std::min(c, padStride - 1));
				dot += t * p;
				eTv += t * t;
				ePad += p * p;
			}
		}
		// "has sound": RMS above about -60 dBFS
		const double silence = (double)frames * 2.0 * (32768.0 * 0.001) * (32768.0 * 0.001);
		MixComparison r;
		r.tvSound = eTv > silence;
		r.padSound = ePad > silence;
		if (r.tvSound && r.padSound)
			r.correlation = dot / std::sqrt(eTv * ePad);
		return r;
	}

	struct MixerStats
	{
		std::atomic<uint64_t> callbacks{0};
		std::atomic<uint64_t> framesRendered{0};
		std::atomic<uint32_t> lastCallbackFrames{0};
		std::atomic<uint32_t> peakOutMilli{0};   // largest |output| since ResetPeaks, 1/1000 of full scale, post-limiter
		std::atomic<uint32_t> peakMixMilli{0};   // largest |sum| before the limiter
		std::atomic<uint64_t> limitedFrames{0};  // frames the limiter turned down (sum was above full scale)
		std::atomic<uint64_t> clippedSamples{0}; // samples that still had to be clamped (should stay 0)
		std::atomic<uint64_t> busyCallbacks{0};  // render found the stream list being changed: played silence
		std::atomic<uint32_t> streams{0};
		std::atomic<uint32_t> playingStreams{0};
	};

	// Sums every registered stream into one stereo float buffer and keeps it within full scale.
	class AudioMixer
	{
	public:
		void Add(AudioMixStream* s)
		{
			std::lock_guard lock(m_mutex);
			if (std::find(m_streams.begin(), m_streams.end(), s) == m_streams.end())
				m_streams.push_back(s);
			m_stats.streams.store((uint32_t)m_streams.size(), std::memory_order_relaxed);
		}

		// After Remove returns, the render thread is no longer touching `s` (it holds the same lock while it
		// renders), so the stream can be destroyed.
		void Remove(AudioMixStream* s)
		{
			std::lock_guard lock(m_mutex);
			m_streams.erase(std::remove(m_streams.begin(), m_streams.end(), s), m_streams.end());
			m_stats.streams.store((uint32_t)m_streams.size(), std::memory_order_relaxed);
		}

		bool AnyPlaying()
		{
			std::lock_guard lock(m_mutex);
			for (auto* s : m_streams)
				if (s->IsPlaying())
					return true;
			return false;
		}

		template<typename F>
		void ForEachStream(F&& f)
		{
			std::lock_guard lock(m_mutex);
			for (auto* s : m_streams)
				f(*s);
		}

		MixerStats& Stats() { return m_stats; }

		// Render thread. `out` receives `frames` interleaved stereo float frames at kMixRate.
		void Render(float* out, uint32_t frames)
		{
			std::fill(out, out + (size_t)frames * 2, 0.0f);
			m_stats.callbacks.fetch_add(1, std::memory_order_relaxed);
			m_stats.lastCallbackFrames.store(frames, std::memory_order_relaxed);
			{
				std::unique_lock lock(m_mutex, std::try_to_lock);
				if (!lock.owns_lock())
				{
					// a stream is being added or removed right now; never block the audio thread for it
					m_stats.busyCallbacks.fetch_add(1, std::memory_order_relaxed);
					return;
				}
				uint32_t playing = 0;
				for (auto* s : m_streams)
				{
					if (s->IsPlaying())
						++playing;
					s->RenderAdd(out, frames);
				}
				m_stats.playingStreams.store(playing, std::memory_order_relaxed);
			}
			Limit(out, frames);
			m_stats.framesRendered.fetch_add(frames, std::memory_order_relaxed);
		}

		void ResetPeaks()
		{
			m_stats.peakOutMilli.store(0, std::memory_order_relaxed);
			m_stats.peakMixMilli.store(0, std::memory_order_relaxed);
			ForEachStream([](AudioMixStream& s) { s.ResetPeaks(); });
		}

	private:
		// Peak limiter with a ceiling at full scale. A single stream at its default volume never reaches
		// it (int16 tops out just below 1.0), so normal playback passes through untouched; it only acts when
		// several streams or a volume boost add up to more than the output can carry, and it turns the whole
		// stereo frame down smoothly instead of squaring off the waveform.
		void Limit(float* out, uint32_t frames)
		{
			constexpr float kCeiling = 1.0f;
			const float release = 1.0f - std::exp(-1.0f / (0.080f * (float)kMixRate)); // ~80 ms recovery
			float peakMix = 0.0f, peakOut = 0.0f;
			uint64_t limited = 0, clipped = 0;
			for (uint32_t i = 0; i < frames; ++i)
			{
				float& l = out[i * 2];
				float& r = out[i * 2 + 1];
				const float peak = std::max(std::fabs(l), std::fabs(r));
				peakMix = std::max(peakMix, peak);
				const float target = peak > kCeiling ? kCeiling / peak : 1.0f;
				if (target < m_gain)
					m_gain = target;                       // instant attack
				else
					m_gain += (target - m_gain) * release; // smooth release, never above what this frame allows
				if (m_gain < 0.9999f)
				{
					l *= m_gain;
					r *= m_gain;
					++limited;
				}
				// gain = 1/peak can land a rounding step above 1.0: clamp that silently, count only real overs
				constexpr float kOver = 1.0001f;
				if (std::fabs(l) > 1.0f) { clipped += std::fabs(l) > kOver ? 1 : 0; l = std::clamp(l, -1.0f, 1.0f); }
				if (std::fabs(r) > 1.0f) { clipped += std::fabs(r) > kOver ? 1 : 0; r = std::clamp(r, -1.0f, 1.0f); }
				peakOut = std::max(peakOut, std::max(std::fabs(l), std::fabs(r)));
			}
			AtomicMax(m_stats.peakMixMilli, (uint32_t)(peakMix * 1000.0f));
			AtomicMax(m_stats.peakOutMilli, (uint32_t)(peakOut * 1000.0f));
			if (limited)
				m_stats.limitedFrames.fetch_add(limited, std::memory_order_relaxed);
			if (clipped)
				m_stats.clippedSamples.fetch_add(clipped, std::memory_order_relaxed);
		}

		std::mutex m_mutex;
		std::vector<AudioMixStream*> m_streams;
		MixerStats m_stats;
		float m_gain = 1.0f; // render-only
	};

	// Stream starvation check for one looping voice (used by snd_core's ax_mix.cpp). Middleware such as FMOD mixes in
	// software and plays the result through a looping voice whose buffer it keeps rewriting behind the read position.
	// If its mixer thread falls behind, the voice wraps round and plays the previous pass again: the sound repeats,
	// layers over itself and smears like an echo. Call OnWrap each time the voice wraps, with the first half of its loop:
	// that half was played half a pass ago, so it must have been rewritten since the previous wrap. A voice whose loop
	// never changes is an ordinary looped sound effect and is never counted.
	struct LoopPassResult
	{
		bool counted = false;          // a pass of a streamed voice with sound in it
		bool stale = false;            // most of the first half still held the previous pass's samples
		bool becameStreaming = false;  // first time this voice's buffer was seen to change
	};

	class LoopPassTracker
	{
	public:
		static constexpr uint32_t kSegments = 8;

		void Reset() { *this = LoopPassTracker{}; }
		bool IsStreaming() const { return m_streaming; }

		LoopPassResult OnWrap(const uint8_t* firstHalf, size_t bytes)
		{
			LoopPassResult r;
			const size_t segBytes = bytes / kSegments;
			if (segBytes == 0)
				return r;
			uint64_t h[kSegments];
			bool sound = false;
			for (uint32_t s = 0; s < kSegments; s++)
			{
				uint64_t hash = 1469598103934665603ull;
				const uint8_t* p = firstHalf + s * segBytes;
				for (size_t i = 0; i < segBytes; i++)
				{
					sound = sound || p[i] != 0;
					hash = (hash ^ p[i]) * 1099511628211ull;
				}
				h[s] = hash;
			}
			if (m_hasPrev)
			{
				uint32_t same = 0;
				for (uint32_t s = 0; s < kSegments; s++)
					same += h[s] == m_seg[s] ? 1 : 0;
				if (same < kSegments && !m_streaming)
				{
					m_streaming = true;
					r.becameStreaming = true;
				}
				if (m_streaming && sound)
				{
					r.counted = true;
					r.stale = same >= kSegments / 2;
				}
			}
			for (uint32_t s = 0; s < kSegments; s++)
				m_seg[s] = h[s];
			m_hasPrev = true;
			return r;
		}

	private:
		uint64_t m_seg[kSegments]{};
		bool m_hasPrev = false;
		bool m_streaming = false;
	};
}
