// MuffinEMU â€” code by the MuffinEMU Development Team.
// Copyright (c) 2026 MuffinEMU Development Team.
// SPDX-License-Identifier: MPL-2.0
//
// Regression tests for the iOS audio mix path (src/audio/AudioMixCore.h): the same code that runs in the
// CoreAudio render callback on the phone, driven here by a simulated producer and render thread. They
// check behaviour (no duplicated or lost samples, channel separation, rate conversion, headroom, pause,
// restart, switching titles, long runs), not CoreAudio itself, which only the iPhone can test.
#include "audio/AudioMixCore.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace muffin_audio;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond, ...)                                                                    \
	do                                                                                      \
	{                                                                                       \
		++g_checks;                                                                         \
		if (!(cond))                                                                        \
		{                                                                                   \
			++g_failures;                                                                   \
			std::printf("  FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond);                \
			std::printf(__VA_ARGS__);                                                       \
			std::printf("\n");                                                              \
		}                                                                                   \
	} while (0)

static constexpr double kPi = 3.14159265358979323846;
static constexpr uint32_t kAxBlock = 576; // 4 AX frames of 144 samples, as ax_out.cpp feeds them

static AudioMixStream::Config TvConfig(uint32_t channels = 2)
{
	AudioMixStream::Config c;
	c.kind = StreamKind::TV;
	c.sampleRate = 48000;
	c.channels = channels;
	c.framesPerBlock = kAxBlock;
	c.blockCount = 24;
	c.startFrames = kAxBlock * 2;
	c.maxQueuedFrames = kAxBlock * 6;
	return c;
}

static AudioMixStream::Config PortalConfig()
{
	AudioMixStream::Config c;
	c.kind = StreamKind::Portal;
	c.sampleRate = 8000;
	c.channels = 1;
	c.framesPerBlock = 32;
	c.blockCount = 64;
	c.startFrames = 32 * 8;
	c.maxQueuedFrames = 32 * 40;
	c.dcBlock = true;
	return c;
}

// A signal generator that hands out one block at a time.
struct Source
{
	uint32_t channels;
	std::function<int16_t(uint64_t frame, uint32_t ch)> fn;
	uint64_t frame = 0;
	std::vector<int16_t> Next(uint32_t frames)
	{
		std::vector<int16_t> b((size_t)frames * channels);
		for (uint32_t i = 0; i < frames; ++i, ++frame)
			for (uint32_t c = 0; c < channels; ++c)
				b[(size_t)i * channels + c] = fn(frame, c);
		return b;
	}
};

static std::vector<float> Render(AudioMixer& m, uint32_t frames)
{
	std::vector<float> out((size_t)frames * 2);
	m.Render(out.data(), frames);
	return out;
}

// Producer and consumer run in lockstep at real-time rate: one block in for every block's worth out.
static std::vector<float> RunPaced(AudioMixer& m, AudioMixStream& s, Source& src, uint32_t totalOutFrames, uint32_t cbFrames)
{
	std::vector<float> all;
	all.reserve((size_t)totalOutFrames * 2);
	const double framesPerOut = (double)s.GetConfig().sampleRate / 48000.0;
	double owed = (double)s.GetConfig().startFrames + s.GetConfig().framesPerBlock; // prime to the start level
	for (uint32_t done = 0; done < totalOutFrames; done += cbFrames)
	{
		owed += framesPerOut * cbFrames;
		while (owed >= s.GetConfig().framesPerBlock)
		{
			auto b = src.Next(s.GetConfig().framesPerBlock);
			s.Feed(b.data(), s.GetConfig().framesPerBlock);
			owed -= s.GetConfig().framesPerBlock;
		}
		auto o = Render(m, cbFrames);
		all.insert(all.end(), o.begin(), o.end());
	}
	return all;
}

// 1 + 12: every fed sample comes out exactly once, in order: no duplicated, replayed or lost audio.
static void TestContinuousNoDuplicates()
{
	std::printf("continuous playback, no duplicated or lost samples\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig());
	mixer.Add(&tv);
	tv.SetPlaying(true);
	// a counter on the left, its negative on the right: any repeat, skip or swap shows up
	Source src{2, [](uint64_t f, uint32_t c) { const int16_t v = (int16_t)(f % 30000); return c == 0 ? v : (int16_t)-v; }};
	const auto out = RunPaced(mixer, tv, src, 48000 * 20, 470); // 20 s, odd callback size like a real route
	// skip the 2 ms fade-in at start
	size_t start = 96 * 2;
	int repeats = 0, skips = 0, swaps = 0, firstBad = -1;
	int prev = (int)std::lround(out[start] * 32768.0f);
	for (size_t i = start + 2; i < out.size(); i += 2)
	{
		const int l = (int)std::lround(out[i] * 32768.0f);
		const int r = (int)std::lround(out[i + 1] * 32768.0f);
		if (l != -r) ++swaps;
		const int expect = (prev + 1) % 30000;
		if (l == prev) ++repeats;
		else if (l != expect) { ++skips; if (firstBad < 0) firstBad = (int)(i / 2); }
		prev = l;
	}
	CHECK(repeats == 0, "%d repeated samples", repeats);
	CHECK(skips == 0, "%d discontinuities (first at frame %d)", skips, firstBad);
	CHECK(swaps == 0, "%d frames with left/right mixed up", swaps);
	CHECK(tv.Stats().underrunEvents.load() == 0, "underruns: %llu (the initial pre-buffer wait is not one)", (unsigned long long)tv.Stats().underrunEvents.load());
	CHECK(tv.Stats().overrunBlocks.load() == 0, "overruns: %llu", (unsigned long long)tv.Stats().overrunBlocks.load());
	CHECK(mixer.Stats().limitedFrames.load() == 0, "limiter touched a single unity stream");
}

// 2: what goes in on the left stays on the left.
static void TestStereoSeparation()
{
	std::printf("stereo channel separation\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig());
	mixer.Add(&tv);
	tv.SetPlaying(true);
	Source src{2, [](uint64_t f, uint32_t c) { return c == 0 ? (int16_t)(12000 * std::sin(2 * kPi * 440 * f / 48000.0)) : (int16_t)0; }};
	const auto out = RunPaced(mixer, tv, src, 48000, 512);
	double leftEnergy = 0, rightEnergy = 0;
	for (size_t i = 0; i < out.size(); i += 2)
	{
		leftEnergy += out[i] * out[i];
		rightEnergy += out[i + 1] * out[i + 1];
	}
	CHECK(leftEnergy > 100.0, "left channel is silent (%f)", leftEnergy);
	CHECK(rightEnergy == 0.0, "right channel picked up %g of the left", rightEnergy);
}

// 3: 8 kHz portal audio is converted to 48 kHz at the right pitch and without audible error.
static void TestSampleRateConversion()
{
	std::printf("sample-rate conversion 8 kHz -> 48 kHz\n");
	AudioMixer mixer;
	AudioMixStream portal(PortalConfig());
	mixer.Add(&portal);
	portal.SetPlaying(true);
	const double f0 = 1000.0, amp = 16000.0;
	Source src{1, [&](uint64_t f, uint32_t) { return (int16_t)std::lround(amp * std::sin(2 * kPi * f0 * f / 8000.0)); }};
	const auto out = RunPaced(mixer, portal, src, 48000 * 2, 480);
	// pitch: count rising zero crossings over the steady part (after 0.5 s)
	size_t from = 24000 * 2, crossings = 0;
	for (size_t i = from + 2; i < out.size(); i += 2)
		if (out[i - 2] < 0 && out[i] >= 0) ++crossings;
	const double seconds = (double)(out.size() / 2 - from / 2) / 48000.0;
	const double measured = crossings / seconds;
	CHECK(std::fabs(measured - f0) < 5.0, "tone came out at %.1f Hz instead of %.0f Hz", measured, f0);
	// level: RMS of a sine is amp/sqrt(2); the DC blocker and interpolation may only shave a little off
	double sum = 0; size_t n = 0;
	for (size_t i = from; i < out.size(); i += 2) { sum += out[i] * out[i]; ++n; }
	const double rms = std::sqrt(sum / n) * 32768.0;
	const double expected = amp / std::sqrt(2.0);
	CHECK(std::fabs(20 * std::log10(rms / expected)) < 0.5, "level off by %.2f dB", 20 * std::log10(rms / expected));
	// mono goes to both sides equally
	bool same = true;
	for (size_t i = from; i < out.size(); i += 2) same &= out[i] == out[i + 1];
	CHECK(same, "mono portal audio is not centred");
}

// 4 + 5: the TV and GamePad mixes of the same sound summed (what produced doubled, clipping audio when
// they were two separate output units): never beyond full scale, never clamped, and a lone stream is
// untouched.
static void TestHighAmplitudeAndMixing()
{
	std::printf("high amplitude, mixing headroom\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig()), pad(TvConfig());
	mixer.Add(&tv);
	mixer.Add(&pad);
	tv.SetPlaying(true);
	pad.SetPlaying(true);
	Source a{2, [](uint64_t f, uint32_t) { return (int16_t)(f % 96 < 48 ? 32767 : -32768); }}; // full-scale square
	Source b = a;
	std::vector<float> all;
	for (int k = 0; k < 400; ++k)
	{
		auto ba = a.Next(kAxBlock), bb = b.Next(kAxBlock);
		tv.Feed(ba.data(), kAxBlock);
		pad.Feed(bb.data(), kAxBlock);
		auto o = Render(mixer, kAxBlock);
		all.insert(all.end(), o.begin(), o.end());
	}
	float peak = 0;
	for (float v : all) peak = std::max(peak, std::fabs(v));
	CHECK(peak <= 1.0f, "output peak %.3f is beyond full scale", peak);
	CHECK(mixer.Stats().clippedSamples.load() == 0, "%llu samples had to be clamped", (unsigned long long)mixer.Stats().clippedSamples.load());
	CHECK(mixer.Stats().limitedFrames.load() > 0, "the limiter never engaged on a 2x full-scale sum");
	CHECK(tv.Stats().railSamples.load() > 0, "samples arriving at the int16 rail were not counted");
	CHECK(mixer.Stats().peakMixMilli.load() > 1900, "pre-limiter peak not measured (%u)", mixer.Stats().peakMixMilli.load());

	// one stream at full scale and unity volume passes through bit-exact
	AudioMixer solo;
	AudioMixStream one(TvConfig());
	solo.Add(&one);
	one.SetPlaying(true);
	Source c{2, [](uint64_t f, uint32_t) { return (int16_t)(f % 2 ? 32767 : -32768); }};
	const auto out = RunPaced(solo, one, c, 48000, 512);
	bool exact = true;
	for (size_t i = 200 * 2; i < out.size(); ++i)
		exact &= (out[i] == 32767.0f / 32768.0f || out[i] == -1.0f);
	CHECK(exact, "a lone full-scale stream was altered");
	CHECK(solo.Stats().limitedFrames.load() == 0, "limiter engaged on a lone unity stream");

	// volume 100 (+6 dB) on a hot signal is limited, not wrapped or clamped
	AudioMixer loud;
	AudioMixStream boosted(TvConfig());
	boosted.SetVolume(100);
	loud.Add(&boosted);
	boosted.SetPlaying(true);
	Source d{2, [](uint64_t f, uint32_t) { return (int16_t)(30000 * std::sin(2 * kPi * 200 * f / 48000.0)); }};
	const auto lo = RunPaced(loud, boosted, d, 48000, 512);
	float lpeak = 0;
	for (float v : lo) lpeak = std::max(lpeak, std::fabs(v));
	CHECK(lpeak <= 1.0f && loud.Stats().clippedSamples.load() == 0, "boosted stream clipped (peak %.3f)", lpeak);

	// two quiet streams add exactly
	AudioMixer sum;
	AudioMixStream s1(TvConfig()), s2(TvConfig());
	sum.Add(&s1); sum.Add(&s2);
	s1.SetPlaying(true); s2.SetPlaying(true);
	std::vector<int16_t> b1((size_t)kAxBlock * 2, 1000), b2((size_t)kAxBlock * 2, 2000);
	for (int k = 0; k < 4; ++k) { s1.Feed(b1.data(), kAxBlock); s2.Feed(b2.data(), kAxBlock); }
	const auto so = Render(sum, kAxBlock * 2);
	CHECK(std::fabs(so.back() - 3000.0f / 32768.0f) < 1e-6f, "sum of 1000 and 2000 came out as %f", so.back() * 32768.0f);
}

// 6: pausing consumes nothing and resuming continues from the same sample.
static void TestPauseResume()
{
	std::printf("repeated pause and resume\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig());
	mixer.Add(&tv);
	tv.SetPlaying(true);
	Source src{2, [](uint64_t f, uint32_t) { return (int16_t)(f % 20000 + 100); }};
	for (int k = 0; k < 4; ++k) { auto b = src.Next(kAxBlock); tv.Feed(b.data(), kAxBlock); }
	std::vector<int> seen;
	for (int cycle = 0; cycle < 50; ++cycle)
	{
		auto o = Render(mixer, 256);
		for (size_t i = 0; i < o.size(); i += 2) seen.push_back((int)std::lround(o[i] * 32768.0f));
		tv.SetPlaying(false);
		const size_t queued = tv.QueuedFrames();
		auto silent = Render(mixer, 256);
		bool allZero = true;
		for (float v : silent) allZero &= v == 0.0f;
		CHECK(allZero, "paused stream still produced sound (cycle %d)", cycle);
		CHECK(tv.QueuedFrames() == queued, "pause consumed audio (cycle %d)", cycle);
		tv.SetPlaying(true);
		auto b = src.Next(256);
		tv.Feed(b.data(), 256);
	}
	// after the fade-in, every value follows the previous one: no repeat, no skip across 50 pauses
	int bad = 0;
	for (size_t i = 97; i < seen.size(); ++i)
		if (seen[i] != seen[i - 1] + 1 && !(seen[i - 1] == 20099 && seen[i] == 100)) ++bad;
	CHECK(bad == 0, "%d discontinuities across pause/resume", bad);
}

// 7 + 8 + 9: a title stops (its streams are destroyed), the menus run with no stream, another title starts.
// Nothing of the first title may be heard in the second, and the output never doubles.
static void TestRestartAndSwitchTitles()
{
	std::printf("game restart, switching titles, menu to game\n");
	AudioMixer mixer;
	// menus: no streams, render must be silent and cheap
	auto menu = Render(mixer, 512);
	bool silent = true;
	for (float v : menu) silent &= v == 0.0f;
	CHECK(silent, "the menus produced sound with no stream");

	for (int title = 0; title < 6; ++title)
	{
		const int16_t level = (int16_t)(title % 2 ? 9000 : -9000); // alternate the sign per title
		auto tv = std::make_unique<AudioMixStream>(TvConfig());
		mixer.Add(tv.get());
		tv->SetPlaying(true);
		std::vector<int16_t> blk((size_t)kAxBlock * 2, level);
		for (int k = 0; k < 6; ++k) tv->Feed(blk.data(), kAxBlock);
		// stop part-way, with audio still queued (what a quit does)
		auto o = Render(mixer, 1000);
		bool wrongSign = false;
		for (float v : o) wrongSign |= (level > 0 ? v < 0.0f : v > 0.0f);
		CHECK(!wrongSign, "title %d heard audio left over from the previous title", title);
		CHECK(mixer.Stats().streams.load() == 1, "title %d: %u streams registered (expected 1)", title, mixer.Stats().streams.load());
		tv->SetPlaying(false);
		mixer.Remove(tv.get());
		tv.reset();
		auto after = Render(mixer, 512);
		bool quiet = true;
		for (float v : after) quiet &= v == 0.0f;
		CHECK(quiet, "audio kept playing after title %d was closed", title);
	}
	CHECK(mixer.Stats().streams.load() == 0, "streams left behind after closing every title");
}

// 10: an hour of audio with an irregular producer (as the emulator's audio timer is): bounded latency,
// no overruns, underruns only where the producer really fell behind.
static void TestExtendedPlayback()
{
	std::printf("extended playback with an irregular producer\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig());
	mixer.Add(&tv);
	tv.SetPlaying(true);
	Source src{2, [](uint64_t f, uint32_t c) { return (int16_t)(8000 * std::sin(2 * kPi * (c ? 330 : 220) * f / 48000.0)); }};
	std::mt19937 rng(1234);
	std::uniform_int_distribution<int> jitter(-1, 1);
	double owed = kAxBlock * 3;
	size_t maxQueued = 0;
	const uint64_t totalFrames = 48000ull * 60 * 60;
	for (uint64_t done = 0; done < totalFrames; done += 480)
	{
		owed += 480;
		// deliver in whole blocks, sometimes one late, sometimes one early
		int blocks = (int)(owed / kAxBlock) + jitter(rng);
		if (blocks < 0) blocks = 0;
		for (int k = 0; k < blocks && owed >= -(double)kAxBlock; ++k)
		{
			auto b = src.Next(kAxBlock);
			tv.Feed(b.data(), kAxBlock);
			owed -= kAxBlock;
		}
		std::vector<float> out(960);
		mixer.Render(out.data(), 480);
		maxQueued = std::max(maxQueued, tv.QueuedFrames());
	}
	CHECK(tv.Stats().overrunBlocks.load() == 0, "%llu overruns", (unsigned long long)tv.Stats().overrunBlocks.load());
	CHECK(maxQueued <= kAxBlock * 8, "latency grew to %.0f ms", maxQueued / 48.0);
	CHECK(tv.Stats().underrunEvents.load() <= 2, "%llu underruns in an hour with a producer that keeps up", (unsigned long long)tv.Stats().underrunEvents.load());
	CHECK(mixer.Stats().clippedSamples.load() == 0, "clipping during a long run");
}

// A stall followed by a burst (the AX timer catching up) must not leave the sound lagging behind the
// picture for the rest of the session.
static void TestLatencyTrim()
{
	std::printf("latency trim after a burst\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig());
	mixer.Add(&tv);
	tv.SetPlaying(true);
	Source src{2, [](uint64_t f, uint32_t) { return (int16_t)(f % 1000); }};
	for (int k = 0; k < 20; ++k) { auto b = src.Next(kAxBlock); tv.Feed(b.data(), kAxBlock); } // 240 ms at once
	Render(mixer, 480);
	CHECK(tv.Stats().latencyTrims.load() == 1, "backlog not trimmed (%llu)", (unsigned long long)tv.Stats().latencyTrims.load());
	CHECK(tv.QueuedFrames() <= kAxBlock * 2, "still %zu frames (%.0f ms) queued after the trim", tv.QueuedFrames(), tv.QueuedFrames() / 48.0);
}

// Running dry fades out instead of stepping to zero (no click), and the stream refills before resuming.
static void TestUnderrunIsSmooth()
{
	std::printf("underrun fades instead of clicking\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig());
	mixer.Add(&tv);
	tv.SetPlaying(true);
	std::vector<int16_t> blk((size_t)kAxBlock * 2, 20000);
	for (int k = 0; k < 3; ++k) tv.Feed(blk.data(), kAxBlock);
	auto o = Render(mixer, kAxBlock * 3 + 400);
	float maxStep = 0;
	for (size_t i = 2 * 200; i + 2 < o.size(); i += 2)
		maxStep = std::max(maxStep, std::fabs(o[i + 2] - o[i]));
	CHECK(maxStep < 0.06f, "a jump of %.3f full scale when the stream ran dry", maxStep);
	CHECK(tv.Stats().underrunEvents.load() == 1, "underrun not counted (%llu)", (unsigned long long)tv.Stats().underrunEvents.load());
	CHECK(tv.Stats().underrunFrames.load() >= 400, "dry frames not counted");
	// one block is less than the start level: it must wait, not stutter
	tv.Feed(blk.data(), kAxBlock);
	auto w = Render(mixer, 64);
	CHECK(std::fabs(w[127]) < 0.01f, "resumed before the stream had refilled");
}

// 5.1 from the AX TV mix folds down to stereo with the front left only on the left.
static void TestSurroundDownmix()
{
	std::printf("surround downmix\n");
	AudioMixer mixer;
	AudioMixStream tv(TvConfig(6));
	mixer.Add(&tv);
	tv.SetPlaying(true);
	std::vector<int16_t> blk((size_t)kAxBlock * 6, 0);
	for (uint32_t i = 0; i < kAxBlock; ++i) { blk[i * 6 + 0] = 10000; blk[i * 6 + 3] = 30000; } // FL and LFE
	for (int k = 0; k < 4; ++k) tv.Feed(blk.data(), kAxBlock);
	auto o = Render(mixer, 512);
	CHECK(std::fabs(o[1000] - 10000.0f / 32768.0f) < 1e-5f, "front left came out as %f", o[1000] * 32768.0f);
	CHECK(o[1001] == 0.0f, "front left leaked into the right (%f)", o[1001] * 32768.0f);
}

// A stream with a constant offset (a portal that sends unsigned or biased PCM) does not push the mix off
// centre, and the offset is reported.
static void TestDcBlockAndReport()
{
	std::printf("DC offset removed and reported\n");
	AudioMixer mixer;
	AudioMixStream portal(PortalConfig());
	mixer.Add(&portal);
	portal.SetPlaying(true);
	Source src{1, [](uint64_t, uint32_t) { return (int16_t)-20000; }};
	const auto out = RunPaced(mixer, portal, src, 48000 * 3, 480);
	CHECK(std::fabs(out[out.size() - 2]) < 0.01f, "offset still %f after 3 s", out[out.size() - 2]);
	CHECK(portal.Stats().dcMilli.load() < -500, "DC offset not reported (%d)", portal.Stats().dcMilli.load());
}

// Feeding while full drops the block and counts it (never blocks the emulator, never overwrites unread audio).
static void TestOverrunCounted()
{
	std::printf("overrun counted, unread audio kept\n");
	AudioMixStream tv(TvConfig());
	std::vector<int16_t> blk((size_t)kAxBlock * 2, 5);
	int accepted = 0;
	for (int k = 0; k < 30; ++k) accepted += tv.Feed(blk.data(), kAxBlock) ? 1 : 0;
	CHECK(accepted == 24, "accepted %d blocks into a 24-block ring", accepted);
	CHECK(tv.Stats().overrunBlocks.load() == 6, "overruns counted: %llu", (unsigned long long)tv.Stats().overrunBlocks.load());
}

// The TV/GamePad comparison ax_out.cpp runs on every AX frame (AudioMixCore.h CompareMixes): it must call a
// copy a copy (also when quieter, as a GamePad mix often is), and must not call different sound a copy.
static void TestMirrorDetection()
{
	std::printf("TV/GamePad mirror detection\n");
	const uint32_t n = 144; // one AX frame
	std::vector<int16_t> tv(n * 2), pad(n * 2), other(n * 2), silent(n * 2, 0), tv6(n * 6, 0);
	for (uint32_t i = 0; i < n; ++i)
	{
		const double a = std::sin(2 * kPi * 440 * i / 48000.0), b = std::sin(2 * kPi * 1250 * i / 48000.0 + 0.7);
		tv[i * 2] = (int16_t)(12000 * a);
		tv[i * 2 + 1] = (int16_t)(9000 * a);
		pad[i * 2] = (int16_t)(6000 * a); // the same mix, 6 dB quieter
		pad[i * 2 + 1] = (int16_t)(4500 * a);
		other[i * 2] = other[i * 2 + 1] = (int16_t)(12000 * b);
		tv6[i * 6] = tv[i * 2];
		tv6[i * 6 + 1] = tv[i * 2 + 1];
		tv6[i * 6 + 2] = 5000; // centre and surround content must not matter: the front pair is compared
	}
	auto c1 = CompareMixes(tv.data(), 2, tv.data(), 2, n, false);
	CHECK(c1.IsCopy() && c1.correlation > 0.999, "identical mixes not seen as a copy (r=%.3f)", c1.correlation);
	auto c2 = CompareMixes(tv.data(), 2, pad.data(), 2, n, false);
	CHECK(c2.IsCopy(), "a quieter copy not seen as a copy (r=%.3f)", c2.correlation);
	auto c3 = CompareMixes(tv.data(), 2, other.data(), 2, n, false);
	CHECK(!c3.IsCopy() && c3.tvSound && c3.padSound, "unrelated sound called a copy (r=%.3f)", c3.correlation);
	auto c4 = CompareMixes(tv.data(), 2, silent.data(), 2, n, false);
	CHECK(c4.tvSound && !c4.padSound && !c4.IsCopy(), "silent GamePad mix misread");
	auto c5 = CompareMixes(silent.data(), 2, other.data(), 2, n, false);
	CHECK(!c5.tvSound && c5.padSound, "GamePad-only sound misread");
	auto c6 = CompareMixes(tv6.data(), 6, pad.data(), 2, n, false);
	CHECK(c6.IsCopy(), "copy not found against a 5.1 TV mix (r=%.3f)", c6.correlation);
	// big-endian storage, as in the emulated DMA buffers
	std::vector<int16_t> tvBE(tv.size()), padBE(pad.size());
	for (size_t i = 0; i < tv.size(); ++i)
	{
		const uint16_t t = (uint16_t)tv[i], p = (uint16_t)pad[i];
		tvBE[i] = (int16_t)(uint16_t)((t >> 8) | (t << 8));
		padBE[i] = (int16_t)(uint16_t)((p >> 8) | (p << 8));
	}
	auto c7 = CompareMixes(tvBE.data(), 2, padBE.data(), 2, n, true);
	CHECK(c7.IsCopy() && std::fabs(c7.correlation - c2.correlation) < 1e-9, "byte-swapped input gives a different answer");
	// a copy that is a whole frame late is not the same 3 ms of sound: no false positive from rhythmic music
	std::vector<int16_t> late(n * 2);
	for (uint32_t i = 0; i < n; ++i)
		late[i * 2] = late[i * 2 + 1] = (int16_t)(12000 * std::sin(2 * kPi * 700 * (i + 37) / 48000.0));
	std::vector<int16_t> now(n * 2);
	for (uint32_t i = 0; i < n; ++i)
		now[i * 2] = now[i * 2 + 1] = (int16_t)(12000 * std::sin(2 * kPi * 700 * i / 48000.0));
	auto c8 = CompareMixes(now.data(), 2, late.data(), 2, n, false);
	CHECK(!c8.IsCopy(), "an out-of-phase copy (0.77 ms late) counted as the same sound (r=%.3f)", c8.correlation);
}

// What skipping a mirrored GamePad block achieves at the output: with both streams playing the same sound the
// sum was twice the level (and limited); with the copy replaced by silence the output is the TV mix alone.
static void TestMirroredPadSkippedAtOutput()
{
	std::printf("mirrored GamePad block skipped: output equals the TV mix\n");
	AudioMixer both, skipped;
	AudioMixStream tvA(TvConfig()), padA(TvConfig()), tvB(TvConfig()), padB(TvConfig());
	both.Add(&tvA); both.Add(&padA);
	skipped.Add(&tvB); skipped.Add(&padB);
	for (auto* s : { &tvA, &padA, &tvB, &padB }) s->SetPlaying(true);
	Source src{2, [](uint64_t f, uint32_t) { return (int16_t)(20000 * std::sin(2 * kPi * 300 * f / 48000.0)); }};
	std::vector<int16_t> zeros((size_t)kAxBlock * 2, 0);
	std::vector<float> outBoth, outSkipped;
	for (int k = 0; k < 40; ++k)
	{
		auto b = src.Next(kAxBlock);
		tvA.Feed(b.data(), kAxBlock); padA.Feed(b.data(), kAxBlock);
		tvB.Feed(b.data(), kAxBlock); padB.Feed(zeros.data(), kAxBlock); // what ax_out.cpp feeds for a copy
		auto o1 = Render(both, kAxBlock), o2 = Render(skipped, kAxBlock);
		outBoth.insert(outBoth.end(), o1.begin(), o1.end());
		outSkipped.insert(outSkipped.end(), o2.begin(), o2.end());
	}
	float peakBoth = 0, peakSkipped = 0;
	for (size_t i = 200 * 2; i < outBoth.size(); ++i)
	{
		peakBoth = std::max(peakBoth, std::fabs(outBoth[i]));
		peakSkipped = std::max(peakSkipped, std::fabs(outSkipped[i]));
	}
	CHECK(std::fabs(peakSkipped - 20000.0f / 32768.0f) < 0.01f, "skipped-copy output peak %.3f, expected the TV level %.3f", peakSkipped, 20000.0f / 32768.0f);
	CHECK(peakBoth > peakSkipped * 1.5f, "summing both copies should be much louder (%.3f vs %.3f)", peakBoth, peakSkipped);
	CHECK(skipped.Stats().limitedFrames.load() == 0, "the TV mix alone should never need limiting");
}

// The stream starvation detector snd_core runs on looping voices (LoopPassTracker): a game that keeps refilling its
// ring buffer is never flagged, one whose mixer falls behind is, and an ordinary looped sound effect (a buffer that
// never changes) is never counted at all.
static void TestLoopPassTracker()
{
	using namespace muffin_audio;
	const size_t half = 4096;
	std::vector<uint8_t> buf(half);
	auto fill = [&](uint32_t seed) {
		for (size_t i = 0; i < half; i++)
			buf[i] = (uint8_t)((i * 31 + seed * 7919) >> 3) | 1;
	};

	// healthy stream: new samples every pass
	LoopPassTracker healthy;
	uint32_t counted = 0, stale = 0;
	for (uint32_t pass = 0; pass < 50; pass++)
	{
		fill(pass);
		const auto r = healthy.OnWrap(buf.data(), half);
		counted += r.counted;
		stale += r.stale;
	}
	CHECK(healthy.IsStreaming(), "a rewritten ring buffer is recognised as a stream");
	CHECK(counted == 49 && stale == 0, "healthy stream: %u passes counted, %u stale (want 49, 0)", counted, stale);

	// starved stream: every third pass the game did not refill in time
	LoopPassTracker starved;
	counted = stale = 0;
	uint32_t seed = 0;
	for (uint32_t pass = 0; pass < 60; pass++)
	{
		if (pass % 3 != 2)
			++seed;
		fill(seed);
		const auto r = starved.OnWrap(buf.data(), half);
		counted += r.counted;
		stale += r.stale;
	}
	CHECK(stale == 20, "starved stream: %u of %u passes flagged as replays (want 20)", stale, counted);

	// partly refilled: the game rewrote only the first two of eight segments before the wrap
	LoopPassTracker partial;
	fill(1);
	partial.OnWrap(buf.data(), half);
	fill(2);
	partial.OnWrap(buf.data(), half);
	std::vector<uint8_t> next = buf;
	fill(3);
	std::copy(buf.begin(), buf.begin() + half / 4, next.begin());
	const auto rp = partial.OnWrap(next.data(), half);
	CHECK(rp.counted && rp.stale, "a pass with 6 of 8 segments not refilled is a replay");

	// looped sound effect: identical every pass, never a stream, never counted
	LoopPassTracker sfx;
	fill(7);
	bool anyCounted = false;
	for (int pass = 0; pass < 20; pass++)
		anyCounted = anyCounted || sfx.OnWrap(buf.data(), half).counted;
	CHECK(!sfx.IsStreaming() && !anyCounted, "an unchanging looped sample is not treated as a stream");

	// silence in a stream is not a replay (a quiet moment, not starvation)
	LoopPassTracker quiet;
	fill(1);
	quiet.OnWrap(buf.data(), half);
	fill(2);
	quiet.OnWrap(buf.data(), half);
	std::vector<uint8_t> zeros(half, 0);
	quiet.OnWrap(zeros.data(), half);
	const auto rq = quiet.OnWrap(zeros.data(), half);
	CHECK(!rq.counted, "silent passes are not counted");
}

int main()
{
	TestMirrorDetection();
	TestMirroredPadSkippedAtOutput();
	TestContinuousNoDuplicates();
	TestStereoSeparation();
	TestSampleRateConversion();
	TestHighAmplitudeAndMixing();
	TestPauseResume();
	TestRestartAndSwitchTitles();
	TestExtendedPlayback();
	TestLatencyTrim();
	TestUnderrunIsSmooth();
	TestSurroundDownmix();
	TestDcBlockAndReport();
	TestOverrunCounted();
	TestLoopPassTracker();
	std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
