#include "util/SystemInfo/SystemInfo.h"

#include <unistd.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <mach/mach.h>

#include <mach/processor_info.h>
#include <mach/mach_host.h>
#include <mach/kern_return.h>

// phys_footprint: what the system charges the process for (and what Activity Monitor and iOS's memory limit
// use). resident_size leaves out compressed memory and most GPU/IOSurface allocations, which on iOS can be the
// bulk of an emulator's memory, so the overlay's RAM line could show a fraction of the number that gets the app
// closed. resident_size remains the fallback for kernels that don't report the footprint.
uint64 QueryRamUsage()
{
	task_vm_info_data_t vmInfo{};
	mach_msg_type_number_t vmCount = TASK_VM_INFO_COUNT;
	if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vmInfo, &vmCount) == KERN_SUCCESS && vmCount >= TASK_VM_INFO_REV1_COUNT)
		return vmInfo.phys_footprint;
	mach_task_basic_info info;
	mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
	if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS)
		return info.resident_size;
	return 0;
}

// apple official documentation is non-existsent.
// based on https://github.com/giampaolo/psutil/blob/master/psutil/_psutil_osx.c#L623
void QueryCoreTimes(std::vector<ProcessorTime>& out)
{
	// initialize default
	for (auto i = 0; i < out.size(); ++i)
	{
		out[i] = {};
	}

	natural_t cpu_count;
	processor_info_array_t info_array;
	mach_msg_type_number_t info_count;
	kern_return_t error;

	mach_port_t host_port = mach_host_self();
	error = host_processor_info(host_port, PROCESSOR_CPU_LOAD_INFO, &cpu_count, &info_array, &info_count);
	mach_port_deallocate(mach_task_self(), host_port);

	if (error != KERN_SUCCESS)
		return;

	processor_cpu_load_info_data_t* cpuLoad = (processor_cpu_load_info_data_t*) info_array;

    out.resize(cpu_count);

    for (natural_t i = 0; i < cpu_count; ++i)
    {
		uint64 system = cpuLoad[i].cpu_ticks[CPU_STATE_SYSTEM];
		uint64 user = cpuLoad[i].cpu_ticks[CPU_STATE_USER] + cpuLoad[i].cpu_ticks[CPU_STATE_NICE];
		uint64 idle = cpuLoad[i].cpu_ticks[CPU_STATE_IDLE];

		out[i].idle = idle;
		out[i].kernel = system;
		out[i].user = user;
	}

	int ret = vm_deallocate(mach_task_self(), (vm_address_t) info_array,
						info_count * sizeof(int));
	if (ret != KERN_SUCCESS)
		cemuLog_log(LogType::Force, "vm_deallocate() failed");
}
