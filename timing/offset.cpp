// Measures the fixed transform SteamVR's stock oculus driver puts between the Oculus runtime's
// raw hand pose and the controller pose it reports. Run with SteamVR on the stock driver, headset
// worn, both controllers tracked. Writes one line per hand: hand px py pz qw qx qy qz.
// Both poses are taken relative to the head, so the two tracking origins cancel out.
// shortcut: assumes the stock driver reports the runtime's head pose unchanged; the printed
// spread shows if that (or timing) is off.
#include <openvr.h>
#include "../cv1direct/src/ovr_min.h"
#include <cmath>
#include <cstdio>
#include <cstring>

struct Xf { double w, x, y, z, px, py, pz; };

static void Rot( const Xf &q, double vx, double vy, double vz, double &ox, double &oy, double &oz )
{
	const double tx = 2 * ( q.y * vz - q.z * vy ), ty = 2 * ( q.z * vx - q.x * vz ), tz = 2 * ( q.x * vy - q.y * vx );
	ox = vx + q.w * tx + ( q.y * tz - q.z * ty );
	oy = vy + q.w * ty + ( q.z * tx - q.x * tz );
	oz = vz + q.w * tz + ( q.x * ty - q.y * tx );
}
static Xf Mul( const Xf &a, const Xf &b )
{
	Xf r;
	r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
	r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
	r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
	r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
	Rot( a, b.px, b.py, b.pz, r.px, r.py, r.pz );
	r.px += a.px; r.py += a.py; r.pz += a.pz;
	return r;
}
static Xf Inv( const Xf &a )
{
	Xf r{ a.w, -a.x, -a.y, -a.z, 0, 0, 0 };
	Rot( r, -a.px, -a.py, -a.pz, r.px, r.py, r.pz );
	return r;
}
static Xf FromOvr( const ovrmin::Posef &p ) { return { p.Orientation.w, p.Orientation.x, p.Orientation.y, p.Orientation.z, p.Position.x, p.Position.y, p.Position.z }; }
static Xf FromVr( const vr::HmdMatrix34_t &mat )
{
	const auto &m = mat.m;
	Xf r{};
	r.w = std::sqrt( std::fmax( 0, 1 + m[ 0 ][ 0 ] + m[ 1 ][ 1 ] + m[ 2 ][ 2 ] ) ) / 2;
	r.x = std::copysign( std::sqrt( std::fmax( 0, 1 + m[ 0 ][ 0 ] - m[ 1 ][ 1 ] - m[ 2 ][ 2 ] ) ) / 2, m[ 2 ][ 1 ] - m[ 1 ][ 2 ] );
	r.y = std::copysign( std::sqrt( std::fmax( 0, 1 - m[ 0 ][ 0 ] + m[ 1 ][ 1 ] - m[ 2 ][ 2 ] ) ) / 2, m[ 0 ][ 2 ] - m[ 2 ][ 0 ] );
	r.z = std::copysign( std::sqrt( std::fmax( 0, 1 - m[ 0 ][ 0 ] - m[ 1 ][ 1 ] + m[ 2 ][ 2 ] ) ) / 2, m[ 1 ][ 0 ] - m[ 0 ][ 1 ] );
	r.px = m[ 0 ][ 3 ]; r.py = m[ 1 ][ 3 ]; r.pz = m[ 2 ][ 3 ];
	return r;
}

int main( int argc, char **argv )
{
	// Self-check of the transform maths: a * inv(a) must be identity.
	{
		Xf a{ 0.5, 0.5, -0.5, 0.5, 1, 2, 3 }, i = Mul( a, Inv( a ) );
		if ( std::fabs( i.w - 1 ) > 1e-9 || std::fabs( i.px ) + std::fabs( i.py ) + std::fabs( i.pz ) > 1e-9 ) { printf( "maths self-check failed\n" ); return 2; }
	}

	const char *outPath = argc > 1 ? argv[ 1 ] : "controller_offset.txt";
	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None ) { printf( "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) ); return 1; }
	char driver[ 64 ] = "";
	vr::VRSystem()->GetStringTrackedDeviceProperty( 0, vr::Prop_TrackingSystemName_String, driver, sizeof( driver ) );
	printf( "SteamVR tracking system: %s\n", driver );
	// cv1direct also reports "oculus"; its serial tells them apart.
	char serial[ 64 ] = ""; vr::VRSystem()->GetStringTrackedDeviceProperty( 0, vr::Prop_SerialNumber_String, serial, sizeof( serial ) );
	if ( strcmp( driver, "oculus" ) != 0 || strncmp( serial, "CV1DIRECT", 9 ) == 0 ) { printf( "FAILED: SteamVR is not on the stock oculus driver\n" ); return 1; }

	ovrmin::OvrMin ovr;
	if ( const char *e = ovr.Open() ) { printf( "Oculus runtime: %s\n", e ); return 1; }

	const int kSamples = 300;
	Xf sum[ 2 ]{}, first[ 2 ]{}; double spreadPos[ 2 ]{}, spreadRot[ 2 ]{}; int n[ 2 ]{};
	// Up to 3 minutes for both controllers to be awake and tracked.
	for ( int tick = 0; tick < 18000 && ( n[ 0 ] < kSamples || n[ 1 ] < kSamples ); tick++ )
	{
		Sleep( 10 );
		vr::TrackedDevicePose_t poses[ vr::k_unMaxTrackedDeviceCount ];
		vr::VRSystem()->GetDeviceToAbsoluteTrackingPose( vr::TrackingUniverseRawAndUncalibrated, 0, poses, vr::k_unMaxTrackedDeviceCount );
		const ovrmin::TrackingState ts = ovr.Tracking( 0.0 );
		if ( !poses[ 0 ].bPoseIsValid || !( ts.StatusFlags & ovrmin::Status_PositionTracked ) ) continue;
		const Xf headFix = Mul( FromOvr( ts.HeadPose.ThePose ), Inv( FromVr( poses[ 0 ].mDeviceToAbsoluteTracking ) ) );
		for ( int h = 0; h < 2; h++ )
		{
			if ( n[ h ] >= kSamples ) continue;
			const vr::TrackedDeviceIndex_t idx = vr::VRSystem()->GetTrackedDeviceIndexForControllerRole( h == 0 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand );
			if ( idx == vr::k_unTrackedDeviceIndexInvalid || !poses[ idx ].bPoseIsValid ) continue;
			if ( !( ts.HandStatusFlags[ h ] & ovrmin::Status_PositionTracked ) ) continue;
			// steam = ovrHand * offset, both seen from the head.
			Xf o = Mul( Inv( FromOvr( ts.HandPoses[ h ].ThePose ) ), Mul( headFix, FromVr( poses[ idx ].mDeviceToAbsoluteTracking ) ) );
			if ( n[ h ] == 0 ) first[ h ] = o;
			// q and -q are the same rotation: keep every sample on the first one's side before averaging.
			const double dot = o.w * first[ h ].w + o.x * first[ h ].x + o.y * first[ h ].y + o.z * first[ h ].z;
			if ( dot < 0 ) { o.w = -o.w; o.x = -o.x; o.y = -o.y; o.z = -o.z; }
			sum[ h ].w += o.w; sum[ h ].x += o.x; sum[ h ].y += o.y; sum[ h ].z += o.z; sum[ h ].px += o.px; sum[ h ].py += o.py; sum[ h ].pz += o.pz;
			spreadPos[ h ] = std::fmax( spreadPos[ h ], std::sqrt( std::pow( o.px - first[ h ].px, 2 ) + std::pow( o.py - first[ h ].py, 2 ) + std::pow( o.pz - first[ h ].pz, 2 ) ) );
			spreadRot[ h ] = std::fmax( spreadRot[ h ], 2 * std::acos( std::fmin( 1.0, std::fabs( dot ) ) ) * 57.2958 );
			n[ h ]++;
		}
	}
	if ( n[ 0 ] < kSamples || n[ 1 ] < kSamples ) { printf( "FAILED: controllers not tracked (left %d, right %d samples)\n", n[ 0 ], n[ 1 ] ); return 1; }

	FILE *out = fopen( outPath, "w" );
	if ( !out ) { printf( "cannot write %s\n", outPath ); return 1; }
	for ( int h = 0; h < 2; h++ )
	{
		Xf &s = sum[ h ];
		const double len = std::sqrt( s.w * s.w + s.x * s.x + s.y * s.y + s.z * s.z );
		s.w /= len; s.x /= len; s.y /= len; s.z /= len; s.px /= kSamples; s.py /= kSamples; s.pz /= kSamples;
		fprintf( out, "%d %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n", h, s.px, s.py, s.pz, s.w, s.x, s.y, s.z );
		printf( "hand %d offset position %.4f %.4f %.4f m, rotation w %.4f x %.4f y %.4f z %.4f; spread %.1f mm, %.2f deg\n", h, s.px, s.py, s.pz, s.w, s.x, s.y, s.z, spreadPos[ h ] * 1000, spreadRot[ h ] );
	}
	fclose( out );
	printf( "wrote %s\n", outPath );
	ovr.Close();
	vr::VR_Shutdown();
	return 0;
}
