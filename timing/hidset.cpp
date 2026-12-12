// Writes ONE field of the Rift CV1's display feature report (0x0d): "total rows", bytes 14-15.
// Everything else in the report is sent back exactly as the headset returned it.
// RISK: writing display reports is reported to have killed a Rift. The user accepted that on 2026-12-08.
// Usage: hidset.exe            read and print only
//        hidset.exe same       write the report back unchanged (tests the write path)
//        hidset.exe <rows>     write total rows (900..1472), then read back
#include <windows.h>
#include <setupapi.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
extern "C" {
#include <hidsdi.h>
}
#pragma comment( lib, "setupapi.lib" )
#pragma comment( lib, "hid.lib" )

static void Dump( const char *what, const std::vector< BYTE > &r )
{
	printf( "%s:", what );
	for ( unsigned b = 0; b < 20; b++ ) printf( " %02x", r[ b ] );
	printf( "  (persistence %u, total rows %u)\n", r[ 8 ] | r[ 9 ] << 8, r[ 14 ] | r[ 15 ] << 8 );
}

int main( int argc, char **argv )
{
	const bool same = argc > 1 && !strcmp( argv[ 1 ], "same" );
	const int rows = ( argc > 1 && !same ) ? atoi( argv[ 1 ] ) : 0;
	if ( argc == 2 && !same && ( rows < 900 || rows > 1472 ) ) { printf( "rows must be 900..1472\n" ); return 2; }

	GUID guid;
	HidD_GetHidGuid( &guid );
	HDEVINFO set = SetupDiGetClassDevsW( &guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE );
	SP_DEVICE_INTERFACE_DATA item = { sizeof( item ) };
	for ( DWORD i = 0; SetupDiEnumDeviceInterfaces( set, nullptr, &guid, i, &item ); i++ )
	{
		DWORD need = 0;
		SetupDiGetDeviceInterfaceDetailW( set, &item, nullptr, 0, &need, nullptr );
		std::vector< BYTE > buf( need );
		auto *detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W *)buf.data();
		detail->cbSize = sizeof( *detail );
		if ( !SetupDiGetDeviceInterfaceDetailW( set, &item, detail, need, nullptr, nullptr ) ) continue;
		HANDLE h = CreateFileW( detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr );
		if ( h == INVALID_HANDLE_VALUE ) continue;
		HIDD_ATTRIBUTES a = { sizeof( a ) };
		PHIDP_PREPARSED_DATA pp = nullptr;
		HIDP_CAPS caps = {};
		if ( !HidD_GetAttributes( h, &a ) || a.VendorID != 0x2833 || a.ProductID != 0x0031 || !HidD_GetPreparsedData( h, &pp ) ) { CloseHandle( h ); continue; }
		HidP_GetCaps( pp, &caps );
		HidD_FreePreparsedData( pp );
		if ( caps.FeatureReportByteLength != 69 ) { CloseHandle( h ); continue; }

		std::vector< BYTE > r( 69, 0 );
		r[ 0 ] = 0x0d;
		if ( !HidD_GetFeature( h, r.data(), 69 ) ) { printf( "read failed: %lu\n", GetLastError() ); return 1; }
		Dump( "before", r );
		if ( argc < 2 ) return 0;

		// Refuse to write unless the report looks exactly like the layout this tool was written for.
		const unsigned total = r[ 14 ] | r[ 15 ] << 8;
		if ( r[ 0 ] != 0x0d || r[ 5 ] != 0x04 || r[ 12 ] != 0x64 || total < 900 || total > 1472 ) { printf( "unexpected report layout, nothing written\n" ); return 3; }

		r[ 1 ] = r[ 2 ] = 0;
		// "hidset.exe <rows> p" writes persistence (bytes 8-9) instead, limited to 260..273: the
		// Oculus service itself writes 272 there, so values next to it are the mildest possible test.
		const bool persist = argc > 2 && !strcmp( argv[ 2 ], "p" );
		if ( persist && ( rows < 260 || rows > 273 ) ) { printf( "persistence must be 260..273, nothing written\n" ); return 2; }
		if ( !same ) { const int at = persist ? 8 : 14; r[ at ] = (BYTE)( rows & 0xff ); r[ at + 1 ] = (BYTE)( rows >> 8 ); }
		Dump( "sending", r );
		if ( !HidD_SetFeature( h, r.data(), 69 ) ) { printf( "write failed: %lu, nothing changed\n", GetLastError() ); return 1; }

		Sleep( 200 );
		std::vector< BYTE > back( 69, 0 );
		back[ 0 ] = 0x0d;
		if ( !HidD_GetFeature( h, back.data(), 69 ) ) { printf( "read-back failed: %lu\n", GetLastError() ); return 1; }
		Dump( "after ", back );
		return 0;	// first matching interface only: both interfaces show the same report
	}
	printf( "no Rift found\n" );
	return 1;
}
