#include "../PPCState.h"
#include "PPCInterpreterInternal.h"
#include "PPCInterpreterHelper.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

std::unordered_set<std::string> s_unsupportedHLECalls;

// Every call into a system function Cemu does not implement returns 0 without doing anything. A title that waits for
// such a function to report success can spin forever with no trace in the log, so each one is logged on first use
// and counted; the hang report (IOSHangReport.cpp) lists the counts.
namespace
{
	struct UnsupportedCallEntry
	{
		std::string name;
		uint64 count = 0;
	};
	std::mutex s_unsupportedCountMutex;
	std::unordered_map<uint32, UnsupportedCallEntry> s_unsupportedCounts;
}

// returns true only on the first call through this stub
bool PPCInterpreter_noteUnsupportedHLECall(uint32 stubAddress)
{
	std::lock_guard _l(s_unsupportedCountMutex);
	auto it = s_unsupportedCounts.find(stubAddress);
	if (it != s_unsupportedCounts.end())
	{
		++it->second.count;
		return false;
	}
	const char* libFuncName = (const char*)memory_getPointerFromVirtualOffset(stubAddress + 8);
	UnsupportedCallEntry entry;
	entry.name = libFuncName ? std::string(libFuncName, strnlen(libFuncName, 260)) : std::string("?");
	entry.count = 1;
	if (s_unsupportedCounts.size() < 128)
		cemuLog_log(LogType::Force, "Unsupported system call: {} (not implemented; returns 0)", entry.name);
	s_unsupportedCounts.emplace(stubAddress, std::move(entry));
	return true;
}

std::vector<std::pair<std::string, uint64>> PPCInterpreter_getUnsupportedHLECalls()
{
	std::lock_guard _l(s_unsupportedCountMutex);
	std::vector<std::pair<std::string, uint64>> result;
	result.reserve(s_unsupportedCounts.size());
	for (const auto& [addr, entry] : s_unsupportedCounts)
		result.emplace_back(entry.name, entry.count);
	std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
	return result;
}

std::mutex s_hleLogMutex; // guards s_unsupportedHLECalls

void PPCInterpreter_handleUnsupportedHLECall(PPCInterpreter_t* hCPU)
{
	// repeat calls through a known stub only bump its counter; the name formatting and the set lookup run once per stub
	if (PPCInterpreter_noteUnsupportedHLECall(hCPU->instructionPointer))
	{
		const char* libFuncName = (char*)memory_getPointerFromVirtualOffset(hCPU->instructionPointer + 8);
		std::string tempString = fmt::format("Unsupported lib call: {}", libFuncName);
		std::lock_guard _l(s_hleLogMutex);
		if (s_unsupportedHLECalls.find(tempString) == s_unsupportedHLECalls.end())
		{
			cemuLog_log(LogType::UnsupportedAPI, "{}", tempString);
			s_unsupportedHLECalls.emplace(tempString);
		}
	}
	hCPU->gpr[3] = 0;
	PPCInterpreter_nextInstruction(hCPU);
}

static constexpr size_t HLE_TABLE_CAPACITY = 0x4000;
HLECALL s_ppcHleTable[HLE_TABLE_CAPACITY]{};
sint32 s_ppcHleTableWriteIndex = 0;
std::mutex s_ppcHleTableMutex;

HLEIDX PPCInterpreter_registerHLECall(HLECALL hleCall, std::string hleName)
{
	std::unique_lock _l(s_ppcHleTableMutex);
	if (s_ppcHleTableWriteIndex >= HLE_TABLE_CAPACITY)
	{
		cemuLog_log(LogType::Force, "HLE table is full");
		cemu_assert(false);
	}
	for (sint32 i = 0; i < s_ppcHleTableWriteIndex; i++)
	{
		if (s_ppcHleTable[i] == hleCall)
		{
			return i;
		}
	}
	cemu_assert(s_ppcHleTableWriteIndex < HLE_TABLE_CAPACITY);
	s_ppcHleTable[s_ppcHleTableWriteIndex] = hleCall;
	HLEIDX funcIndex = s_ppcHleTableWriteIndex;
	s_ppcHleTableWriteIndex++;
	return funcIndex;
}

HLECALL PPCInterpreter_getHLECall(HLEIDX funcIndex)
{
	if (funcIndex < 0 || funcIndex >= HLE_TABLE_CAPACITY)
		return nullptr;
	return s_ppcHleTable[funcIndex];
}

void PPCInterpreter_virtualHLE(PPCInterpreter_t* hCPU, unsigned int opcode)
{
	uint32 hleFuncId = opcode & 0xFFFF;
	if (hleFuncId == 0xFFD0) [[unlikely]]
	{
		PPCInterpreter_handleUnsupportedHLECall(hCPU);
	}
	else
	{
		// os lib function
		auto hleCall = PPCInterpreter_getHLECall(hleFuncId);
		cemu_assert(hleCall);
		hleCall(hCPU);
	}
}
