// Talks to the NVIDIA driver directly (nvapi64.dll), because SteamVR's direct mode takes its mode
// list from there and ignores the Windows EDID override.
//   nvedid.exe            list every display the NVIDIA driver knows, with the EDID it uses (read-only)
//   nvedid.exe set <Hz>   give the Rift's output an EDID whose first mode is <Hz> (95..115), same pixel
//                         clock as stock (296.75 MHz), shorter vertical blanking; stock 90 Hz mode kept second
//   nvedid.exe clear      remove that EDID again (back to what the headset itself reports)
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

typedef void *( *QueryInterface )( unsigned int id );
typedef int ( *Initialize_t )();
typedef int ( *EnumPhysicalGPUs_t )( void *gpus[ 64 ], unsigned int *count );
struct DisplayId { unsigned int version; int connector; unsigned int displayId; unsigned int flags; };
typedef int ( *GetConnectedDisplayIds_t )( void *gpu, DisplayId *ids, unsigned int *count, unsigned int flags );
struct Edid { unsigned int version; unsigned char data[ 256 ]; unsigned int size; unsigned int edidId; unsigned int offset; };
typedef int ( *GetEdid_t )( void *gpu, unsigned int output, Edid *edid );
typedef int ( *SetEdid_t )( void *gpu, unsigned int output, Edid *edid );

static double Rate( const unsigned char *d )
{
	const double clock = ( d[ 0 ] | d[ 1 ] << 8 ) * 10000.0;
	const int h = ( d[ 2 ] | ( d[ 4 ] >> 4 ) << 8 ) + ( d[ 3 ] | ( d[ 4 ] & 15 ) << 8 );
	const int v = ( d[ 5 ] | ( d[ 7 ] >> 4 ) << 8 ) + ( d[ 6 ] | ( d[ 7 ] & 15 ) << 8 );
	return h && v ? clock / ( h * v ) : 0;
}

int main( int argc, char **argv )
{
	HMODULE dll = LoadLibraryA( "nvapi64.dll" );
	QueryInterface query = dll ? (QueryInterface)GetProcAddress( dll, "nvapi_QueryInterface" ) : nullptr;
	if ( !query ) { printf( "no nvapi64.dll\n" ); return 1; }
	auto init = (Initialize_t)query( 0x0150E828 );
	auto enumGpus = (EnumPhysicalGPUs_t)query( 0xE5AC921F );
	auto getIds = (GetConnectedDisplayIds_t)query( 0x0078DBA2 );
	auto getEdid = (GetEdid_t)query( 0x37D32E69 );
	auto setEdid = (SetEdid_t)query( 0xE83D6456 );
	if ( !init || !enumGpus || !getIds || !getEdid || !setEdid ) { printf( "NVIDIA driver is missing an expected function\n" ); return 1; }
	if ( int r = init() ) { printf( "NvAPI_Initialize failed %d\n", r ); return 1; }

	const bool set = argc >= 3 && !strcmp( argv[ 1 ], "set" ), clear = argc >= 2 && !strcmp( argv[ 1 ], "clear" );
	const int hz = set ? atoi( argv[ 2 ] ) : 0;
	if ( set && ( hz < 91 || hz > 115 ) ) { printf( "Hz must be 91..115\n" ); return 1; }

	void *gpus[ 64 ] = {};
	unsigned int gpuCount = 0;
	enumGpus( gpus, &gpuCount );
	bool found = false;
	for ( unsigned int g = 0; g < gpuCount; g++ )
	{
		// A direct-mode headset is hidden from the "connected" list, so walk every output the GPU has.
		typedef int ( *GetAllDisplayIds_t )( void *gpu, DisplayId *ids, unsigned int *count );
		auto getAll = (GetAllDisplayIds_t)query( 0x785210A2 );
		for ( unsigned int flags = 0; flags < 1; flags++ )
		{
			unsigned int count = 0;
			if ( !getAll ) { printf( "no GetAllDisplayIds\n" ); continue; }
			getAll( gpus[ g ], nullptr, &count );
			if ( !count || count > 32 ) continue;
			DisplayId ids[ 32 ] = {};
			for ( auto &id : ids ) id.version = sizeof( DisplayId ) | 3 << 16;
			if ( int r = getAll( gpus[ g ], ids, &count ) ) { printf( "GetAllDisplayIds failed %d\n", r ); continue; }
			for ( unsigned int i = 0; i < count; i++ )
			{
				Edid e = {};
				e.version = sizeof( Edid ) | 3 << 16;
				const int r = getEdid( gpus[ g ], ids[ i ].displayId, &e );
				const unsigned char *d = e.data;
				const int m = d[ 8 ] << 8 | d[ 9 ];
				const char maker[ 4 ] = { char( '@' + ( m >> 10 & 31 ) ), char( '@' + ( m >> 5 & 31 ) ), char( '@' + ( m & 31 ) ), 0 };
				printf( "gpu %u display 0x%08X connector %d flags 0x%X: EDID %s size %u maker %s product %02X%02X, first mode %.2f Hz, second descriptor %.2f Hz\n",
					g, ids[ i ].displayId, ids[ i ].connector, ids[ i ].flags, r ? "READ FAILED" : "ok", e.size, r ? "?" : maker, d[ 11 ], d[ 10 ], Rate( d + 54 ), Rate( d + 90 ) );
				if ( r || strcmp( maker, "OVR" ) || found ) continue;
				found = true;
				if ( clear )
				{
					Edid none = {};
					none.version = sizeof( Edid ) | 3 << 16;
					printf( "clear: result %d (0 = ok). Replug the headset.\n", setEdid( gpus[ g ], ids[ i ].displayId, &none ) );
				}
				if ( set )
				{
					// Build from whatever stock 90 Hz mode is present (first descriptor, or the fallback slot of an earlier set).
					const unsigned char *stock = std::abs( Rate( d + 54 ) - 90 ) < 0.2 ? d + 54 : std::abs( Rate( d + 90 ) - 90 ) < 0.2 ? d + 90 : nullptr;
					if ( !stock || e.size < 128 ) { printf( "no stock 90 Hz mode in this EDID, not touching it\n" ); return 1; }
					unsigned char native[ 18 ];
					memcpy( native, stock, 18 );
					const int hTotal = ( native[ 2 ] | ( native[ 4 ] >> 4 ) << 8 ) + ( native[ 3 ] | ( native[ 4 ] & 15 ) << 8 );
					const double clock = ( native[ 0 ] | native[ 1 ] << 8 ) * 10000.0;
					const int vTotal = (int)( clock / ( hTotal * (double)hz ) + 0.5 ), vBlank = vTotal - 1200;
					// front porch 50 + sync 2 lines stay; only the back porch shrinks, and it must stay positive
					if ( vBlank < 60 ) { printf( "%d Hz leaves only %d blank lines, too few\n", hz, vBlank ); return 1; }
					unsigned char fast[ 18 ];
					memcpy( fast, native, 18 );
					fast[ 6 ] = (unsigned char)( vBlank & 0xFF );
					fast[ 7 ] = (unsigned char)( ( native[ 7 ] & 0xF0 ) | vBlank >> 8 );
					Edid n = e;
					memcpy( n.data + 54, fast, 18 );
					memcpy( n.data + 90, native, 18 ); // replaces the serial-number text; 90 Hz stays as fallback
					unsigned char sum = 0;
					for ( int k = 0; k < 127; k++ ) sum += n.data[ k ];
					n.data[ 127 ] = (unsigned char)( 256 - sum );
					n.version = sizeof( Edid ) | 3 << 16;
					int result = setEdid( gpus[ g ], ids[ i ].displayId, &n );
					printf( "set: first mode %.2f Hz (V total %d, %d blank lines), fallback %.2f Hz; result %d (0 = ok). Replug the headset.\n",
						Rate( n.data + 54 ), vTotal, vBlank, Rate( n.data + 90 ), result );
					if ( result )
					{
						// Some driver versions only take the older one-bit output id here.
						typedef int ( *GetOutput_t )( unsigned int displayId, void **gpu, unsigned int *outputId );
						auto getOutput = (GetOutput_t)query( 0x112BA1A5 );
						void *owner = nullptr;
						unsigned int output = 0;
						const int r2 = getOutput ? getOutput( ids[ i ].displayId, &owner, &output ) : -3;
						printf( "output id lookup result %d, output 0x%X; ", r2, output );
						if ( !r2 && output ) printf( "set by output id: result %d\n", setEdid( owner, output, &n ) ); else printf( "no retry\n" );
					}
				}
			}
			if ( count ) break;
		}
	}
	if ( !found ) printf( "The NVIDIA driver does not list the Rift as a display here.\n" );
	return 0;
}
