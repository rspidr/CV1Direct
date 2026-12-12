// Writes cv1direct's lens table from the Oculus runtime's own distortion data, using the
// undocumented ovr_QueryDistortion export. No headset wearing needed, but SteamVR must be running: the query fails with -1006 when no compositor is up.
// Signature read from the disassembly: (session, int eye, const float2 *in, int count, float *out).
// in = point in the eye's half of the panel (0..1, v down); out = 10 floats per point: the view
// direction (x, y, -1) sampled for red, green and blue (y down), then one unused float.
// All-zero output = panel point outside the lens.
// shortcut: hand-declared structs for LibOVR 1.55; checked below against the headset's known FOV.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <windows.h>

// The runtime takes over stdout, so report to a file.
static FILE *g_log = fopen( "qd_log.txt", "w" );
#define printf( ... ) ( fprintf( g_log, __VA_ARGS__ ), fflush( g_log ) )

struct FovPort { float UpTan, DownTan, LeftTan, RightTan; };
struct alignas( 8 ) HmdDesc
{
	int Type; int pad0; char ProductName[ 64 ]; char Manufacturer[ 64 ]; short VendorId, ProductId; char SerialNumber[ 24 ];
	short FirmwareMajor, FirmwareMinor; unsigned AvailableHmdCaps, DefaultHmdCaps, AvailableTrackingCaps, DefaultTrackingCaps;
	FovPort DefaultEyeFov[ 2 ]; FovPort MaxEyeFov[ 2 ]; int ResW, ResH; float DisplayRefreshRate;
};
struct alignas( 8 ) InitParams { uint32_t Flags, RequestedMinorVersion; void *LogCallback; uintptr_t UserData; uint32_t ConnectionTimeoutMS; };

const int kGrid = 65; // table nodes per axis per eye

int main( int argc, char **argv )
{
	const char *outPath = argc > 1 ? argv[ 1 ] : "distortion_table.txt";
	// Second argument "default": Oculus's default field of view. Otherwise the widest the runtime allows (MaxEyeFov).
	const bool wide = !( argc > 2 && strcmp( argv[ 2 ], "default" ) == 0 );
	HMODULE dll = LoadLibraryW( L"C:\\Program Files\\Oculus\\Support\\oculus-runtime\\LibOVRRT64_1.dll" );
	if ( !dll ) { printf( "no runtime dll\n" ); return 1; }
	auto init = (int ( * )( const InitParams * ))GetProcAddress( dll, "ovr_Initialize" );
	auto create = (int ( * )( void **, void * ))GetProcAddress( dll, "ovr_Create" );
	auto desc = (HmdDesc ( * )( void * ))GetProcAddress( dll, "ovr_GetHmdDesc" );
	auto query = (int ( * )( void *, int, const float *, int, float * ))GetProcAddress( dll, "ovr_QueryDistortion" );
	if ( !init || !create || !desc || !query ) { printf( "missing export\n" ); return 1; }
	InitParams ip{}; ip.Flags = 0x04 | 0x10; ip.RequestedMinorVersion = 55; // request version, invisible
	int r = init( &ip ); if ( r < 0 ) { printf( "ovr_Initialize %d\n", r ); return 1; }
	void *session = nullptr; char luid[ 8 ];
	r = create( &session, luid ); if ( r < 0 ) { printf( "ovr_Create %d\n", r ); return 1; }
	const HmdDesc hmd = desc( session );
	printf( "headset '%s' %dx%d\n", hmd.ProductName, hmd.ResW, hmd.ResH );
	if ( hmd.ResW != 2160 || hmd.ResH != 1200 ) { printf( "not a CV1 panel layout\n" ); return 1; }

	std::vector< float > table( 2 * 3 * kGrid * kGrid * 2 );
	std::vector< char > valid( 2 * 3 * kGrid * kGrid, 0 );
	auto at = [ & ]( int e, int c, int j, int i ) { return ( ( ( e * 3 + c ) * kGrid + j ) * kGrid + i ); };
	for ( int e = 0; e < 2; e++ )
	{
		const FovPort &f = wide ? hmd.MaxEyeFov[ e ] : hmd.DefaultEyeFov[ e ];
		printf( "eye %d default fov up %.4f down %.4f left %.4f right %.4f; max up %.4f down %.4f left %.4f right %.4f\n", e, hmd.DefaultEyeFov[ e ].UpTan, hmd.DefaultEyeFov[ e ].DownTan, hmd.DefaultEyeFov[ e ].LeftTan, hmd.DefaultEyeFov[ e ].RightTan,
			hmd.MaxEyeFov[ e ].UpTan, hmd.MaxEyeFov[ e ].DownTan, hmd.MaxEyeFov[ e ].LeftTan, hmd.MaxEyeFov[ e ].RightTan );
		float lo[ 2 ] = { 9, 9 }, hi[ 2 ] = { -9, -9 }; // what the panel can show through the lens, green
		std::vector< float > in( kGrid * kGrid * 2 ), out( kGrid * kGrid * 10 );
		for ( int j = 0; j < kGrid; j++ ) for ( int i = 0; i < kGrid; i++ )
		{
			in[ ( j * kGrid + i ) * 2 ] = i / float( kGrid - 1 );
			in[ ( j * kGrid + i ) * 2 + 1 ] = j / float( kGrid - 1 );
		}
		r = query( session, e, in.data(), kGrid * kGrid, out.data() );
		if ( r < 0 ) { printf( "ovr_QueryDistortion eye %d failed: %d\n", e, r ); return 1; }
		for ( int j = 0; j < kGrid; j++ ) for ( int i = 0; i < kGrid; i++ ) for ( int c = 0; c < 3; c++ )
		{
			const float *d = &out[ ( j * kGrid + i ) * 10 + c * 3 ];
			if ( d[ 2 ] == 0 ) continue; // outside the lens
			if ( c == 1 ) for ( int k = 0; k < 2; k++ ) { const float t = d[ k ] / -d[ 2 ]; if ( t < lo[ k ] ) lo[ k ] = t; if ( t > hi[ k ] ) hi[ k ] = t; }
			// Direction to its place in an eye texture rendered with the default FOV (what the driver reports).
			table[ at( e, c, j, i ) * 2 ] = ( d[ 0 ] / -d[ 2 ] + f.LeftTan ) / ( f.LeftTan + f.RightTan );
			table[ at( e, c, j, i ) * 2 + 1 ] = ( d[ 1 ] / -d[ 2 ] + f.UpTan ) / ( f.UpTan + f.DownTan );
			valid[ at( e, c, j, i ) ] = 1;
		}
		printf( "eye %d panel reaches up %.4f down %.4f left %.4f right %.4f\n", e, -lo[ 1 ], hi[ 1 ], -lo[ 0 ], hi[ 0 ] );
	}
	int measured = 0; for ( char v : valid ) measured += v;
	printf( "nodes inside the lens: %d of %d\n", measured, (int)valid.size() );
	if ( measured < (int)valid.size() / 2 ) { printf( "FAILED: too few valid nodes, the query layout guess is wrong\n" ); return 1; }

	// Sanity: straight ahead (texture point where the view tangent is 0) must be sampled somewhere
	// near the middle of each eye's half of the panel, and the map must run left-to-right, top-to-bottom.
	for ( int e = 0; e < 2; e++ )
	{
		const int m = kGrid / 2;
		const float *c = &table[ at( e, 1, m, m ) * 2 ], *l = &table[ at( e, 1, m, m - 8 ) * 2 ], *u = &table[ at( e, 1, m - 8, m ) * 2 ];
		printf( "eye %d: panel centre samples u %.4f v %.4f; 8 nodes left u %.4f; 8 nodes up v %.4f\n", e, c[ 0 ], c[ 1 ], l[ 0 ], u[ 1 ] );
		if ( !( c[ 0 ] > 0.2f && c[ 0 ] < 0.8f && c[ 1 ] > 0.2f && c[ 1 ] < 0.8f && l[ 0 ] < c[ 0 ] && u[ 1 ] < c[ 1 ] ) ) { printf( "FAILED: table does not look like a lens map\n" ); return 1; }
	}

	// Nodes outside the lens: extend outward from valid neighbours so the mesh stays smooth.
	for ( bool changed = true; changed; )
	{
		changed = false;
		std::vector< char > next = valid;
		for ( int e = 0; e < 2; e++ ) for ( int c = 0; c < 3; c++ ) for ( int j = 0; j < kGrid; j++ ) for ( int i = 0; i < kGrid; i++ )
		{
			if ( valid[ at( e, c, j, i ) ] ) continue;
			static const int d[ 4 ][ 2 ] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
			double su = 0, sv = 0; int cnt = 0;
			for ( auto &k : d )
			{
				int i1 = i + k[ 0 ], j1 = j + k[ 1 ], i2 = i + 2 * k[ 0 ], j2 = j + 2 * k[ 1 ];
				if ( i2 < 0 || i2 >= kGrid || j2 < 0 || j2 >= kGrid ) continue;
				if ( !valid[ at( e, c, j1, i1 ) ] || !valid[ at( e, c, j2, i2 ) ] ) continue;
				su += 2 * table[ at( e, c, j1, i1 ) * 2 ] - table[ at( e, c, j2, i2 ) * 2 ];
				sv += 2 * table[ at( e, c, j1, i1 ) * 2 + 1 ] - table[ at( e, c, j2, i2 ) * 2 + 1 ];
				cnt++;
			}
			if ( !cnt ) continue;
			table[ at( e, c, j, i ) * 2 ] = (float)( su / cnt ); table[ at( e, c, j, i ) * 2 + 1 ] = (float)( sv / cnt );
			next[ at( e, c, j, i ) ] = 1; changed = true;
		}
		valid = next;
	}

	FILE *out = fopen( outPath, "w" );
	if ( !out ) { printf( "cannot write %s\n", outPath ); return 1; }
	fprintf( out, "cv1direct-distortion 1 %d\n", kGrid );
	for ( int e = 0; e < 2; e++ )
	{
		const FovPort &f = wide ? hmd.MaxEyeFov[ e ] : hmd.DefaultEyeFov[ e ];
		fprintf( out, "fov %d %.6f %.6f %.6f %.6f\n", e, f.UpTan, f.DownTan, f.LeftTan, f.RightTan );
	}
	for ( size_t k = 0; k < table.size(); k += 2 ) fprintf( out, "%.6f %.6f\n", table[ k ], table[ k + 1 ] );
	fclose( out );

	// Row through the middle of the left eye, green: shows the curve and the valid range.
	printf( "left eye middle row, green u:" );
	for ( int i = 0; i < kGrid; i += 4 ) printf( " %.3f", table[ at( 0, 1, kGrid / 2, i ) * 2 ] );
	printf( "\nwrote %s\n", outPath );
	return 0;
}
