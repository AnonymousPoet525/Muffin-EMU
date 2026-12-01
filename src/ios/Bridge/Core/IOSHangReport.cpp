// MuffinEMU — code by the MuffinEMU Development Team.
// Copyright (c) 2026 MuffinEMU Development Team.
// SPDX-License-Identifier: MPL-2.0
//
// Hang report: one log block that tells a game that is still working (threads running, frames advancing,
// a network request in flight) from one that is stuck (every thread waiting, no GPU commands, a read that is
// never answered). Written on request and, while Settings > Performance Overlay > Diagnostics is on, every
// 15 seconds, so a "stuck on the loading screen" report comes with the evidence in the log.
//
// It reads guest thread records under the scheduler lock (the same lock IOSTitlePause uses) and otherwise
// only counters that other parts keep anyway. Nothing here changes emulation state.
#include "Cafe/CafeSystem.h"
#include "Cafe/OS/libs/coreinit/coreinit_Thread.h"
#include "Cafe/OS/libs/coreinit/coreinit_Scheduler.h"
#include "Cafe/OS/libs/nsyshid/Infinity.h"
#include "Cafe/HW/Latte/Core/LatteWaitInfo.h"
#include "audio/IAudioAPI.h"
#include "Cemu/Logging/CemuLogging.h"

#include <cstdio>
#include <string>
#include <vector>

void nlibcurl_GetStats(uint32& started, uint32& finished, sint32& inFlight, sint32& lastResult); // nlibcurl.cpp
void H264_GetStats(uint32& sessionsOpened, uint32& framesOutput, uint32& lastWidth, uint32& lastHeight); // H264Dec.cpp

namespace
{
	const char* StateName(const OSThread_t* t)
	{
		if (t->suspendCounter != 0)
			return "SUSPENDED";
		const OSThread_t::THREAD_STATE state = t->state;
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
}

void IOSHangReport_Write(const char* reason)
{
	if (!CafeSystem::IsTitleRunning())
		return;

	std::vector<std::string> lines;
	char line[256];
	uint32 waiting = 0, runnable = 0;
	{
		__OSLockScheduler();
		for (sint32 i = 0; i < activeThreadCount; i++)
		{
			auto* t = reinterpret_cast<OSThread_t*>(memory_getPointerFromVirtualOffset(activeThread[i]));
			const char* name = t->threadName.IsNull() ? "(no name)" : t->threadName.GetPtr();
			const char* state = StateName(t);
			const OSThread_t::THREAD_STATE raw = t->state;
			if (raw == OSThread_t::THREAD_STATE::STATE_WAITING)
				++waiting;
			else if (raw == OSThread_t::THREAD_STATE::STATE_READY || raw == OSThread_t::THREAD_STATE::STATE_RUNNING)
				++runnable;
			const sint32 priority = t->effectivePriority;
			const uint32 ip = t->context.srr0;
			const uint32 lr = _swapEndianU32(t->context.lr);
			snprintf(line, sizeof(line), "  %08x %-9s pri %2d IP %08x LR %08x waitQ %08x  %s", (uint32)activeThread[i], state,
					 (int)priority, ip, lr, (uint32)t->currentWaitQueue.GetMPTR(), name);
			lines.emplace_back(line);
		}
		__OSUnlockScheduler();
	}

	auto& w = LatteWait::Get();
	const char* gpuWait = w.reason.load();
	uint32 curlStarted = 0, curlFinished = 0;
	sint32 curlInFlight = 0, curlLast = -1;
	nlibcurl_GetStats(curlStarted, curlFinished, curlInFlight, curlLast);
	const auto inf = nsyshid::g_infinitybase.GetStats();
	const auto& mirror = g_audioMirrorStats;

	cemuLog_log(LogType::Force, "HANG REPORT ({}): {} guest threads, {} runnable, {} waiting", reason ? reason : "requested",
				lines.size(), runnable, waiting);
	for (const auto& l : lines)
		cemuLog_log(LogType::Force, "{}", l);
	cemuLog_log(LogType::Force, "  GPU: {} | PM4 packets {}, last opcode 0x{:x} | frames presented {} | command buffers {} submitted, {} done",
				gpuWait ? gpuWait : "running", w.pm4Count.load(), w.lastPM4Opcode.load(), w.presentedFrames.load(),
				w.cbSubmitted.load(), w.cbRetired.load());
	cemuLog_log(LogType::Force, "  Network (nlibcurl): {} requests started, {} finished, {} waiting on a server, last result {}",
				curlStarted, curlFinished, curlInFlight, curlLast);
	cemuLog_log(LogType::Force, "  Infinity Base: {} commands (last 0x{:02x}, {} unknown), {} reads, {} replies and {} figure events not yet read",
				inf.commands, inf.lastCommand, inf.unknownCommands, inf.reads, inf.queuedReplies, inf.queuedFigureEvents);
	uint32 h264Sessions = 0, h264Frames = 0, h264W = 0, h264H = 0;
	H264_GetStats(h264Sessions, h264Frames, h264W, h264H);
	cemuLog_log(LogType::Force, "  Video (system H.264 decoder): {} sessions opened, {} frames decoded and handed to the title, last {}x{}",
				h264Sessions, h264Frames, h264W, h264H);
	cemuLog_log(LogType::Force, "  Audio: GamePad mix vs TV {} frames compared, {} copies; GamePad blocks played {}, copies skipped {}",
				mirror.framesCompared.load(), mirror.framesMirrored.load(), mirror.padBlocksPlayed.load(), mirror.padBlocksSkipped.load());
}
