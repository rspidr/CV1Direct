// cv1-touch-controllers: add-on SteamVR driver that makes the wearer taller with any headset (made for the Valve Index).
// It owns no devices. It replaces SteamVR's "pose updated" entry point, so every pose from every driver
// passes through here first, and lifts the head and the hands by the same amount (arms keep their length).
// The lift follows the head: full while standing, fading to nothing as the head goes down, so bending
// down to the real floor still reaches the game's floor. The amount comes from height.txt (see RunFrame).
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include "openvr_driver.h"

namespace
{
typedef void ( *PoseFn )( void *self, uint32_t device, const vr::DriverPose_t &pose, uint32_t size );
PoseFn g_original = nullptr;
void **g_slot = nullptr;
std::atomic< double > g_add{ 0 };
std::string g_file;
std::atomic< double > g_floor{ 0 }, g_lift{ 0 }, g_rate{ 0 };
std::atomic< int > g_class[ vr::k_unMaxTrackedDeviceCount ];

void Log( const char *format, ... )
{
	char text[ 512 ];
	va_list args;
	va_start( args, format );
	vsnprintf( text, sizeof( text ), format, args );
	va_end( args );
	vr::VRDriverLog()->Log( text );
}

// v turned by q, or by q's inverse.
void Rotate( const vr::HmdQuaternion_t &q, const double v[ 3 ], double out[ 3 ], bool inverse )
{
	const double s = inverse ? -1.0 : 1.0, ux = s * q.x, uy = s * q.y, uz = s * q.z;
	const double tx = 2.0 * ( uy * v[ 2 ] - uz * v[ 1 ] ), ty = 2.0 * ( uz * v[ 0 ] - ux * v[ 2 ] ), tz = 2.0 * ( ux * v[ 1 ] - uy * v[ 0 ] );
	out[ 0 ] = v[ 0 ] + q.w * tx + ( uy * tz - uz * ty );
	out[ 1 ] = v[ 1 ] + q.w * ty + ( uz * tx - ux * tz );
	out[ 2 ] = v[ 2 ] + q.w * tz + ( ux * ty - uy * tx );
}

// Height of SteamVR's floor in the tracking system's own space, from the room setup of the play area in use.
// shortcut: text search of chaperone_info.vrchap, no JSON parser; the sign matches what was seen on a Rift CV1
// and is not yet confirmed on lighthouse tracking.
void LoadFloor()
{
	const uint64_t universe = vr::VRProperties()->GetUint64Property( vr::VRProperties()->TrackedDeviceToPropertyContainer( 0 ), vr::Prop_CurrentUniverseId_Uint64 );
	// The property is this driver's own folder inside SteamVR's config folder.
	std::ifstream file( vr::VRProperties()->GetStringProperty( vr::VRDriverHandle(), vr::Prop_UserConfigPath_String ) + "/../chaperone_info.vrchap" );
	std::stringstream buffer;
	buffer << file.rdbuf();
	const std::string text = buffer.str();
	size_t standing = text.find( "\"standing\"" );
	for ( size_t at = text.find( "\"universeID\"" ); at != std::string::npos; at = text.find( "\"universeID\"", at + 1 ) )
	{
		const size_t quote = text.find( '"', text.find( ':', at ) );
		if ( quote != std::string::npos && strtoull( text.c_str() + quote + 1, nullptr, 10 ) == universe )
		{
			// Inside one play area's block "standing" comes before "universeID".
			const size_t mine = text.rfind( "\"standing\"", at );
			if ( mine != std::string::npos ) standing = mine;
			break;
		}
	}
	if ( standing != std::string::npos ) standing = text.find( "\"translation\"", standing );
	if ( standing != std::string::npos ) standing = text.find( '[', standing );
	double x = 0, y = 0;
	if ( standing != std::string::npos && sscanf( text.c_str() + standing, "[ %lf , %lf", &x, &y ) == 2 ) g_floor = -y;
}

void Hooked( void *self, uint32_t device, const vr::DriverPose_t &in, uint32_t size )
{
	if ( device >= vr::k_unMaxTrackedDeviceCount || size != sizeof( vr::DriverPose_t ) ) { g_original( self, device, in, size ); return; }
	vr::DriverPose_t pose = in;
	if ( device == vr::k_unTrackedDeviceIndex_Hmd )
	{
		if ( pose.poseIsValid )
		{
			static std::atomic< unsigned > count{ 0 };
			const unsigned n = count++;
			if ( n % 5000 == 0 ) LoadFloor();
			double p[ 3 ], v[ 3 ];
			Rotate( pose.qWorldFromDriverRotation, pose.vecPosition, p, false );
			Rotate( pose.qWorldFromDriverRotation, pose.vecVelocity, v, false );
			const double height = p[ 1 ] + pose.vecWorldFromDriverTranslation[ 1 ] - g_floor;
			// Full lift with the head 1.5 m or more above the floor, none at 0.95 m.
			const double t = std::fmin( 1.0, std::fmax( 0.0, ( height - 0.95 ) / 0.55 ) );
			g_lift = g_add * t * t * ( 3 - 2 * t );
			g_rate = v[ 1 ] * g_add * 6 * t * ( 1 - t ) / 0.55; // slope of the fade
			if ( n % 5000 == 0 ) Log( "cv1-touch-controllers: head %.2f m above the floor (floor at %.3f m), lift %.3f m\n", height, g_floor.load(), g_lift.load() );
		}
	}
	else
	{
		int kind = g_class[ device ];
		if ( kind == vr::TrackedDeviceClass_Invalid )
			g_class[ device ] = kind = vr::VRProperties()->GetInt32Property( vr::VRProperties()->TrackedDeviceToPropertyContainer( device ), vr::Prop_DeviceClass_Int32 );
		// Base stations and sensors stay where they are.
		if ( kind == vr::TrackedDeviceClass_TrackingReference ) { g_original( self, device, in, size ); return; }
	}
	if ( g_add != 0 )
	{
		pose.vecWorldFromDriverTranslation[ 1 ] += g_lift;
		const double up[ 3 ] = { 0, g_rate, 0 };
		double turned[ 3 ];
		Rotate( pose.qWorldFromDriverRotation, up, turned, true );
		for ( int i = 0; i < 3; i++ ) pose.vecVelocity[ i ] += turned[ i ];
	}
	g_original( self, device, pose, size );
}

class Provider : public vr::IServerTrackedDeviceProvider
{
public:
	vr::EVRInitError Init( vr::IVRDriverContext *context ) override
	{
		VR_INIT_SERVER_DRIVER_CONTEXT( context );
		// height.txt sits two folders above this DLL (driver\cv1-touch-controllers\bin\win64).
		char path[ MAX_PATH ] = "";
		HMODULE self = nullptr;
		GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Hooked, &self );
		GetModuleFileNameA( self, path, MAX_PATH );
		g_file = path;
		g_file = g_file.substr( 0, g_file.find_last_of( "\\/" ) ) + "/../../height.txt";
		ReadHeight();

		// Every driver's host object shares one table of entry points; slot 1 is TrackedDevicePoseUpdated
		// (IVRServerDriverHost_006). Swapping that slot routes all drivers' poses through Hooked.
		void **table = *(void ***)vr::VRServerDriverHost();
		DWORD old = 0;
		if ( !VirtualProtect( &table[ 1 ], sizeof( void * ), PAGE_READWRITE, &old ) ) { Log( "cv1-touch-controllers: could not hook poses (error %lu), doing nothing\n", GetLastError() ); return vr::VRInitError_None; }
		g_original = (PoseFn)table[ 1 ];
		table[ 1 ] = (void *)&Hooked;
		VirtualProtect( &table[ 1 ], sizeof( void * ), old, &old );
		g_slot = &table[ 1 ];
		Log( "cv1-touch-controllers: poses hooked, height raised by %.2f m\n", g_add.load() );
		return vr::VRInitError_None;
	}
	void Cleanup() override
	{
		DWORD old = 0;
		if ( g_slot && VirtualProtect( g_slot, sizeof( void * ), PAGE_READWRITE, &old ) )
		{
			*g_slot = (void *)g_original;
			VirtualProtect( g_slot, sizeof( void * ), old, &old );
		}
		g_slot = nullptr;
		VR_CLEANUP_SERVER_DRIVER_CONTEXT();
	}
	const char *const *GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
	// The height comes from height.txt next to the driver's manifest (first number, metres), written by
	// the menu (Addon.exe). It is read again twice a second, so a change needs no SteamVR restart.
	void RunFrame() override
	{
		static ULONGLONG last = 0;
		const ULONGLONG now = GetTickCount64();
		if ( now - last < 500 ) return;
		last = now;
		ReadHeight();
		// nomask.txt next to height.txt (test for the Index): clear the headset's hidden-area mask so the panel
		// corners are drawn too. Sent at 10 s and 30 s, after the headset's own driver has set its mask.
		static int sent = 0;
		static const ULONGLONG start = now;
		if ( sent < 2 && now - start > ( sent ? 30000u : 10000u ) )
		{
			sent++;
			const std::string flag = g_file.substr( 0, g_file.size() - strlen( "height.txt" ) ) + "nomask.txt";
			if ( FILE *f = fopen( flag.c_str(), "r" ) )
			{
				fclose( f );
				for ( vr::EVREye eye : { vr::Eye_Left, vr::Eye_Right } )
				{
					vr::VRHiddenArea()->SetHiddenArea( eye, vr::k_eHiddenAreaMesh_Standard, nullptr, 0 );
					vr::VRHiddenArea()->SetHiddenArea( eye, vr::k_eHiddenAreaMesh_LineLoop, nullptr, 0 );
				}
				Log( "cv1-touch-controllers: hidden-area mask cleared (nomask.txt)\n" );
			}
		}
	}
	static void ReadHeight()
	{
		double add = 0;
		if ( FILE *file = fopen( g_file.c_str(), "r" ) )
		{
			if ( fscanf( file, "%lf", &add ) != 1 ) add = 0;
			fclose( file );
		}
		add = std::fmin( 1.0, std::fmax( -0.5, add ) );
		if ( add != g_add ) { g_add = add; Log( "cv1-touch-controllers: height raised by %.3f m\n", add ); }
	}
	bool ShouldBlockStandbyMode() override { return false; }
	void EnterStandby() override {}
	void LeaveStandby() override {}
};

Provider g_provider;
} // namespace

extern "C" __declspec( dllexport ) void *HmdDriverFactory( const char *name, int *code )
{
	if ( 0 == strcmp( vr::IServerTrackedDeviceProvider_Version, name ) ) return &g_provider;
	if ( code ) *code = vr::VRInitError_Init_InterfaceNotFound;
	return nullptr;
}
