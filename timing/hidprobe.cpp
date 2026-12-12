// Read-only look at the Rift's HID interfaces: lists every feature report the headset answers.
// Changes nothing on the headset. Used to see whether the panel's "persistence" (how long each
// frame is lit) can be read, before any attempt to change it.
#include <windows.h>
#include <setupapi.h>
#include <cstdio>
#include <vector>
extern "C" {
#include <hidsdi.h>
}
#pragma comment( lib, "setupapi.lib" )
#pragma comment( lib, "hid.lib" )

int main()
{
	GUID guid;
	HidD_GetHidGuid( &guid );
	HDEVINFO set = SetupDiGetClassDevsW( &guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE );
	SP_DEVICE_INTERFACE_DATA item = { sizeof( item ) };
	int found = 0;
	for ( DWORD i = 0; SetupDiEnumDeviceInterfaces( set, nullptr, &guid, i, &item ); i++ )
	{
		DWORD need = 0;
		SetupDiGetDeviceInterfaceDetailW( set, &item, nullptr, 0, &need, nullptr );
		std::vector< BYTE > buf( need );
		auto *detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W *)buf.data();
		detail->cbSize = sizeof( *detail );
		if ( !SetupDiGetDeviceInterfaceDetailW( set, &item, detail, need, nullptr, nullptr ) ) continue;

		HANDLE h = CreateFileW( detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr );
		const char *mode = "read/write";
		if ( h == INVALID_HANDLE_VALUE ) { h = CreateFileW( detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr ); mode = "no access rights"; }
		if ( h == INVALID_HANDLE_VALUE ) continue;

		HIDD_ATTRIBUTES a = { sizeof( a ) };
		if ( HidD_GetAttributes( h, &a ) && a.VendorID == 0x2833 )
		{
			found++;
			PHIDP_PREPARSED_DATA pp = nullptr;
			HIDP_CAPS caps = {};
			if ( HidD_GetPreparsedData( h, &pp ) ) { HidP_GetCaps( pp, &caps ); HidD_FreePreparsedData( pp ); }
			wchar_t name[ 128 ] = L"";
			HidD_GetProductString( h, name, sizeof( name ) );
			printf( "device %04x:%04x '%ls' usage %04x/%04x, feature report %u bytes, opened %s\n", a.VendorID, a.ProductID, name, caps.UsagePage, caps.Usage, caps.FeatureReportByteLength, mode );
			const unsigned len = caps.FeatureReportByteLength ? caps.FeatureReportByteLength : 64;
			for ( int id = 1; id < 256; id++ )
			{
				std::vector< BYTE > r( len, 0 );
				r[ 0 ] = (BYTE)id;
				if ( !HidD_GetFeature( h, r.data(), len ) ) continue;
				printf( "  report 0x%02x:", id );
				for ( unsigned b = 0; b < len && b < 32; b++ ) printf( " %02x", r[ b ] );
				printf( "\n" );
			}
		}
		CloseHandle( h );
	}
	SetupDiDestroyDeviceInfoList( set );
	if ( !found ) printf( "no Oculus HID device found\n" );
	return 0;
}
