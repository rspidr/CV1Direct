// Finds which Oculus runtime call makes the Touch controllers buzz while SteamVR owns the panel.
// Four groups, both hands: group N is N short pulses, so the wearer can say which groups were felt.
//   1: invisible session, ovr_SetControllerVibration   (what the driver does today)
//   2: invisible session, ovr_SubmitControllerVibration (buffered)
//   3: normal session,    ovr_SetControllerVibration
//   4: normal session,    ovr_SubmitControllerVibration
// The runtime takes over stdout, so results go to hap_log.txt next to the exe.
#include <cstdio>
#include <cstdint>
#include <windows.h>
#pragma comment( lib, "advapi32.lib" )

struct alignas( 8 ) InitParams { uint32_t Flags, RequestedMinorVersion; void *LogCallback; uintptr_t UserData; uint32_t ConnectionTimeoutMS; };
struct HapticsBuffer { const void *Samples; int SamplesCount; int SubmitMode; };
struct SessionStatus { char IsVisible, HmdPresent, HmdMounted, DisplayLost, ShouldQuit, ShouldRecenter, HasInputFocus, OverlayPresent, DepthRequested, pad[ 16 ]; };

int main()
{
	FILE *log = nullptr;
	fopen_s( &log, "hap_log.txt", "w" );
	if ( !log ) return 1;

	wchar_t base[ 400 ] = L"C:\\Program Files\\Oculus";
	DWORD size = sizeof( base ) - 200 * sizeof( wchar_t );
	RegGetValueW( HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Oculus VR, LLC\\Oculus", L"Base", RRF_RT_REG_SZ, nullptr, base, &size );
	wcscat_s( base, L"\\Support\\oculus-runtime\\LibOVRRT64_1.dll" );
	HMODULE dll = LoadLibraryW( base );
	if ( !dll ) { fprintf( log, "runtime dll not found\n" ); return 1; }

	auto initialize = (int( * )( const InitParams * ))GetProcAddress( dll, "ovr_Initialize" );
	auto shutdown = (void( * )())GetProcAddress( dll, "ovr_Shutdown" );
	auto create = (int( * )( void **, void * ))GetProcAddress( dll, "ovr_Create" );
	auto destroy = (void( * )( void * ))GetProcAddress( dll, "ovr_Destroy" );
	auto status = (int( * )( void *, SessionStatus * ))GetProcAddress( dll, "ovr_GetSessionStatus" );
	auto setVib = (int( * )( void *, int, float, float ))GetProcAddress( dll, "ovr_SetControllerVibration" );
	auto submitVib = (int( * )( void *, int, const HapticsBuffer * ))GetProcAddress( dll, "ovr_SubmitControllerVibration" );
	fprintf( log, "exports: set %d submit %d status %d\n", setVib != nullptr, submitVib != nullptr, status != nullptr );
	if ( !initialize || !shutdown || !create || !destroy || !setVib ) return 1;

	static unsigned char full[ 160 ]; // 0.5 s at 320 samples per second
	for ( auto &s : full ) s = 255;

	for ( int group = 1; group <= 4; group++ )
	{
		const bool invisible = group <= 2, buffered = group % 2 == 0;
		InitParams params{};
		params.Flags = 0x04 | ( invisible ? 0x10 : 0 );
		params.RequestedMinorVersion = 55;
		void *session = nullptr;
		char luid[ 8 ] = {};
		const int init = initialize( &params );
		const int made = init < 0 ? -1 : create( &session, luid );
		fprintf( log, "group %d (%s session, %s): init %d create %d\n", group, invisible ? "invisible" : "normal", buffered ? "buffered" : "simple", init, made );
		if ( made >= 0 )
		{
			Sleep( 500 ); // let the runtime settle focus
			SessionStatus st{};
			if ( status ) status( session, &st );
			fprintf( log, "  visible %d mounted %d input focus %d\n", st.IsVisible, st.HmdMounted, st.HasInputFocus );
			for ( int pulse = 0; pulse < group; pulse++ )
			{
				for ( int hand = 1; hand <= 2; hand++ )
				{
					int r;
					if ( buffered ) { HapticsBuffer b{ full, 160, 0 }; r = submitVib ? submitVib( session, hand, &b ) : -1; }
					else r = setVib( session, hand, 0.5f, 1.0f );
					if ( pulse == 0 ) fprintf( log, "  hand %d result %d\n", hand, r );
				}
				Sleep( 500 );
				if ( !buffered ) { setVib( session, 1, 0.f, 0.f ); setVib( session, 2, 0.f, 0.f ); }
				Sleep( 350 );
			}
			destroy( session );
		}
		if ( init >= 0 ) shutdown();
		fflush( log );
		Sleep( 2500 );
	}
	fclose( log );
	return 0;
}
