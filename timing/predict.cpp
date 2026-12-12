// Measures how well SteamVR predicts the headset's rotation with the running driver.
// Wear the headset and keep turning your head (all directions) for ~20 seconds.
// For each sample it compares the pose SteamVR predicted 30 ms ahead with the pose it really
// reported 30 ms later, against doing no prediction at all. Prediction worse than none means the
// driver's velocities are wrong. Also reports pose update rate and the eye spacing in use.
#include <openvr.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <windows.h>
#pragma comment( lib, "winmm.lib" )

struct Q { double w, x, y, z; };
static Q FromVr( const vr::HmdMatrix34_t &mat )
{
	const auto &m = mat.m;
	Q r;
	r.w = std::sqrt( std::fmax( 0, 1 + m[ 0 ][ 0 ] + m[ 1 ][ 1 ] + m[ 2 ][ 2 ] ) ) / 2;
	r.x = std::copysign( std::sqrt( std::fmax( 0, 1 + m[ 0 ][ 0 ] - m[ 1 ][ 1 ] - m[ 2 ][ 2 ] ) ) / 2, m[ 2 ][ 1 ] - m[ 1 ][ 2 ] );
	r.y = std::copysign( std::sqrt( std::fmax( 0, 1 - m[ 0 ][ 0 ] + m[ 1 ][ 1 ] - m[ 2 ][ 2 ] ) ) / 2, m[ 0 ][ 2 ] - m[ 2 ][ 0 ] );
	r.z = std::copysign( std::sqrt( std::fmax( 0, 1 - m[ 0 ][ 0 ] - m[ 1 ][ 1 ] + m[ 2 ][ 2 ] ) ) / 2, m[ 1 ][ 0 ] - m[ 0 ][ 1 ] );
	return r;
}
// Rotation taking a to b, as a world-space rotation vector (radians).
static void Delta( const Q &a, const Q &b, double out[ 3 ] )
{
	// d = b * conj(a)
	Q d{ b.w * a.w + b.x * a.x + b.y * a.y + b.z * a.z,
		-b.w * a.x + b.x * a.w - b.y * a.z + b.z * a.y,
		-b.w * a.y + b.x * a.z + b.y * a.w - b.z * a.x,
		-b.w * a.z - b.x * a.y + b.y * a.x + b.z * a.w };
	if ( d.w < 0 ) { d.w = -d.w; d.x = -d.x; d.y = -d.y; d.z = -d.z; }
	const double s = std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z );
	const double k = s > 1e-12 ? 2 * std::atan2( s, d.w ) / s : 2;
	out[ 0 ] = d.x * k; out[ 1 ] = d.y * k; out[ 2 ] = d.z * k;
}
static double Len( const double v[ 3 ] ) { return std::sqrt( v[ 0 ] * v[ 0 ] + v[ 1 ] * v[ 1 ] + v[ 2 ] * v[ 2 ] ); }

struct Sample { double t; Q now, ahead; double w[ 3 ]; };

int main()
{
	// Self-check: a quarter turn about +Y must come out as a rotation vector of pi/2 along +Y.
	{
		double d[ 3 ]; Delta( { 1, 0, 0, 0 }, { std::sqrt( 0.5 ), 0, std::sqrt( 0.5 ), 0 }, d );
		if ( std::fabs( d[ 1 ] - 1.5707963 ) > 1e-6 || std::fabs( d[ 0 ] ) + std::fabs( d[ 2 ] ) > 1e-9 ) { printf( "maths self-check failed\n" ); return 2; }
	}
	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None ) { printf( "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) ); return 1; }
	char driver[ 64 ] = "";
	vr::VRSystem()->GetStringTrackedDeviceProperty( 0, vr::Prop_TrackingSystemName_String, driver, sizeof( driver ) );
	printf( "driver %s, eye spacing %.1f mm, display %.2f Hz\n", driver, 1000 * vr::VRSystem()->GetFloatTrackedDeviceProperty( 0, vr::Prop_UserIpdMeters_Float ),
		vr::VRSystem()->GetFloatTrackedDeviceProperty( 0, vr::Prop_DisplayFrequency_Float ) );
	fflush( stdout );

	// With cv1direct: try each way of handing over head spin (driver setting, re-read live) and compare.
	// cv1direct reports tracking system "oculus" like the stock driver; its serial tells them apart.
	char serial[ 64 ] = ""; vr::VRSystem()->GetStringTrackedDeviceProperty( 0, vr::Prop_SerialNumber_String, serial, sizeof( serial ) );
	const bool cycle = strncmp( serial, "CV1DIRECT", 9 ) == 0;
	for ( int mode = 0; mode < ( cycle ? 3 : 1 ); mode++ )
	{
	if ( cycle )
	{
		vr::VRSettings()->SetInt32( "driver_cv1direct", "angular_velocity_mode", mode );
		Sleep( 800 );
		printf( "--- angular_velocity_mode %d\n", mode );
	}
	const double kAhead = 0.030;
	timeBeginPeriod( 1 );
	LARGE_INTEGER freq, c; QueryPerformanceFrequency( &freq );
	std::vector< Sample > s;
	double moving = 0, start = -1;
	// Up to 3 minutes; stops once 8 seconds of real head turning are collected.
	for ( int tick = 0; tick < 90000 && moving < 8.0; tick++ )
	{
		Sleep( 2 );
		vr::TrackedDevicePose_t p0, p1;
		vr::VRSystem()->GetDeviceToAbsoluteTrackingPose( vr::TrackingUniverseRawAndUncalibrated, 0, &p0, 1 );
		vr::VRSystem()->GetDeviceToAbsoluteTrackingPose( vr::TrackingUniverseRawAndUncalibrated, (float)kAhead, &p1, 1 );
		QueryPerformanceCounter( &c );
		if ( !p0.bPoseIsValid ) continue;
		Sample a; a.t = (double)c.QuadPart / freq.QuadPart; a.now = FromVr( p0.mDeviceToAbsoluteTracking ); a.ahead = FromVr( p1.mDeviceToAbsoluteTracking );
		for ( int i = 0; i < 3; i++ ) a.w[ i ] = p0.vAngularVelocity.v[ i ];
		if ( Len( a.w ) > 0.5 ) { moving += s.empty() ? 0 : std::fmin( 0.02, a.t - s.back().t ); }
		s.push_back( a );
	}
	timeEndPeriod( 1 );
	if ( moving < 8.0 ) { printf( "FAILED: head was not turning long enough (%.1f s of motion)\n", moving ); return 1; }

	double errPred = 0, errNone = 0, cosSum = 0, ratioSum = 0; int n = 0, changes = 0;
	size_t j = 0;
	for ( size_t i = 1; i < s.size(); i++ )
	{
		double step[ 3 ]; Delta( s[ i - 1 ].now, s[ i ].now, step );
		if ( Len( step ) > 1e-7 ) changes++;
		while ( j + 1 < s.size() && s[ j ].t < s[ i ].t + kAhead ) j++;
		if ( std::fabs( s[ j ].t - ( s[ i ].t + kAhead ) ) > 0.004 ) continue;
		double real[ 3 ], miss[ 3 ];
		Delta( s[ i ].now, s[ j ].now, real );
		if ( Len( real ) < 0.02 ) continue; // slower than ~38 deg/s: not informative
		Delta( s[ i ].ahead, s[ j ].now, miss );
		errNone += Len( real ); errPred += Len( miss );
		// Reported spin against the spin that really happened (both in world axes on the app side).
		const double lw = Len( s[ i ].w );
		if ( lw > 1e-6 ) { cosSum += ( s[ i ].w[ 0 ] * real[ 0 ] + s[ i ].w[ 1 ] * real[ 1 ] + s[ i ].w[ 2 ] * real[ 2 ] ) / ( lw * Len( real ) ); ratioSum += lw * kAhead / Len( real ); }
		n++;
	}
	if ( n < 200 ) { printf( "FAILED: too few usable samples (%d)\n", n ); return 1; }
	printf( "samples %d over %.1f s; pose changes %.0f per second\n", n, s.back().t - s.front().t, changes / ( s.back().t - s.front().t ) );
	printf( "30 ms ahead: error with no prediction %.2f deg, with SteamVR prediction %.2f deg\n", errNone / n * 57.2958, errPred / n * 57.2958 );
	printf( "reported spin vs real spin: direction match %.3f (1 = same axis), size ratio %.2f (1 = right speed)\n", cosSum / n, ratioSum / n );
	fflush( stdout );
	}
	vr::VR_Shutdown();
	return 0;
}
