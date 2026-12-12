// Floor and centre correction shared by the headset and both controllers.
// Every pose the driver reports is turned about the vertical axis and shifted so that a chosen spot
// (centre, on the floor) becomes the origin and a chosen direction becomes "forward".
// Stored in SteamVR's settings (driver_cv1-bindings: world_yaw, world_x, world_y, world_z) so it survives restarts.
#pragma once

#include <atomic>
#ifndef NOMINMAX
#define NOMINMAX // keep windows.h from turning std::min / std::max into macros
#endif
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include "openvr_driver.h"
#include "ovr_min.h"
#include "driverlog.h"

namespace world
{
struct State { double yaw = 0, c[ 3 ] = { 0, 0, 0 }; };
inline std::mutex g_lock;
inline State g_state;
// Metres added to the wearer's height, 0 = real height. Starts from driver_cv1-bindings.height_add and is
// then replaced live by driver\cv1-bindings\height.txt (see PollHeight), so the menu can change it while SteamVR runs.
inline std::atomic< double > g_tall{ 0 };
// driver_cv1-bindings.oculus_predict_ms in seconds: how far ahead the Oculus runtime predicts head and hand poses.
inline std::atomic< double > g_predict_s{ 0 };

// Sleeps about 1 ms. std::this_thread::sleep_for( 1 ms ) measured 2 ms here (505 loops a second) even with a
// 1 ms timer period; a high-resolution waitable timer (Windows 10 1803+) really waits 1 ms.
inline void SleepOneMs()
{
	thread_local HANDLE timer = CreateWaitableTimerExW( nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS );
	if ( !timer ) { Sleep( 1 ); return; }
	LARGE_INTEGER due; due.QuadPart = -10000; // 1 ms, relative, in 100 ns units
	SetWaitableTimer( timer, &due, 0, nullptr, nullptr, FALSE );
	WaitForSingleObject( timer, 5 );
}
// Height of SteamVR's floor in the driver's corrected space, from SteamVR's room setup (see Load).
inline double g_room_floor = 0;

// Settings written by SteamVR's panel can arrive as a number or as text ("0.5"); accept both.
// Returns `fallback` when the setting is missing.
inline double Number( const char *key, double fallback )
{
	vr::EVRSettingsError err = vr::VRSettingsError_None;
	const float f = vr::VRSettings()->GetFloat( "driver_cv1-bindings", key, &err );
	if ( err == vr::VRSettingsError_None ) return f;
	err = vr::VRSettingsError_None;
	const int n = vr::VRSettings()->GetInt32( "driver_cv1-bindings", key, &err );
	if ( err == vr::VRSettingsError_None ) return n;
	char text[ 64 ] = "";
	err = vr::VRSettingsError_None;
	vr::VRSettings()->GetString( "driver_cv1-bindings", key, text, sizeof( text ), &err );
	if ( err == vr::VRSettingsError_None && text[ 0 ] ) return atof( text );
	return fallback;
}

inline bool ReadLiveFile( const char *name, double &v );   // defined below

inline void Load()
{
	State s;
	s.yaw = Number( "world_yaw", 0 );
	s.c[ 0 ] = Number( "world_x", 0 ); s.c[ 1 ] = Number( "world_y", 0 ); s.c[ 2 ] = Number( "world_z", 0 );
	g_tall = std::fmin( 1.0, std::fmax( -0.5, Number( "height_add", 0 ) ) );
	// SteamVR's own room setup moves the floor again (0.59 m on this setup); scaling about any other height
	// lifts a hand on the real floor off the game's floor.
	// shortcut: text search of chaperone_info.vrchap, first play area only and read once at start; restart SteamVR after a new room setup.
	g_room_floor = 0;
	std::ifstream file( vr::VRProperties()->GetStringProperty( vr::VRDriverHandle(), vr::Prop_UserConfigPath_String ) + "/../chaperone_info.vrchap" /* the property is the driver's own folder inside SteamVR's config folder */ );
	std::stringstream text; text << file.rdbuf();
	const std::string chap = text.str();
	size_t at = chap.find( "\"standing\"" );
	if ( at != std::string::npos ) at = chap.find( "\"translation\"", at );
	if ( at != std::string::npos ) at = chap.find( '[', at );
	double tx = 0, ty = 0;
	if ( at != std::string::npos && sscanf( chap.c_str() + at, "[ %lf , %lf", &tx, &ty ) == 2 ) g_room_floor = -ty;
	double saved = 0;   // set by "Calibrate floor" in the menu
	if ( ReadLiveFile( "floor.txt", saved ) ) g_room_floor = saved;
	DriverLog( "height raised by %.2f m above SteamVR's floor, %.3f m above the driver's", g_tall.load(), g_room_floor );
	std::lock_guard< std::mutex > hold( g_lock );
	g_state = s;
}

// Taller (or shorter) wearer: the head and the hands are always lifted by the same amount, so the arms keep
// their length at every height. The amount follows the head: full while standing (head 1.5 m or more above
// the floor), fading to nothing at 0.95 m, so bending down to the real floor also reaches the game's floor.
// Call after the pose's position and velocity are filled in; `head` is true for the headset.
inline std::atomic< double > g_lift{ 0 }, g_lift_rate{ 0 };

// Full path of driver\cv1-bindings\<name>, the folder the menu's live files sit in.
inline std::string LivePath( const char *name )
{
	HMODULE self = nullptr;
	GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&LivePath, &self );
	char path[ MAX_PATH ] = "";
	GetModuleFileNameA( self, path, MAX_PATH );
	const std::string dll = path;
	return dll.substr( 0, dll.find_last_of( "\\/" ) ) + "/../../" + name;
}

// Reads the first number of driver\cv1-bindings\<name>, a live file the menu writes while SteamVR runs.
// False when the file is missing or holds no number.
inline bool ReadLiveFile( const char *name, double &v )
{
	FILE *f = fopen( LivePath( name ).c_str(), "r" );
	if ( !f ) return false;
	const bool ok = fscanf( f, "%lf", &v ) == 1;
	fclose( f );
	return ok;
}

// Hidden-area share from driver\cv1-bindings\skip.txt (menu slider), -1 = none yet (use the settings).
inline std::atomic< double > g_skip{ -1 };

inline std::atomic< double > g_head_y{ 2.0 };   // last head height, driver space

// "Calibrate floor" (menu, owner only): calibrate.txt asks for the next still right-hand pose to be the floor.
// The controller lies flat on the floor, its centre about 7 cm up. The result is saved to floor.txt.
inline void Calibrate( const vr::DriverPose_t &pose )
{
	static const std::string flag = LivePath( "calibrate.txt" ), saved = LivePath( "floor.txt" );
	if ( !std::ifstream( flag ).good() ) return;
	const double speed = std::sqrt( pose.vecVelocity[ 0 ] * pose.vecVelocity[ 0 ] + pose.vecVelocity[ 1 ] * pose.vecVelocity[ 1 ] + pose.vecVelocity[ 2 ] * pose.vecVelocity[ 2 ] );
	// Wait until it has lain still for 2 s at least 0.9 m below the head: a still hand must not count.
	static ULONGLONG still_since = 0;
	if ( speed > 0.05 || pose.vecPosition[ 1 ] > g_head_y - 0.9 ) { still_since = 0; return; }
	if ( !still_since ) still_since = GetTickCount64();
	if ( GetTickCount64() - still_since < 2000 ) return;
	still_since = 0;
	std::lock_guard< std::mutex > hold( g_lock );
	g_room_floor = pose.vecPosition[ 1 ] - 0.07 - g_state.c[ 1 ];
	if ( FILE *f = fopen( saved.c_str(), "w" ) ) { fprintf( f, "%.4f\n", g_room_floor ); fclose( f ); }
	remove( flag.c_str() );
	DriverLog( "floor calibrated: controller at %.3f m, floor set to %.3f m (saved)", pose.vecPosition[ 1 ], pose.vecPosition[ 1 ] - 0.07 );
}

// Re-reads driver\cv1-bindings\height.txt (first number = metres) twice a second. Missing file = keep the last value.
inline void PollHeight()
{
	static ULONGLONG last = 0;
	const ULONGLONG now = GetTickCount64();
	if ( now - last < 500 ) return;
	last = now;
	double v = 0;
	if ( !ReadLiveFile( "height.txt", v ) ) return;
	v = std::fmin( 1.0, std::fmax( -0.5, v ) );
	if ( v != g_tall ) { g_tall = v; DriverLog( "height changed live to %.3f m above your real height", v ); }
}

inline void Tall( vr::DriverPose_t &pose, bool head )
{
	if ( head ) g_head_y = pose.vecPosition[ 1 ];
	if ( head ) PollHeight();
	if ( g_tall == 0 ) { g_lift = 0; g_lift_rate = 0; return; }
	double floor;
	{ std::lock_guard< std::mutex > hold( g_lock ); floor = g_state.c[ 1 ] + g_room_floor; }
	if ( head )
	{
		// Full lift with the head 1.6 m or more above the floor, none at 0.3 m, changing at a steady rate between.
		// The wide range keeps the extra up-and-down movement small (lift / 1.3 m per metre of squat).
		const double kLow = 0.3, kHigh = 1.6;
		const double r = std::fmin( 1.0, std::fmax( 0.0, ( pose.vecPosition[ 1 ] - floor - kLow ) / ( kHigh - kLow ) ) );
		g_lift = g_tall * r;
		g_lift_rate = ( r > 0 && r < 1 ) ? pose.vecVelocity[ 1 ] * g_tall / ( kHigh - kLow ) : 0; // slope of the lift
		static ULONGLONG lastLog = 0;
		if ( GetTickCount64() - lastLog > 2000 )
		{
			lastLog = GetTickCount64();
			DriverLog( "head %.3f m, floor %.3f m, above floor %.3f m, lift %.3f m", pose.vecPosition[ 1 ], floor, pose.vecPosition[ 1 ] - floor, g_lift.load() );
		}
	}
	// Hands have no lift in the bottom 12 cm (a controller resting on the floor has its centre 5-10 cm up) and
	// regain it over the next 40 cm. A plain 0-30 cm fade left a hand on the floor still lifted a few cm, enough
	// to miss the floor above about 6'5" (2026-12-09).
	const double k = head ? 1.0 : std::fmin( 1.0, std::fmax( 0.0, ( pose.vecPosition[ 1 ] - floor - 0.12 ) / 0.4 ) );
	pose.vecPosition[ 1 ] += g_lift * k;
	pose.vecVelocity[ 1 ] += g_lift_rate * k;
}

inline void Store( const State &s )
{
	{ std::lock_guard< std::mutex > hold( g_lock ); g_state = s; }
	vr::VRSettings()->SetFloat( "driver_cv1-bindings", "world_yaw", (float)s.yaw );
	vr::VRSettings()->SetFloat( "driver_cv1-bindings", "world_x", (float)s.c[ 0 ] );
	vr::VRSettings()->SetFloat( "driver_cv1-bindings", "world_y", (float)s.c[ 1 ] );
	vr::VRSettings()->SetFloat( "driver_cv1-bindings", "world_z", (float)s.c[ 2 ] );
}

// Writes the correction into a pose's world-from-driver transform.
inline void Apply( vr::DriverPose_t &pose )
{
	State s;
	{ std::lock_guard< std::mutex > hold( g_lock ); s = g_state; }
	const double co = std::cos( s.yaw ), si = std::sin( s.yaw );
	pose.qWorldFromDriverRotation = { std::cos( s.yaw / 2 ), 0, std::sin( s.yaw / 2 ), 0 };
	// world = R * ( p - c ), so the translation is -R * c (R = turn about +Y by yaw).
	pose.vecWorldFromDriverTranslation[ 0 ] = -( s.c[ 0 ] * co + s.c[ 2 ] * si );
	pose.vecWorldFromDriverTranslation[ 1 ] = -s.c[ 1 ];
	pose.vecWorldFromDriverTranslation[ 2 ] = -( -s.c[ 0 ] * si + s.c[ 2 ] * co );
}

// Makes where the wearer stands and looks right now the centre and forward direction.
// Floor: if a controller lies at least 0.5 m below the head (put one on the floor), its height
// becomes floor level; otherwise the floor height is left as it was.
inline void Recenter( ovrmin::OvrMin &ovr )
{
	const ovrmin::TrackingState t = ovr.Tracking( 0.0 );
	if ( !( t.StatusFlags & ovrmin::Status_PositionTracked ) ) { DriverLog( "recentre skipped, headset not tracked" ); return; }
	const ovrmin::Posef &h = t.HeadPose.ThePose;
	const ovrmin::Quatf &q = h.Orientation;
	// Where the head's forward (-Z) axis points, flattened to the floor plane.
	const double fx = -2.0 * ( q.x * q.z + q.w * q.y ), fz = -( 1.0 - 2.0 * ( q.x * q.x + q.y * q.y ) );
	State s;
	{ std::lock_guard< std::mutex > hold( g_lock ); s = g_state; }
	if ( fx * fx + fz * fz > 0.01 ) s.yaw = -std::atan2( -fx, -fz ); // skip when looking straight up or down
	s.c[ 0 ] = h.Position.x; s.c[ 2 ] = h.Position.z;
	bool floor_set = false;
	for ( int hand = 0; hand < 2; hand++ )
	{
		const double y = t.HandPoses[ hand ].ThePose.Position.y;
		// Any controller the runtime knows about counts, also one it currently only guesses the position of:
		// lying on the floor it is often half hidden from the sensors.
		if ( t.HandStatusFlags[ hand ] != 0 && y < h.Position.y - 0.5 )
		{
			// shortcut: 4 cm is the estimated height of a Touch controller's tracked point when it lies on the floor.
			const double floor = y - 0.04;
			if ( !floor_set || floor < s.c[ 1 ] ) s.c[ 1 ] = floor;
			floor_set = true;
		}
	}
	Store( s );
	DriverLog( "recentred: turn %.1f deg, centre %.2f %.2f m, floor %.3f m (%s)", s.yaw * 57.2958, s.c[ 0 ], s.c[ 2 ], s.c[ 1 ], floor_set ? "from the controller on the floor" : "unchanged" );
}

// Floor only, no questions asked: the lower of the two controllers is on the floor right now.
inline void SetFloor( ovrmin::OvrMin &ovr )
{
	const ovrmin::TrackingState t = ovr.Tracking( 0.0 );
	State s;
	{ std::lock_guard< std::mutex > hold( g_lock ); s = g_state; }
	bool found = false;
	double lowest = 0;
	for ( int hand = 0; hand < 2; hand++ )
	{
		const double y = t.HandPoses[ hand ].ThePose.Position.y;
		if ( t.HandStatusFlags[ hand ] != 0 && ( !found || y < lowest ) ) { lowest = y; found = true; }
	}
	if ( !found ) { DriverLog( "floor not set, no controller awake" ); return; }
	s.c[ 1 ] = lowest - 0.04;
	Store( s );
	DriverLog( "floor set to %.3f m from the lower controller (head is %.2f m above it)", s.c[ 1 ], t.HeadPose.ThePose.Position.y - s.c[ 1 ] );
}

inline void Reset()
{
	Store( State{} );
	DriverLog( "floor and centre correction cleared" );
}
} // namespace world
