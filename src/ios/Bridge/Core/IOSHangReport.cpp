// MuffinEMU — code by the MuffinEMU Development Team.
// Copyright (c) 2026 MuffinEMU Development Team.
// SPDX-License-Identifier: MPL-2.0
//
// Hang report: one log block that tells a game that is still working (threads running, frames advancing,
// files being read, a network request in flight) from one that is stuck (every thread waiting, no GPU commands,
// a read that is never answered, one thread spinning on a call that never succeeds). Written on request and,
// while Settings > Performance Overlay > Diagnostics is on, every 15 seconds.
//
// Each guest thread is listed with the system function it is in and the functions that called it (from the
// import table Cemu keeps for the debugger, so names like coreinit.OSSleepTicks instead of bare addresses), and
// with its share of the emulated CPU time since the previous report. A thread at 90% that never leaves the same
// call is spinning on it.
//
// Thread records are copied under the scheduler lock (the same lock IOSTitlePause uses); names are looked up after
// it is released. Nothing here changes emulation state.
#include "Cafe/CafeSystem.h"
#include "Cafe/OS/libs/coreinit/coreinit_Thread.h"
#include "Cafe/OS/libs/coreinit/coreinit_Scheduler.h"
#include "Cafe/OS/libs/nsyshid/Infinity.h"
#include "Cafe/OS/libs/snd_core/ax.h"
#include "Cafe/OS/RPL/rpl_structs.h"
#include "Cafe/OS/RPL/rpl_symbol_storage.h"
#include "Cafe/HW/Espresso/PPCState.h"
#include "Cafe/HW/Latte/Core/LatteWaitInfo.h"
#include "Cafe/HW/MMU/MMU.h"
#include "audio/IAudioAPI.h"
#include "audio/iOSAudioAPI.h"
#include "Cemu/Logging/CemuLogging.h"

#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

void nlibcurl_GetStats(uint32& started, uint32& finished, sint32& inFlight, sint32& lastResult); // nlibcurl.cpp
void H264_GetStats(uint32& sessionsOpened, uint32& framesOutput, uint32& lastWidth, uint32& lastHeight); // H264Dec.cpp
extern "C" const char* cemu_bridge_memory_report_text(void); // CemuBridge.mm
std::vector<std::string> LatteTextureLoader_TakeDecodeTally(size_t maxEntries); // LatteTextureLoader.cpp

namespace iosu::fsa
{
	extern std::atomic<uint64> g_fsaReadBytes;
	extern std::atomic<uint64> g_fsaReads;
	extern std::atomic<uint64> g_fsaOpens;
	extern std::atomic<uint64> g_fsaOpenFailures;
	extern std::atomic<uint64> g_fsaReadNs;
	extern std::atomic<uint64> g_fsaReadMaxNs;
	extern std::atomic<uint64> g_fsaSlowReads;
}

namespace
{
	const char* StateName(uint32 suspendCounter, OSThread_t::THREAD_STATE state)
	{
		if (suspendCounter != 0)
			return "SUSPENDED";
		switch (state)
		{
		case OSThread_t::THREAD_STATE::STATE_NONE: return "NONE";
		case OSThread_t::THREAD_STATE::STATE_READY: return "READY";
		case OSThread_t::THREAD_STATE::STATE_RUNNING: return "RUNNING";
		case OSThread_t::THREAD_STATE::STATE_WAITING: return "WAITING";
		case OSThread_t::THREAD_STATE::STATE_MORIBUND: return "MORIBUND";
		default: return "?";
		}
	}

	struct ThreadSnapshot
	{
		uint32 addr = 0;
		std::string name;
		OSThread_t::THREAD_STATE state = OSThread_t::THREAD_STATE::STATE_NONE;
		uint32 suspendCounter = 0;
		sint32 priority = 0;
		uint32 affinity = 0;
		uint32 ip = 0, lr = 0, sp = 0, waitQ = 0;
		uint64 cycles = 0;
	};

	// "coreinit.OSWaitEvent", "game-m2+0x1a2b3c", or the bare address
	std::string Describe(uint32 addr)
	{
		char buf[160];
		if (addr == 0)
			return "0";
		if (RPLStoredSymbol* sym = rplSymbolStorage_getByAddress(addr))
		{
			snprintf(buf, sizeof(buf), "%s.%s", sym->libName ? (const char*)sym->libName : "?", sym->symbolName ? (const char*)sym->symbolName : "?");
			return buf;
		}
		if (RPLModule* mod = RPLLoader_FindModuleByCodeAddr(addr))
		{
			const uint32 textBase = mod->regionMappingBase_text.GetMPTR();
			snprintf(buf, sizeof(buf), "%s+0x%x", mod->moduleName.c_str(), addr - textBase);
			return buf;
		}
		snprintf(buf, sizeof(buf), "%08x", addr);
		return buf;
	}

	// Return addresses from the PowerPC stack back chain: [sp] holds the caller's sp, [caller sp + 4] the saved LR.
	std::vector<uint32> BackTrace(uint32 sp, uint32 maxFrames)
	{
		std::vector<uint32> frames;
		for (uint32 i = 0; i < maxFrames + 1 && sp != 0; i++)
		{
			if ((sp & 3) != 0 || !memory_isAddressRangeAccessible(sp, 8))
				break;
			const uint32 caller = memory_readU32(sp);
			if (caller <= sp || caller - sp > 0x100000 || !memory_isAddressRangeAccessible(caller, 8))
				break;
			const uint32 ret = memory_readU32(caller + 4);
			if (i > 0 && ret != 0) // the first saved LR is the one in the context
				frames.push_back(ret);
			sp = caller;
		}
		if (frames.size() > maxFrames)
			frames.resize(maxFrames);
		return frames;
	}

	std::mutex s_reportMutex;
	std::map<uint32, uint64> s_lastCycles; // thread address -> totalCycles at the previous report
	uint64 s_lastFsBytes = 0, s_lastFsReads = 0, s_lastFsOpens = 0, s_lastFsReadNs = 0, s_lastFsSlowReads = 0;
	uint64 s_lastAxFrames = 0, s_lastAxClamped = 0, s_lastAxSamples = 0, s_lastStreamPasses = 0, s_lastStreamStale = 0;
	std::chrono::steady_clock::time_point s_lastReportTime{};
	uint64 s_lastTitle = 0;
}

void IOSHangReport_Write(const char* reason)
{
	if (!CafeSystem::IsTitleRunning())
		return;
	std::lock_guard reportLock(s_reportMutex);

	const uint64 title = CafeSystem::GetForegroundTitleId();
	const auto now = std::chrono::steady_clock::now();
	if (title != s_lastTitle)
	{
		s_lastTitle = title;
		s_lastCycles.clear();
		s_lastReportTime = {};
		s_lastFsBytes = iosu::fsa::g_fsaReadBytes.load();
		s_lastFsReads = iosu::fsa::g_fsaReads.load();
		s_lastFsOpens = iosu::fsa::g_fsaOpens.load();
		s_lastFsReadNs = iosu::fsa::g_fsaReadNs.load();
		s_lastFsSlowReads = iosu::fsa::g_fsaSlowReads.load();
		iosu::fsa::g_fsaReadMaxNs.store(0);
		s_lastAxFrames = s_lastAxClamped = s_lastAxSamples = s_lastStreamPasses = s_lastStreamStale = 0;
	}
	const double secs = s_lastReportTime.time_since_epoch().count() == 0 ? 0.0 : std::chrono::duration<double>(now - s_lastReportTime).count();
	s_lastReportTime = now;

	std::vector<ThreadSnapshot> threads;
	{
		__OSLockScheduler();
		threads.reserve(activeThreadCount);
		for (sint32 i = 0; i < activeThreadCount; i++)
		{
			auto* t = reinterpret_cast<OSThread_t*>(memory_getPointerFromVirtualOffset(activeThread[i]));
			ThreadSnapshot s;
			s.addr = activeThread[i];
			s.name = t->threadName.IsNull() ? "(no name)" : t->threadName.GetPtr();
			s.state = t->state;
			s.suspendCounter = t->suspendCounter;
			s.priority = t->effectivePriority;
			s.affinity = (uint32)t->attr & 7;
			s.ip = t->context.srr0;
			s.lr = _swapEndianU32(t->context.lr);
			s.sp = _swapEndianU32(t->context.gpr[1]);
			s.waitQ = (uint32)t->currentWaitQueue.GetMPTR();
			s.cycles = t->totalCycles;
			threads.emplace_back(std::move(s));
		}
		__OSUnlockScheduler();
	}

	uint64 cycleSum = 0;
	std::vector<uint64> cycleDelta(threads.size(), 0);
	for (size_t i = 0; i < threads.size(); i++)
	{
		auto it = s_lastCycles.find(threads[i].addr);
		cycleDelta[i] = (it != s_lastCycles.end() && threads[i].cycles >= it->second) ? threads[i].cycles - it->second : 0;
		cycleSum += cycleDelta[i];
	}
	s_lastCycles.clear();
	for (const auto& t : threads)
		s_lastCycles[t.addr] = t.cycles;

	uint32 waiting = 0, runnable = 0;
	for (const auto& t : threads)
	{
		if (t.state == OSThread_t::THREAD_STATE::STATE_WAITING)
			++waiting;
		else if (t.state == OSThread_t::THREAD_STATE::STATE_READY || t.state == OSThread_t::THREAD_STATE::STATE_RUNNING)
			++runnable;
	}

	cemuLog_log(LogType::Force, "HANG REPORT ({}): {} guest threads, {} runnable, {} waiting{}", reason ? reason : "requested",
				threads.size(), runnable, waiting, secs > 0 ? fmt::format("; CPU share over the last {:.0f} s", secs) : std::string());
	for (size_t i = 0; i < threads.size(); i++)
	{
		const auto& t = threads[i];
		const double share = cycleSum ? 100.0 * (double)cycleDelta[i] / (double)cycleSum : 0.0;
		std::string calls = Describe(t.ip);
		const std::string lrName = Describe(t.lr);
		if (lrName != calls)
			calls += " <- " + lrName;
		for (uint32 ret : BackTrace(t.sp, 3))
			calls += " <- " + Describe(ret);
		cemuLog_log(LogType::Force, "  {:08x} {:<9} pri {:2} core mask {} cpu {:4.1f}% waitQ {:08x}  {} | in {}", t.addr,
					StateName(t.suspendCounter, t.state), t.priority, t.affinity, share, t.waitQ, t.name, calls);
	}

	auto& w = LatteWait::Get();
	const char* gpuWait = w.reason.load();
	cemuLog_log(LogType::Force, "  GPU: {} | PM4 packets {}, last opcode 0x{:x} | frames presented {} | command buffers {} submitted, {} done",
				gpuWait ? gpuWait : "running", w.pm4Count.load(), w.lastPM4Opcode.load(), w.presentedFrames.load(),
				w.cbSubmitted.load(), w.cbRetired.load());

	{
		const uint64 bytes = iosu::fsa::g_fsaReadBytes.load(), reads = iosu::fsa::g_fsaReads.load(), opens = iosu::fsa::g_fsaOpens.load();
		const uint64 readNs = iosu::fsa::g_fsaReadNs.load(), slowReads = iosu::fsa::g_fsaSlowReads.load();
		const uint64 maxNs = iosu::fsa::g_fsaReadMaxNs.exchange(0);
		cemuLog_log(LogType::Force, "  Files: {} opened ({} failed in total), {} reads, {:.1f} MB read since the last report; reading took {:.0f} ms, slowest read {:.1f} ms, {} over 20 ms",
					opens - s_lastFsOpens, iosu::fsa::g_fsaOpenFailures.load(), reads - s_lastFsReads, (double)(bytes - s_lastFsBytes) / (1024.0 * 1024.0),
					(double)(readNs - s_lastFsReadNs) / 1e6, (double)maxNs / 1e6, slowReads - s_lastFsSlowReads);
		s_lastFsBytes = bytes;
		s_lastFsReads = reads;
		s_lastFsOpens = opens;
		s_lastFsReadNs = readNs;
		s_lastFsSlowReads = slowReads;
	}

	{
		const auto unsupported = PPCInterpreter_getUnsupportedHLECalls();
		if (unsupported.empty())
			cemuLog_log(LogType::Force, "  Unimplemented system calls: none so far");
		else
		{
			std::string list;
			for (size_t i = 0; i < unsupported.size() && i < 12; i++)
				list += fmt::format("{}{} x{}", i ? ", " : "", unsupported[i].first, unsupported[i].second);
			cemuLog_log(LogType::Force, "  Unimplemented system calls (each returned 0): {}", list);
		}
	}

	uint32 curlStarted = 0, curlFinished = 0;
	sint32 curlInFlight = 0, curlLast = -1;
	nlibcurl_GetStats(curlStarted, curlFinished, curlInFlight, curlLast);
	cemuLog_log(LogType::Force, "  Network (nlibcurl): {} requests started, {} finished, {} waiting on a server, last result {}",
				curlStarted, curlFinished, curlInFlight, curlLast);
	const auto inf = nsyshid::g_infinitybase.GetStats();
	cemuLog_log(LogType::Force, "  Infinity Base: {} commands (last 0x{:02x}, {} unknown), {} reads, {} replies and {} figure events not yet read",
				inf.commands, inf.lastCommand, inf.unknownCommands, inf.reads, inf.queuedReplies, inf.queuedFigureEvents);
	uint32 h264Sessions = 0, h264Frames = 0, h264W = 0, h264H = 0;
	H264_GetStats(h264Sessions, h264Frames, h264W, h264H);
	cemuLog_log(LogType::Force, "  Video (system H.264 decoder): {} sessions opened, {} frames decoded and handed to the title, last {}x{}",
				h264Sessions, h264Frames, h264W, h264H);
	{
		const auto decoded = LatteTextureLoader_TakeDecodeTally(6);
		std::string list;
		for (size_t i = 0; i < decoded.size(); i++)
			list += (i ? ", " : "") + decoded[i];
		cemuLog_log(LogType::Force, "  Textures decoded since the last report (most first): {}", list.empty() ? std::string("none") : list);
	}

	{
		// the emulated mixer (snd_core): is it keeping real time, does its own mix clip, are streamed voices starved?
		auto& d = snd_core::g_axDiagnostics;
		const uint64 frames = d.tvFrames.load(), clamped = d.tvSamplesClamped.load(), samples = d.tvSamples.load();
		const uint64 passes = d.streamPasses.load(), stale = d.streamPassesStale.load();
		const uint64 dFrames = frames - s_lastAxFrames, dClamped = clamped - s_lastAxClamped, dSamples = samples - s_lastAxSamples;
		const uint64 dPasses = passes - s_lastStreamPasses, dStale = stale - s_lastStreamStale;
		const uint32 peak = d.tvPeak.exchange(0);
		const uint32 voices = d.voicesMax.exchange(0);
		const double framesPerSec = secs > 0 ? (double)dFrames / secs : 0.0;
		cemuLog_log(LogType::Force,
					"  Game audio (AX): {:.0f} frames/s (real time is 333), up to {} voices, mix peak {:.1f}% of full scale, "
					"{} samples clipped inside the console mix ({:.3f}%), GamePad mix clipped {}",
					framesPerSec, voices, peak / 327.68, dClamped, dSamples ? 100.0 * (double)dClamped / (double)dSamples : 0.0,
					d.drcSamplesClamped.load());
		cemuLog_log(LogType::Force,
					"  Game audio streams: {} streamed voices; {} loop passes, {} replayed old samples because the game had not refilled them ({:.1f}%)",
					d.streamingVoices.load(), dPasses, dStale, dPasses ? 100.0 * (double)dStale / (double)dPasses : 0.0);
		s_lastAxFrames = frames;
		s_lastAxClamped = clamped;
		s_lastAxSamples = samples;
		s_lastStreamPasses = passes;
		s_lastStreamStale = stale;
	}
	{
		// the host side: the iOS output, each stream's buffer health and the limiter
		std::istringstream text(IOSAudio::DiagnosticsText());
		std::string line;
		while (std::getline(text, line))
			cemuLog_log(LogType::Force, "  {}", line);
	}
	{
		std::istringstream text(cemu_bridge_memory_report_text());
		std::string line;
		while (std::getline(text, line))
			cemuLog_log(LogType::Force, "  {}", line);
	}
}
