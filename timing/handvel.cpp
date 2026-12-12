// Checks the speed and spin SteamVR reports for the Touch controllers against what their positions
// really do. Hold both controllers and keep making throwing motions for 15 seconds.
// For each hand it prints: how fast the hand really moved (from positions 20 ms apart), how fast
// SteamVR said it moved, and how well the directions agree (1.00 = same, 0 = unrelated, -1 = opposite).
// The same for spin. A game that throws with SteamVR's numbers needs both near ratio 1 and match 1.
#include <openvr.h>
#include <cmath>
#include <cstdio>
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
static double Dot( const double a[ 3 ], const double b[ 3 ] ) { return a[ 0 ] * b[ 0 ] + a[ 1 ] * b[ 1 ] + a[ 2 ] * b[ 2 ]; }

struct Sample { double t, p[ 3 ], v[ 3 ], w[ 3 ]; Q q; bool ok; float trigger, grip; };

int main()
{
	// Self-check: a quarter turn about +Y must come out as a rotation vector of pi/2 along +Y.
	{
		double d[ 3 ]; Delta( { 1, 0, 0, 0 }, { std::sqrt( 0.5 ), 0, std::sqrt( 0.5 ), 0 }, d );
		if ( std::fabs( d[ 1 ] - 1.5707963 ) > 1e-6 || std::fabs( d[ 0 ] ) + std::fabs( d[ 2 ] ) > 1e-9 ) { printf( "maths self-check failed\n" ); return 2; }
	}
	FILE *log = nullptr;
	fopen_s( &log, "handvel_log.txt", "w" );
	auto say = [ & ]( const char *text ) { printf( "%s", text ); fflush( stdout ); if ( log ) { fputs( text, log ); fflush( log ); } };
	char line[ 400 ];

	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None ) { sprintf_s( line, "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) ); say( line ); return 1; }
	char serial[ 64 ] = ""; vr::VRSystem()->GetStringTrackedDeviceProperty( 0, vr::Prop_SerialNumber_String, serial, sizeof( serial ) );
	sprintf_s( line, "headset serial %s\nMake throwing motions with both hands for 15 seconds...\n", serial ); say( line );

	timeBeginPeriod( 1 );
	LARGE_INTEGER freq, start, now;
	QueryPerformanceFrequency( &freq ); QueryPerformanceCounter( &start );
	std::vector< Sample > samples[ 2 ];
	for ( ;; )
	{
		QueryPerformanceCounter( &now );
		const double t = double( now.QuadPart - start.QuadPart ) / freq.QuadPart;
		if ( t > 15 ) break;
		vr::TrackedDevicePose_t poses[ vr::k_unMaxTrackedDeviceCount ];
		vr::VRSystem()->GetDeviceToAbsoluteTrackingPose( vr::TrackingUniverseStanding, 0, poses, vr::k_unMaxTrackedDeviceCount );
		for ( int hand = 0; hand < 2; hand++ )
		{
			const vr::TrackedDeviceIndex_t i = vr::VRSystem()->GetTrackedDeviceIndexForControllerRole( hand == 0 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand );
			if ( i == vr::k_unTrackedDeviceIndexInvalid ) continue;
			const vr::TrackedDevicePose_t &p = poses[ i ];
			Sample s{};
			s.t = t; s.ok = p.bPoseIsValid;
			for ( int a = 0; a < 3; a++ ) { s.p[ a ] = p.mDeviceToAbsoluteTracking.m[ a ][ 3 ]; s.v[ a ] = p.vVelocity.v[ a ]; s.w[ a ] = p.vAngularVelocity.v[ a ]; }
			s.q = FromVr( p.mDeviceToAbsoluteTracking );
			// Squeeze values as games get them (legacy axes for Touch: 1 = index trigger, 2 = grip).
			vr::VRControllerState_t state{};
			if ( vr::VRSystem()->GetControllerState( i, &state, sizeof( state ) ) ) { s.trigger = state.rAxis[ 1 ].x; s.grip = state.rAxis[ 2 ].x; }
			samples[ hand ].push_back( s );
		}
		Sleep( 4 );
	}
	timeEndPeriod( 1 );

	for ( int hand = 0; hand < 2; hand++ )
	{
		const auto &ss = samples[ hand ];
		// Compare each sample with the one about 20 ms later; the reported value is taken at the midpoint.
		double real_v = 0, said_v = 0, match_v = 0, real_w = 0, said_w = 0, match_w = 0, top_real = 0, top_said = 0;
		int nv = 0, nw = 0, invalid = 0;
		for ( size_t a = 0, b = 0; a < ss.size(); a++ )
		{
			if ( !ss[ a ].ok ) { invalid++; continue; }
			while ( b < ss.size() && ss[ b ].t < ss[ a ].t + 0.020 ) b++;
			if ( b >= ss.size() ) break;
			if ( !ss[ b ].ok ) continue;
			const Sample &mid = ss[ ( a + b ) / 2 ];
			const double dt = ss[ b ].t - ss[ a ].t;
			double v[ 3 ], w[ 3 ];
			for ( int k = 0; k < 3; k++ ) v[ k ] = ( ss[ b ].p[ k ] - ss[ a ].p[ k ] ) / dt;
			Delta( ss[ a ].q, ss[ b ].q, w );
			for ( int k = 0; k < 3; k++ ) w[ k ] /= dt;
			if ( Len( v ) > 0.5 ) // only real movement: half a metre per second or faster
			{
				real_v += Len( v ); said_v += Len( mid.v ); nv++;
				if ( Len( mid.v ) > 1e-6 ) match_v += Dot( v, mid.v ) / ( Len( v ) * Len( mid.v ) );
				if ( Len( v ) > top_real ) top_real = Len( v );
				if ( Len( mid.v ) > top_said ) top_said = Len( mid.v );
			}
			if ( Len( w ) > 2.0 ) // only real turning: about 115 degrees per second or faster
			{
				real_w += Len( w ); said_w += Len( mid.w ); nw++;
				if ( Len( mid.w ) > 1e-6 ) match_w += Dot( w, mid.w ) / ( Len( w ) * Len( mid.w ) );
			}
		}
		sprintf_s( line, "%s hand: %d samples, %d without tracking\n", hand == 0 ? "left" : "right", (int)ss.size(), invalid ); say( line );
		if ( nv ) { sprintf_s( line, "  speed: real %.2f m/s, SteamVR says %.2f m/s (ratio %.2f), direction match %.2f, fastest real %.1f / said %.1f m/s, from %d samples\n", real_v / nv, said_v / nv, said_v / real_v, match_v / nv, top_real, top_said, nv ); say( line ); }
		else say( "  speed: not enough movement\n" );
		if ( nw ) { sprintf_s( line, "  spin:  real %.1f rad/s, SteamVR says %.1f rad/s (ratio %.2f), direction match %.2f, from %d samples\n", real_w / nw, said_w / nw, said_w / real_w, match_w / nw, nw ); say( line ); }
		else say( "  spin:  not enough turning\n" );

		// Each throw: the fastest moment of a swing above 3 m/s. Shows how the squeeze values fall around
		// it. A ball leaves the hand when the game's grab value drops; if a value is still high 100 ms
		// after the fastest moment, the ball is let go late, on the way down.
		int throws = 0;
		for ( size_t a = 0; a < ss.size() && throws < 12; a++ )
		{
			if ( Len( ss[ a ].v ) < 3.0 ) continue;
			size_t peak = a;
			size_t b = a;
			for ( ; b < ss.size() && ss[ b ].t < ss[ a ].t + 0.6; b++ ) if ( Len( ss[ b ].v ) > Len( ss[ peak ].v ) ) peak = b;
			auto at = [ & ]( double offset ) { size_t k = peak; if ( offset < 0 ) { while ( k > 0 && ss[ k ].t > ss[ peak ].t + offset ) k--; } else { while ( k + 1 < ss.size() && ss[ k ].t < ss[ peak ].t + offset ) k++; } return ss[ k ]; };
			const double offsets[] = { -0.15, -0.05, 0, 0.05, 0.10, 0.20, 0.30 };
			sprintf_s( line, "  throw %d at %.1f s, %.1f m/s, heading %s.  trigger/grip at", ++throws, ss[ peak ].t, Len( ss[ peak ].v ), ss[ peak ].v[ 1 ] > 0 ? "up" : "down" ); say( line );
			for ( double o : offsets ) { const Sample &s = at( o ); sprintf_s( line, "  %+d ms %.2f/%.2f", (int)( o * 1000 ), s.trigger, s.grip ); say( line ); }
			say( "\n" );
			// The moment the grab lets go: the larger of trigger and grip (what the custom Rec Room binding
			// uses) falls through 0.5. Reports when that is relative to the fastest moment, and where the
			// hand is heading then: angle above (+) or below (-) level, from SteamVR's speed and from the
			// positions of the last 30 ms. Also the biggest disagreement between the two during the swing,
			// which shows position jumps (tracking glitches).
			{
				size_t r = peak; while ( r > 0 && ss[ r ].t > ss[ peak ].t - 0.25 ) r--;
				size_t release = 0;
				for ( size_t k = r + 1; k < ss.size() && ss[ k ].t < ss[ peak ].t + 0.4; k++ )
					if ( std::fmax( ss[ k - 1 ].trigger, ss[ k - 1 ].grip ) >= 0.5f && std::fmax( ss[ k ].trigger, ss[ k ].grip ) < 0.5f ) { release = k; break; }
				double worst = 0;
				for ( size_t k = r + 1; k < ss.size() && ss[ k ].t < ss[ peak ].t + 0.25; k++ )
				{
					const double dt = ss[ k ].t - ss[ k - 1 ].t;
					if ( dt <= 0 ) continue;
					double d[ 3 ]; for ( int c = 0; c < 3; c++ ) d[ c ] = ( ss[ k ].p[ c ] - ss[ k - 1 ].p[ c ] ) / dt - ss[ k ].v[ c ];
					if ( Len( d ) > worst ) worst = Len( d );
				}
				if ( release )
				{
					const Sample &s = ss[ release ];
					size_t e = release; while ( e > 0 && ss[ e ].t > s.t - 0.030 ) e--;
					double pv[ 3 ]; for ( int c = 0; c < 3; c++ ) pv[ c ] = ( s.p[ c ] - ss[ e ].p[ c ] ) / ( s.t - ss[ e ].t + 1e-9 );
					auto elevation = []( const double v[ 3 ] ) { return std::atan2( v[ 1 ], std::sqrt( v[ 0 ] * v[ 0 ] + v[ 2 ] * v[ 2 ] ) ) * 57.2958; };
					sprintf_s( line, "    let go %+d ms from fastest, at %.1f m/s heading %+.0f deg (positions: %.1f m/s, %+.0f deg); hand height %.2f m; worst speed disagreement %.1f m/s\n",
						(int)( ( s.t - ss[ peak ].t ) * 1000 ), Len( s.v ), elevation( s.v ), Len( pv ), elevation( pv ), s.p[ 1 ], worst ); say( line );
				}
				else { sprintf_s( line, "    no let-go found near this swing; worst speed disagreement %.1f m/s\n", worst ); say( line ); }
			}
			a = b; // next swing
		}
	}
	if ( log ) fclose( log );
	vr::VR_Shutdown();
	return 0;
}
