// Haptics follow-up: does a buzz still work on an old session, and on a second session in the same process?
//   1 pulse : new invisible session, right away
//   2 pulses: same session, 12 s later
//   3 pulses: second invisible session (first one destroyed, runtime shut down and re-initialised)
// Results go to hap2_log.txt.
#include <cstdio>
#include <cstdint>
#include <windows.h>
#pragma comment( lib, "advapi32.lib" )

struct alignas( 8 ) InitParams { uint32_t Flags, RequestedMinorVersion; void *LogCallback; uintptr_t UserData; uint32_t ConnectionTimeoutMS; };

int main()
{
	FILE *log = nullptr;
	fopen_s( &log, "hap2_log.txt", "w" );
	if ( !log ) return 1;
	wchar_t base[ 400 ] = L"C:\\Program Files\\Oculus";
	DWORD size = sizeof( base ) - 200 * sizeof( wchar_t );
	RegGetValueW( HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Oculus VR, LLC\\Oculus", L"Base", RRF_RT_REG_SZ, nullptr, base, &size );
	wcscat_s( base, L"\\Support\\oculus-runtime\\LibOVRRT64_1.dll" );
	HMODULE dll = LoadLibraryW( base );
	if ( !dll ) return 1;
	auto initialize = (int( * )( const InitParams * ))GetProcAddress( dll, "ovr_Initialize" );
	auto shutdown = (void( * )())GetProcAddress( dll, "ovr_Shutdown" );
	auto create = (int( * )( void **, void * ))GetProcAddress( dll, "ovr_Create" );
	auto destroy = (void( * )( void * ))GetProcAddress( dll, "ovr_Destroy" );
	auto setVib = (int( * )( void *, int, float, float ))GetProcAddress( dll, "ovr_SetControllerVibration" );
	if ( !initialize || !shutdown || !create || !destroy || !setVib ) return 1;

	auto pulses = [ & ]( void *session, int count )
	{
		for ( int p = 0; p < count; p++ )
		{
			const int l = setVib( session, 1, 0.5f, 1.0f ), r = setVib( session, 2, 0.5f, 1.0f );
			if ( p == 0 ) fprintf( log, "%d pulse(s): result left %d right %d\n", count, l, r );
			Sleep( 500 );
			setVib( session, 1, 0.f, 0.f ); setVib( session, 2, 0.f, 0.f );
			Sleep( 350 );
		}
		fflush( log );
	};

	for ( int pass = 0; pass < 2; pass++ )
	{
		InitParams params{};
		params.Flags = 0x04 | 0x10;
		params.RequestedMinorVersion = 55;
		void *session = nullptr;
		char luid[ 8 ] = {};
		if ( initialize( &params ) < 0 || create( &session, luid ) < 0 ) { fprintf( log, "pass %d: no session\n", pass ); return 1; }
		Sleep( 500 );
		if ( pass == 0 ) { pulses( session, 1 ); Sleep( 12000 ); pulses( session, 2 ); }
		else pulses( session, 3 );
		destroy( session );
		shutdown();
		Sleep( 3000 );
	}
	fclose( log );
	return 0;
}
