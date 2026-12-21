//========= Custom Source Filmmaker ============//
//
// Purpose: How much memory the program uses, for the status bar. On its own because
//          windows.h doesn't get along with the rest of the client.
//
//==============================================//
#ifdef _WIN32
#define PSAPI_VERSION 2		// part of kernel32, no extra library
#include <windows.h>
#include <psapi.h>
#endif

float SFM_MemoryUsedMB()
{
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS counters;
	if ( GetProcessMemoryInfo( GetCurrentProcess(), &counters, sizeof( counters ) ) )
		return counters.WorkingSetSize / 1048576.0f;
#endif
	return 0.0f;
}
