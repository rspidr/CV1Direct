// Saves SteamVR's left-eye mirror texture (the scene before lens distortion) to mirror.bmp
// and prints its average colour. Diagnostic only.
#include <openvr.h>
#include <d3d11.h>
#include <cstdio>
#include <vector>
#include <windows.h>

int main()
{
	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None ) { printf( "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) ); return 1; }

	// Headset is device 0; controllers follow.
	vr::TrackedDevicePose_t poses[ 4 ];
	vr::VRSystem()->GetDeviceToAbsoluteTrackingPose( vr::TrackingUniverseStanding, 0, poses, 4 );
	for ( int i = 0; i < 4; i++ )
	{
		if ( vr::VRSystem()->GetTrackedDeviceClass( i ) == vr::TrackedDeviceClass_Invalid ) continue;
		char serial[ 64 ] = "";
		vr::VRSystem()->GetStringTrackedDeviceProperty( i, vr::Prop_SerialNumber_String, serial, sizeof( serial ) );
		vr::VRControllerState_t cs{};
		vr::VRSystem()->GetControllerState( i, &cs, sizeof( cs ) );
		const auto &m = poses[ i ].mDeviceToAbsoluteTracking.m;
		printf( "device %d %-18s connected %d valid %d result %d position %.3f %.3f %.3f buttons 0x%llX trigger %.2f\n", i, serial, poses[ i ].bDeviceIsConnected, poses[ i ].bPoseIsValid,
			poses[ i ].eTrackingResult, m[ 0 ][ 3 ], m[ 1 ][ 3 ], m[ 2 ][ 3 ], (unsigned long long)cs.ulButtonPressed, cs.rAxis[ 1 ].x );
	}

	ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr;
	if ( FAILED( D3D11CreateDevice( nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx ) ) ) { printf( "no d3d device\n" ); return 1; }

	void *srvPtr = nullptr;
	vr::EVRCompositorError cerr = vr::VRCompositor()->GetMirrorTextureD3D11( vr::Eye_Left, dev, &srvPtr );
	if ( cerr != vr::VRCompositorError_None || !srvPtr ) { printf( "GetMirrorTextureD3D11 failed: %d\n", cerr ); return 1; }
	Sleep( 500 );

	ID3D11ShaderResourceView *srv = (ID3D11ShaderResourceView *)srvPtr;
	ID3D11Resource *res = nullptr; srv->GetResource( &res );
	ID3D11Texture2D *tex = nullptr; res->QueryInterface( __uuidof( ID3D11Texture2D ), (void **)&tex );
	D3D11_TEXTURE2D_DESC d; tex->GetDesc( &d );
	printf( "mirror %ux%u format %d\n", d.Width, d.Height, d.Format );

	D3D11_TEXTURE2D_DESC sd = d; sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0; sd.MipLevels = 1; sd.ArraySize = 1; sd.SampleDesc.Count = 1;
	ID3D11Texture2D *staging = nullptr;
	if ( FAILED( dev->CreateTexture2D( &sd, nullptr, &staging ) ) ) { printf( "staging failed\n" ); return 1; }
	ctx->CopySubresourceRegion( staging, 0, 0, 0, 0, tex, 0, nullptr );
	D3D11_MAPPED_SUBRESOURCE map;
	if ( FAILED( ctx->Map( staging, 0, D3D11_MAP_READ, 0, &map ) ) ) { printf( "map failed\n" ); return 1; }

	// Assumes 8-bit RGBA or BGRA, which is what the compositor hands out.
	const bool bgra = ( d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB );
	std::vector< unsigned char > bmp( d.Width * d.Height * 3 );
	double sum[ 3 ] = { 0, 0, 0 };
	for ( UINT y = 0; y < d.Height; y++ )
	{
		const unsigned char *row = (const unsigned char *)map.pData + y * map.RowPitch;
		for ( UINT x = 0; x < d.Width; x++ )
		{
			unsigned char r = row[ x * 4 + ( bgra ? 2 : 0 ) ], g = row[ x * 4 + 1 ], b = row[ x * 4 + ( bgra ? 0 : 2 ) ];
			sum[ 0 ] += r; sum[ 1 ] += g; sum[ 2 ] += b;
			unsigned char *o = &bmp[ ( ( d.Height - 1 - y ) * d.Width + x ) * 3 ];
			o[ 0 ] = b; o[ 1 ] = g; o[ 2 ] = r;
		}
	}
	const double n = (double)d.Width * d.Height;
	printf( "average colour r %.1f g %.1f b %.1f (0-255)\n", sum[ 0 ] / n, sum[ 1 ] / n, sum[ 2 ] / n );

	BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
	fh.bfType = 0x4D42; fh.bfOffBits = sizeof( fh ) + sizeof( ih ); fh.bfSize = fh.bfOffBits + (DWORD)bmp.size();
	ih.biSize = sizeof( ih ); ih.biWidth = d.Width; ih.biHeight = d.Height; ih.biPlanes = 1; ih.biBitCount = 24;
	// Rows must be padded to 4 bytes; widths from the compositor are multiples of 4.
	FILE *f = fopen( "mirror.bmp", "wb" );
	if ( f ) { fwrite( &fh, sizeof( fh ), 1, f ); fwrite( &ih, sizeof( ih ), 1, f ); fwrite( bmp.data(), 1, bmp.size(), f ); fclose( f ); printf( "saved mirror.bmp\n" ); }

	vr::VR_Shutdown();
	return 0;
}
