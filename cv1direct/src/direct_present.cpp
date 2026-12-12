#include "direct_present.h"
#include <d3d11_1.h>
#include "driverlog.h"
#include "world_offset.h"
#include <d3dcompiler.h>
#include <d3d10.h>
#include <algorithm>
#include <cmath>

#pragma comment( lib, "d3d11.lib" )
#pragma comment( lib, "dxgi.lib" )
#pragma comment( lib, "d3dcompiler.lib" )
#pragma comment( lib, "user32.lib" )

template < class T > static void Release( T *&p ) { if ( p ) p->Release(); p = nullptr; }

// One full-screen triangle. Each sent pixel looks up where each colour samples the eye texture (the same
// lens map SteamVR would use), optionally turns that direction by the head motion between the render pose
// and the moment this row lights (rolling warp), then samples the layer.
static const char *k_shader = R"(
Texture2D lutR : register( t0 ); Texture2D lutG : register( t1 ); Texture2D lutB : register( t2 );
Texture2D eyeL : register( t3 ); Texture2D eyeR : register( t4 );
SamplerState samp : register( s0 );
cbuffer C : register( b0 )
{
	float4 bounds[ 2 ];   // uMin vMin uMax vMax per eye
	float4 fov[ 2 ];      // left right up down tangents per eye
	float4 render[ 6 ];   // per eye, rows of (render head rotation) transposed: world -> render head
	float4 q0, q1;        // display head rotation (x y z w, world from head) when row 0 / the last row lights
	float4 misc;          // width, height, rolling (0/1), auto_hdr strength (0-1)
	float4 misc2;         // sharpen strength (0-1), top_lock, timewarp off
	float4 misc3;         // row_shift (rows), frame lines (0 = no wrap), edge_soft strength (0-1), edge_soft start (degrees)
	float4 misc4;         // edge_mask grid (0 = off), edge_mask start tangent
};
float4 VS( uint id : SV_VertexID ) : SV_Position { float2 p = float2( ( id << 1 ) & 2, id & 2 ); return float4( p * float2( 2, -2 ) + float2( -1, 1 ), 0, 1 ); }
float3 Turn( float4 q, float3 v ) { float3 t = 2 * cross( q.xyz, v ); return v + q.w * t + cross( q.xyz, t ); }
float2 Warp( float2 uv, int e, float4 q )
{
	float4 f = fov[ e ];
	float3 d = float3( -f.x + uv.x * ( f.x + f.y ), f.z - uv.y * ( f.z + f.w ), -1 );   // eye direction, +y up, -z ahead
	float3 w = Turn( q, d );
	float3 r = float3( dot( render[ e * 3 ].xyz, w ), dot( render[ e * 3 + 1 ].xyz, w ), dot( render[ e * 3 + 2 ].xyz, w ) );
	if ( r.z >= -1e-4 ) return float2( -9, -9 );
	float2 t = r.xy / -r.z;
	return float2( ( t.x + f.x ) / ( f.x + f.y ), ( f.z - t.y ) / ( f.z + f.w ) );
}
// Catmull-Rom bicubic in 9 bilinear taps: keeps edges crisp where bilinear blurs them while the lens map
// stretches the eye view. Then a contrast-adaptive sharpen, clamped to the neighbours (no bright halos).
float4 Bicubic( Texture2D t, float2 uv, float2 size )
{
	float2 p = uv * size, tc = floor( p - 0.5 ) + 0.5, f = p - tc;
	float2 w0 = f * ( -0.5 + f * ( 1 - 0.5 * f ) ), w1 = 1 + f * f * ( -2.5 + 1.5 * f );
	float2 w2 = f * ( 0.5 + f * ( 2 - 1.5 * f ) ), w3 = f * f * ( -0.5 + 0.5 * f );
	float2 w12 = w1 + w2, t12 = ( tc + w2 / w12 ) / size, t0 = ( tc - 1 ) / size, t3 = ( tc + 2 ) / size;
	float4 c = 0;
	c += t.SampleLevel( samp, float2( t0.x, t0.y ), 0 ) * w0.x * w0.y;
	c += t.SampleLevel( samp, float2( t12.x, t0.y ), 0 ) * w12.x * w0.y;
	c += t.SampleLevel( samp, float2( t3.x, t0.y ), 0 ) * w3.x * w0.y;
	c += t.SampleLevel( samp, float2( t0.x, t12.y ), 0 ) * w0.x * w12.y;
	c += t.SampleLevel( samp, float2( t12.x, t12.y ), 0 ) * w12.x * w12.y;
	c += t.SampleLevel( samp, float2( t3.x, t12.y ), 0 ) * w3.x * w12.y;
	c += t.SampleLevel( samp, float2( t0.x, t3.y ), 0 ) * w0.x * w3.y;
	c += t.SampleLevel( samp, float2( t12.x, t3.y ), 0 ) * w12.x * w3.y;
	c += t.SampleLevel( samp, float2( t3.x, t3.y ), 0 ) * w3.x * w3.y;
	return c;
}
float4 Fetch( Texture2D t, float2 uv, float soft )
{
	float2 size; t.GetDimensions( size.x, size.y );
	float4 c = Bicubic( t, uv, size );
	if ( soft > 0.01 )
	{
		// edge_soft: toward the lens edge, where the CV1 lens blurs anyway, average a ring of 8 taps up to
		// 3 texels out, so fine detail there stops shimmering instead of aliasing.
		float2 d = soft * 3 / size;
		float4 sum = c;
		[unroll] for ( int k = 0; k < 8; k++ ) { float a = k * 0.785398; sum += t.SampleLevel( samp, uv + d * float2( cos( a ), sin( a ) ), 0 ); }
		c = lerp( c, sum / 9, saturate( soft * 2 ) );
	}
	float s = misc2.x * ( 1 - soft );   // no sharpening where it is softened
	if ( s > 0 )
	{
		float2 d = 1 / size;
		float4 n = t.SampleLevel( samp, uv + float2( 0, -d.y ), 0 ), so = t.SampleLevel( samp, uv + float2( 0, d.y ), 0 );
		float4 w = t.SampleLevel( samp, uv + float2( -d.x, 0 ), 0 ), ea = t.SampleLevel( samp, uv + float2( d.x, 0 ), 0 );
		float4 lo = min( min( n, so ), min( w, ea ) ), hi = max( max( n, so ), max( w, ea ) );
		c.rgb = clamp( c.rgb + s * ( 4 * c.rgb - ( n.rgb + so.rgb + w.rgb + ea.rgb ) ) * 0.5, min( lo.rgb, c.rgb ), max( hi.rgb, c.rgb ) );
	}
	return c;
}
float Channel( Texture2D lut, int2 p, int e, float4 q, int ch, out float a )
{
	float2 uv = lut.Load( int3( p, 0 ) ).xy;
	a = 0;
	if ( any( uv < 0 ) || any( uv > 1 ) ) return 0;
	float2 lensuv = uv;
	if ( misc2.z < 0.5 ) uv = Warp( uv, e, q );   // rotational timewarp (timewarp 0 turns it off for tests) to the moment the row lights, always on
	if ( uv.x < -8 ) return 0;   // turned behind the view
	uv = saturate( uv );   // a turn past the rendered edge repeats the edge pixels, not a moving black border
	float4 b = bounds[ e ];
	float2 t = b.xy + uv * ( b.zw - b.xy );
	float soft = 0;
	if ( misc3.z > 0 )
	{
		// Angle from straight ahead through the lens, from the lens map's view position (before the head turn).
		float4 f = fov[ e ];
		float2 v = float2( -f.x + lensuv.x * ( f.x + f.y ), f.z - lensuv.y * ( f.z + f.w ) );
		float deg = degrees( atan( length( v ) ) );
		soft = misc3.z * smoothstep( misc3.w, misc3.w + 20, deg );
	}
	float4 c;
	float M = misc4.x;
	float4 fv = fov[ e ];
	int2 cell = int2( floor( uv * M ) );
	float2 cv = float2( -fv.x + ( cell.x + 0.5 ) / M * ( fv.x + fv.y ), fv.z - ( cell.y + 0.5 ) / M * ( fv.z + fv.w ) );
	if ( M > 0 && length( cv ) >= misc4.y )
	{
		// edge_mask ring: the game skipped every cell with (x + y) even. Rebuild from the centres of the kept
		// cells around this point, bilinear inside each cell so no skipped (black) pixel is read.
		float2 cs = b.zw - b.xy;
		bool far = misc4.z > 0 && length( cv ) >= misc4.z;
		if ( ( ( cell.x + cell.y ) & 1 ) == 1 && !( far && ( cell.y & 1 ) ) && soft < 0.05 )
		{
			// A kept cell: its own pixels, bilinear but held inside the cell so no skipped neighbour is read.
			float2 lo = ( cell + 0.25 ) / M, hi = ( cell + 0.75 ) / M;
			float2 tt = b.xy + clamp( uv, lo, hi ) * cs;
			float4 k = e == 0 ? eyeL.SampleLevel( samp, tt, 0 ) : eyeR.SampleLevel( samp, tt, 0 );
			a = k.a;
			return k[ ch ];
		}
		float4 sum = 0; float wsum = 0;
		[unroll] for ( int k = 0; k < 5; k++ )
		{
			int2 o = k == 0 ? int2( 0, 0 ) : k == 1 ? int2( 1, 0 ) : k == 2 ? int2( -1, 0 ) : k == 3 ? int2( 0, 1 ) : int2( 0, -1 );
			int2 n = cell + o;
			if ( ( ( n.x + n.y ) & 1 ) == 0 ) continue;
			float2 nv = float2( -fv.x + ( n.x + 0.5 ) / M * ( fv.x + fv.y ), fv.z - ( n.y + 0.5 ) / M * ( fv.z + fv.w ) );
			if ( misc4.z > 0 && length( nv ) >= misc4.z && ( n.y & 1 ) ) continue;   // skipped by the far zone
			float2 cu = ( n + 0.5 ) / M;
			float w = 1 / ( 0.3 + length( cu - uv ) * M );
			float2 tt = b.xy + saturate( cu ) * cs;
			sum += w * ( e == 0 ? eyeL.SampleLevel( samp, tt, 0 ) : eyeR.SampleLevel( samp, tt, 0 ) ); wsum += w;
		}
		c = sum / max( wsum, 1e-4 );
		if ( far )
		{
			// Far zone: only (odd x, even y) cells were drawn. Plain bilinear over that coarser grid.
			float2 g = ( uv * M - float2( 1.5, 0.5 ) ) / 2, i0 = floor( g ), t4 = g - i0;
			float4 s4[ 4 ];
			[unroll] for ( int k = 0; k < 4; k++ )
			{
				float2 cu = ( ( i0 + float2( k & 1, k >> 1 ) ) * 2 + float2( 1.5, 0.5 ) ) / M;
				float2 tt = b.xy + saturate( cu ) * cs;
				s4[ k ] = e == 0 ? eyeL.SampleLevel( samp, tt, 0 ) : eyeR.SampleLevel( samp, tt, 0 );
			}
			c = lerp( lerp( s4[ 0 ], s4[ 1 ], t4.x ), lerp( s4[ 2 ], s4[ 3 ], t4.x ), t4.y );
		}
		if ( soft >= 0.05 )
		{
			// edge_soft in the ring: blend in kept cells up to 4 cells out (even offsets stay on kept cells).
			int2 base = far ? int2( cell.x | 1, cell.y & ~1 ) : cell + int2( ( ( cell.x + cell.y ) & 1 ) == 0 ? 1 : 0, 0 );
			float4 wide = c;
			[unroll] for ( int k = 0; k < 8; k++ )
			{
				int2 o = k == 0 ? int2( 4, 0 ) : k == 1 ? int2( -4, 0 ) : k == 2 ? int2( 0, 4 ) : k == 3 ? int2( 0, -4 ) : k == 4 ? int2( 2, 2 ) : k == 5 ? int2( -2, 2 ) : k == 6 ? int2( 2, -2 ) : int2( -2, -2 );
				float2 tt = b.xy + saturate( ( base + o + 0.5 ) / M ) * cs;
				wide += e == 0 ? eyeL.SampleLevel( samp, tt, 0 ) : eyeR.SampleLevel( samp, tt, 0 );
			}
			c = lerp( c, wide / 9, saturate( soft * 2 ) );
		}
	}
	else c = e == 0 ? Fetch( eyeL, t, soft ) : Fetch( eyeR, t, soft );
	a = c.a;
	return c[ ch ];
}
// auto_hdr: inverse tone mapping in OKLab (perceptual lightness L, colour a/b). The CV1 OLED is SDR but has
// true blacks, so: deeper darks and brighter highlights on L, richer colour on a/b except skin tones.
float3 ToLab( float3 c )
{
	float3 l = mul( float3x3( 0.4122214708, 0.5363325363, 0.0514459929, 0.2119034982, 0.6806995451, 0.1073969566,
		0.0883024619, 0.2817188376, 0.6299787005 ), c );
	l = pow( max( l, 0 ), 1.0 / 3 );
	return mul( float3x3( 0.2104542553, 0.7936177850, -0.0040720468, 1.9779984951, -2.4285922050, 0.4505937099,
		0.0259040371, 0.7827717662, -0.8086757660 ), l );
}
float3 FromLab( float3 lab )
{
	float3 l = mul( float3x3( 1, 0.3963377774, 0.2158037573, 1, -0.1055613458, -0.0638541728, 1, -0.0894841775, -1.2914855480 ), lab );
	l = l * l * l;
	return mul( float3x3( 4.0767416621, -3.3077115913, 0.2309699292, -1.2684380046, 2.6097574011, -0.3413193965,
		-0.0041960863, -0.7034186147, 1.7076147010 ), l );
}
float3 AutoHdr( float3 c, float s )
{
	float3 lab = ToLab( c );
	float L = saturate( lab.x );
	float curve = L * L * ( 3 - 2 * L );                    // S-curve: darks down, brights up, middle kept
	float lift = L + 0.12 * pow( L, 4 ) * ( 1 - L ) * 4;     // extra push for highlights only
	lab.x = lerp( L, lerp( curve, lift, 0.5 ), s );
	float h = atan2( lab.z, lab.y );                         // hue; skin tones sit near 0.6-1.1 rad
	float skin = exp( -pow( ( h - 0.85 ) / 0.35, 2 ) );
	lab.yz *= 1 + 0.4 * s * ( 1 - 0.75 * skin );
	float3 o = FromLab( lab );
	// Out of gamut: pull toward grey of the same lightness instead of clipping hue.
	float m = max( o.r, max( o.g, o.b ) ), lo = min( o.r, min( o.g, o.b ) );
	float g = lab.x * lab.x * lab.x;
	float k = 1;
	if ( m > 1 ) k = min( k, ( 1 - g ) / max( m - g, 1e-4 ) );
	if ( lo < 0 ) k = min( k, g / max( g - lo, 1e-4 ) );
	return saturate( g + ( o - g ) * saturate( k ) );
}
// The panel lights rows in its own order: a sent row y shows row_shift higher, and the rows sent before
// that wrap to the bottom (one frame later). Aim by when the row really lights, not by when it was sent.
float PanelRow( float y ) { float p = y - misc3.x; if ( p < 0 && misc3.y > 0 ) p += misc3.y; return max( p, 0 ); }
float4 PS( float4 pos : SV_Position ) : SV_Target
{
	int2 p = int2( pos.xy );
	int e = pos.x >= misc.x * 0.5 ? 1 : 0;
	float4 q = misc.z > 0.5 ? normalize( lerp( q0, q1 * sign( dot( q0, q1 ) + 1e-9 ), max( PanelRow( pos.y ) / misc.y, misc2.y ) ) ) : q0;   // top_lock: rows above it use its pose
	float ar, ag, ab;
	float r = Channel( lutR, p, e, q, 0, ar ), g = Channel( lutG, p, e, q, 1, ag ), b = Channel( lutB, p, e, q, 2, ab );
	float3 c = float3( r, g, b );   // linear light (the eye views are read as sRGB)
	if ( misc.w > 0 ) c = AutoHdr( c, misc.w );
	// Dither: +-half a step of the 8-bit output, so stretched darks and skies show no bands.
	float n = frac( sin( dot( pos.xy, float2( 12.9898, 78.233 ) ) ) * 43758.5453 ) - 0.5;
	c = pow( saturate( pow( max( c, 0 ), 1 / 2.2 ) + n / 255 ), 2.2 );
	return float4( c, ag );
}
)";

DirectPresenter::DirectPresenter( int width, int height, std::function< vr::DistortionCoordinates_t( vr::EVREye, float, float ) > distortion,
	std::function< void( double, float * ) > head, const float fov[ 2 ][ 4 ], bool rolling, double photon_s, double line_s, double period_s )
	: period_s_( period_s ), width_( width ), height_( height ), distortion_( distortion ), head_( head ), rolling_( rolling ), photon_s_( photon_s ), line_s_( line_s )
{
	memcpy( fov_, fov, sizeof( fov_ ) );
	QueryPerformanceFrequency( &qpf_ );
}

DirectPresenter::~DirectPresenter()
{
	running_ = false;
	if ( vsync_thread_.joinable() ) vsync_thread_.join();
	for ( auto &h : held_ ) { Release( h.srv ); Release( h.tex ); }
	for ( auto &s : sets_ ) for ( int i = 0; i < 3; i++ ) { Release( s.srv[ i ] ); Release( s.tex[ i ] ); }
	if ( swap_ ) swap_->SetFullscreenState( FALSE, nullptr );
	for ( auto &l : lut_ ) Release( l );
	Release( blend_ ); Release( samp_ ); Release( cb_ ); Release( ps_ ); Release( vs_ ); Release( rtv_ ); Release( swap_ ); Release( output_ ); Release( ctx_ ); Release( dev_ );
	if ( hwnd_ ) PostMessageW( hwnd_, WM_CLOSE, 0, 0 );
	if ( window_thread_.joinable() ) window_thread_.join();
}

// Finds the Rift among the Windows monitors (it is one only with direct_mode.enable false) and sets up
// a full-screen swap chain, the shaders and the lens lookup textures on its GPU.
bool DirectPresenter::Init()
{
	tried_ = true;
	DiagnosticLog( "init begin output=%dx%d period=%.6f rolling=%d", width_, height_, period_s_, rolling_ ? 1 : 0 );
	IDXGIFactory2 *factory = nullptr;
	if ( FAILED( CreateDXGIFactory1( __uuidof( IDXGIFactory2 ), (void **)&factory ) ) ) { DriverLog( "direct: no DXGI factory" ); return false; }
	IDXGIAdapter1 *adapter = nullptr;
	RECT rect{};
	for ( UINT a = 0; !output_ && factory->EnumAdapters1( a, &adapter ) == S_OK; a++ )
	{
		IDXGIOutput *o = nullptr;
		for ( UINT i = 0; adapter->EnumOutputs( i, &o ) == S_OK; i++ )
		{
			DXGI_OUTPUT_DESC d;
			o->GetDesc( &d );
			const RECT &r = d.DesktopCoordinates;
			DriverLog( "direct: monitor %ls %ldx%ld", d.DeviceName, r.right - r.left, r.bottom - r.top );
			if ( !output_ && ( r.right - r.left == width_ || r.right - r.left == 2160 ) &&   /* 2160: still on the stock width before a narrow mode is set */ r.bottom - r.top >= 600 && r.bottom - r.top <= 1200 )
			{
				// Windows starts the Rift on the EDID's stock 90 Hz mode; switch it to our rows and rate.
				DEVMODEW dm{};
				dm.dmSize = sizeof( dm );
				dm.dmPelsWidth = width_; dm.dmPelsHeight = height_;
				dm.dmDisplayFrequency = (DWORD)std::lround( 1.0 / period_s_ );
				dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
				const LONG cr = ChangeDisplaySettingsExW( d.DeviceName, &dm, nullptr, CDS_FULLSCREEN, nullptr );
				DriverLog( "direct: %ls to %dx%d at %lu Hz: %ld", d.DeviceName, width_, height_, dm.dmDisplayFrequency, cr );
				o->GetDesc( &d );
				output_ = o; rect = d.DesktopCoordinates;
				rect.right = rect.left + width_; rect.bottom = rect.top + height_;
				continue;
			}
			o->Release();
		}
		if ( !output_ ) Release( adapter );
	}
	if ( !output_ ) { DriverLog( "direct: no %dx%d monitor; set direct_mode.enable false so the Rift shows up in Windows", width_, height_ ); DiagnosticLog( "init failed: no matching monitor" ); factory->Release(); return false; }

	const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
	HRESULT hr = D3D11CreateDevice( adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &dev_, nullptr, &ctx_ );
	adapter->Release();
	if ( FAILED( hr ) ) { DriverLog( "direct: D3D11CreateDevice 0x%08X", hr ); DiagnosticLog( "init failed: D3D11CreateDevice hr=0x%08X", hr ); factory->Release(); return false; }
	// DXGI queues up to 3 frames by default: each one shows a frame later than SteamVR predicted, and the
	// world swims when the head turns. One frame in flight keeps the shown moment where the pose was aimed.
	IDXGIDevice1 *dxgi = nullptr;
	if ( SUCCEEDED( dev_->QueryInterface( __uuidof( IDXGIDevice1 ), (void **)&dxgi ) ) ) { dxgi->SetMaximumFrameLatency( 1 ); dxgi->Release(); }
	// half_rate draws from a second thread; this makes the shared device context safe to use from both.
	ID3D10Multithread *mt = nullptr;
	if ( SUCCEEDED( ctx_->QueryInterface( __uuidof( ID3D10Multithread ), (void **)&mt ) ) ) { mt->SetMultithreadProtected( TRUE ); mt->Release(); }

	// The window lives on its own thread so its messages are always handled (DXGI talks to it).
	HANDLE ready = CreateEventW( nullptr, TRUE, FALSE, nullptr );
	window_thread_ = std::thread( [ this, rect, ready ]
	{
		WNDCLASSW wc{};
		wc.lpfnWndProc = DefWindowProcW;
		wc.hInstance = GetModuleHandleW( nullptr );
		wc.lpszClassName = L"cv1-bindings-direct";
		wc.hCursor = nullptr;
		RegisterClassW( &wc );
		hwnd_ = CreateWindowExW( WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"cv1", WS_POPUP | WS_VISIBLE,
			rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, wc.hInstance, nullptr );
		SetEvent( ready );
		MSG m;
		while ( GetMessageW( &m, nullptr, 0, 0 ) > 0 ) { TranslateMessage( &m ); DispatchMessageW( &m ); if ( m.message == WM_CLOSE ) DestroyWindow( hwnd_ ); }
	} );
	WaitForSingleObject( ready, 5000 );
	CloseHandle( ready );
	if ( !hwnd_ ) { DriverLog( "direct: window failed" ); factory->Release(); return false; }

	DXGI_SWAP_CHAIN_DESC1 sd{};
	sd.Width = width_; sd.Height = height_;
	sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	sd.SampleDesc.Count = 1;
	sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = 2;
	sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	// The exact mode (rows and rate) to hold in exclusive full screen. Without it, going full screen falls
	// back to the EDID's stock 90 Hz, and the lens map (moved for our rate) then lands on the wrong rows.
	DXGI_MODE_DESC want{}, mode{};
	want.Width = width_; want.Height = height_; want.Format = sd.Format;
	want.RefreshRate = { (UINT)std::lround( 1000.0 / period_s_ ), 1000 };
	if ( FAILED( output_->FindClosestMatchingMode( &want, &mode, dev_ ) ) ) mode = want;
	DriverLog( "direct: full screen mode %ux%u at %.3f Hz", mode.Width, mode.Height, mode.RefreshRate.Denominator ? (double)mode.RefreshRate.Numerator / mode.RefreshRate.Denominator : 0.0 );
	DXGI_SWAP_CHAIN_FULLSCREEN_DESC fs{};
	fs.RefreshRate = mode.RefreshRate; fs.ScanlineOrdering = mode.ScanlineOrdering; fs.Scaling = mode.Scaling; fs.Windowed = TRUE;
	hr = factory->CreateSwapChainForHwnd( dev_, hwnd_, &sd, &fs, nullptr, &swap_ );
	factory->MakeWindowAssociation( hwnd_, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER );
	factory->Release();
	if ( FAILED( hr ) ) { DriverLog( "direct: swap chain 0x%08X", hr ); DiagnosticLog( "init failed: swap chain hr=0x%08X", hr ); return false; }
	// Exclusive full screen ties Present to this monitor's own vblank. Borderless still works if refused.
	// Exclusive full screen needs the window in front once; Windows only allows that to a foreground-eligible
	// process, so fake a key press first (the usual way round SetForegroundWindow's lock).
	keybd_event( VK_MENU, 0, 0, 0 );
	SetForegroundWindow( hwnd_ );
	keybd_event( VK_MENU, 0, KEYEVENTF_KEYUP, 0 );
	Sleep( 100 );
	hr = swap_->SetFullscreenState( TRUE, output_ );
	for ( int i = 0; FAILED( hr ) && i < 20; i++ ) { Sleep( 100 ); SetForegroundWindow( hwnd_ ); hr = swap_->SetFullscreenState( TRUE, output_ ); }
	DriverLog( "direct: exclusive full screen %s (0x%08X)", SUCCEEDED( hr ) ? "on" : "refused, borderless", hr );
	if ( SUCCEEDED( hr ) ) { swap_->ResizeTarget( &mode ); swap_->ResizeBuffers( 0, width_, height_, DXGI_FORMAT_UNKNOWN, 0 ); }

	ID3D11Texture2D *back = nullptr;
	swap_->GetBuffer( 0, __uuidof( ID3D11Texture2D ), (void **)&back );
	D3D11_RENDER_TARGET_VIEW_DESC rd{};
	rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;   // layer textures are read as sRGB, so write sRGB back
	rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
	hr = dev_->CreateRenderTargetView( back, &rd, &rtv_ );
	back->Release();
	if ( FAILED( hr ) ) { DriverLog( "direct: render target 0x%08X", hr ); DiagnosticLog( "init failed: render target hr=0x%08X", hr ); return false; }

	ID3DBlob *code = nullptr, *err = nullptr;
	hr = D3DCompile( k_shader, strlen( k_shader ), "direct", nullptr, nullptr, "VS", "vs_5_0", 0, 0, &code, &err );
	if ( FAILED( hr ) ) { DriverLog( "direct: VS %s", err ? (char *)err->GetBufferPointer() : "?" ); return false; }
	dev_->CreateVertexShader( code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs_ );
	code->Release();
	hr = D3DCompile( k_shader, strlen( k_shader ), "direct", nullptr, nullptr, "PS", "ps_5_0", 0, 0, &code, &err );
	if ( FAILED( hr ) ) { DriverLog( "direct: PS %s", err ? (char *)err->GetBufferPointer() : "?" ); return false; }
	dev_->CreatePixelShader( code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps_ );
	code->Release();

	D3D11_BUFFER_DESC bd{ 16 * 16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE };
	dev_->CreateBuffer( &bd, nullptr, &cb_ );
	D3D11_SAMPLER_DESC smp{};
	smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	smp.MaxLOD = D3D11_FLOAT32_MAX;
	dev_->CreateSamplerState( &smp, &samp_ );
	// Layers after the first (dashboard, overlays) go over it by their alpha.
	D3D11_BLEND_DESC bl{};
	bl.RenderTarget[ 0 ] = { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
	dev_->CreateBlendState( &bl, &blend_ );

	// Lens lookup: the display component's own map, sampled once per sent pixel.
	std::vector< float > lut[ 3 ];
	for ( auto &l : lut ) l.resize( (size_t)width_ * height_ * 2 );
	const int half = width_ / 2;
	for ( int y = 0; y < height_; y++ )
		for ( int x = 0; x < width_; x++ )
		{
			const vr::DistortionCoordinates_t d = distortion_( x < half ? vr::Eye_Left : vr::Eye_Right, ( x % half + 0.5f ) / half, ( y + 0.5f ) / height_ );
			const float *c[ 3 ] = { d.rfRed, d.rfGreen, d.rfBlue };
			for ( int k = 0; k < 3; k++ ) { lut[ k ][ ( (size_t)y * width_ + x ) * 2 ] = c[ k ][ 0 ]; lut[ k ][ ( (size_t)y * width_ + x ) * 2 + 1 ] = c[ k ][ 1 ]; }
		}
	for ( int k = 0; k < 3; k++ )
	{
		D3D11_TEXTURE2D_DESC td{};
		td.Width = width_; td.Height = height_; td.MipLevels = 1; td.ArraySize = 1;
		td.Format = DXGI_FORMAT_R32G32_FLOAT; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		D3D11_SUBRESOURCE_DATA init{ lut[ k ].data(), (UINT)width_ * 8, 0 };
		ID3D11Texture2D *t = nullptr;
		if ( FAILED( dev_->CreateTexture2D( &td, &init, &t ) ) ) { DriverLog( "direct: lens lookup texture failed" ); return false; }
		dev_->CreateShaderResourceView( t, nullptr, &lut_[ k ] );
		t->Release();
	}
	DriverLog( "direct: ready on %dx%d, rolling warp %s, half rate %s", width_, height_, rolling_ ? "on" : "off", half_ ? "on" : "off" );
	DiagnosticLog( "init ready output=%dx%d mode=%ux%u lut=ok", width_, height_, mode.Width, mode.Height );
	if ( half_ || late_draw_s_ > 0 ) { running_ = true; vsync_thread_ = std::thread( &DirectPresenter::VsyncLoop, this ); }
	return true;
}

static DXGI_FORMAT Typed( DXGI_FORMAT f )
{
	switch ( f )
	{
	case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
	case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
	case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
	case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
	default: return f;
	}
}

void DirectPresenter::CreateSwapTextureSet( uint32_t unPid, const SwapTextureSetDesc_t *pDesc, SwapTextureSet_t *pOut )
{
	std::lock_guard< std::mutex > hold( lock_ );
	if ( !tried_ ) ok_ = Init();
	*pOut = {};
	if ( !ok_ ) { DiagnosticLog( "swap set rejected pid=%u: presenter not initialized", unPid ); return; }
	DiagnosticLog( "swap set begin pid=%u size=%ux%u format=%u samples=%u", unPid, pDesc->nWidth, pDesc->nHeight, pDesc->nFormat, pDesc->nSampleCount );
	Set s{ unPid };
	D3D11_TEXTURE2D_DESC td{};
	td.Width = pDesc->nWidth; td.Height = pDesc->nHeight; td.MipLevels = 1; td.ArraySize = 1;
	td.Format = (DXGI_FORMAT)pDesc->nFormat;
	td.SampleDesc.Count = std::max( 1u, pDesc->nSampleCount );
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	// SteamVR 2.19.7's direct-mode compositor expects the legacy DXGI shared
	// handle for the swap set.  NT handles are valid D3D11 resources, but this
	// compositor rejects them while opening its direct-mode resolve textures.
	td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
	// No flag means the legacy DXGI shared-handle path.
	pOut->unTextureFlags = 0;
	for ( int i = 0; i < 3; i++ )
	{
		HRESULT hr = dev_->CreateTexture2D( &td, nullptr, &s.tex[ i ] );
		if ( FAILED( hr ) ) { DriverLog( "direct: swap texture %ux%u format %u failed 0x%08X", td.Width, td.Height, pDesc->nFormat, hr ); for ( int j = 0; j < i; j++ ) { Release( s.srv[ j ] ); Release( s.tex[ j ] ); } return; }
		IDXGIResource *r = nullptr;
		hr = s.tex[ i ]->QueryInterface( __uuidof( IDXGIResource ), (void **)&r );
		if ( FAILED( hr ) || !r ) { DriverLog( "direct: swap texture %d has no IDXGIResource1 0x%08X", i, hr ); Release( s.tex[ i ] ); for ( int j = 0; j < i; j++ ) { Release( s.srv[ j ] ); Release( s.tex[ j ] ); } return; }
		hr = r->GetSharedHandle( &s.handle[ i ] );
		r->Release();
		if ( FAILED( hr ) || !s.handle[ i ] ) { DriverLog( "direct: shared handle %d failed 0x%08X", i, hr ); Release( s.tex[ i ] ); for ( int j = 0; j < i; j++ ) { Release( s.srv[ j ] ); Release( s.tex[ j ] ); } return; }
		D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
		sv.Format = Typed( td.Format );
		sv.ViewDimension = td.SampleDesc.Count > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
		sv.Texture2D.MipLevels = 1;
		hr = dev_->CreateShaderResourceView( s.tex[ i ], &sv, &s.srv[ i ] );
		if ( FAILED( hr ) || !s.srv[ i ] ) { DriverLog( "direct: swap SRV %d failed format %u 0x%08X", i, sv.Format, hr ); Release( s.tex[ i ] ); for ( int j = 0; j < i; j++ ) { Release( s.srv[ j ] ); Release( s.tex[ j ] ); } return; }
		pOut->rSharedTextureHandles[ i ] = (vr::SharedTextureHandle_t)s.handle[ i ];
	}
	sets_.push_back( s );
	DriverLog( "direct: swap set %ux%u format %u for pid %u", td.Width, td.Height, pDesc->nFormat, unPid );
	DiagnosticLog( "swap set ready pid=%u handles=3", unPid );
}

void DirectPresenter::DestroySwapTextureSet( vr::SharedTextureHandle_t h )
{
	std::lock_guard< std::mutex > hold( lock_ );
	for ( auto it = sets_.begin(); it != sets_.end(); ++it )
		if ( std::find( it->handle, it->handle + 3, (HANDLE)h ) != it->handle + 3 )
		{
			for ( int i = 0; i < 3; i++ ) { Release( it->srv[ i ] ); Release( it->tex[ i ] ); }
			sets_.erase( it );
			return;
		}
}

void DirectPresenter::DestroyAllSwapTextureSets( uint32_t unPid )
{
	std::lock_guard< std::mutex > hold( lock_ );
	for ( auto it = sets_.begin(); it != sets_.end(); )
		if ( it->pid == unPid ) { for ( int i = 0; i < 3; i++ ) { Release( it->srv[ i ] ); Release( it->tex[ i ] ); } it = sets_.erase( it ); }
		else ++it;
}

void DirectPresenter::GetNextSwapTextureSetIndex( vr::SharedTextureHandle_t h[ 2 ], uint32_t ( *pIndices )[ 2 ] )
{
	std::lock_guard< std::mutex > hold( lock_ );
	DiagnosticLog( "next texture request left=%p right=%p sets=%zu", (void *)h[ 0 ], (void *)h[ 1 ], sets_.size() );
	for ( int e = 0; e < 2; e++ )
	{
		( *pIndices )[ e ] = 0;
		for ( auto &s : sets_ )
			if ( std::find( s.handle, s.handle + 3, (HANDLE)h[ e ] ) != s.handle + 3 ) { s.index = ( s.index + 1 ) % 3; ( *pIndices )[ e ] = s.index; break; }
	DiagnosticLog( "next texture result left=%u right=%u", ( *pIndices )[ 0 ], ( *pIndices )[ 1 ] );
	}
}

ID3D11ShaderResourceView *DirectPresenter::Srv( vr::SharedTextureHandle_t h )
{
	for ( auto &s : sets_ )
		for ( int i = 0; i < 3; i++ )
			if ( s.handle[ i ] == (HANDLE)h ) return s.srv[ i ];
	return nullptr;
}

void DirectPresenter::SubmitLayer( const SubmitLayerPerEye_t ( &perEye )[ 2 ] )
{
	std::lock_guard< std::mutex > hold( lock_ );
	DiagnosticLog( "submit layer left=%p right=%p boundsL=%.3f,%.3f..%.3f,%.3f boundsR=%.3f,%.3f..%.3f,%.3f", (void *)perEye[ 0 ].hTexture, (void *)perEye[ 1 ].hTexture, perEye[ 0 ].bounds.uMin, perEye[ 0 ].bounds.vMin, perEye[ 0 ].bounds.uMax, perEye[ 0 ].bounds.vMax, perEye[ 1 ].bounds.uMin, perEye[ 1 ].bounds.vMin, perEye[ 1 ].bounds.uMax, perEye[ 1 ].bounds.vMax );
	layers_.push_back( perEye[ 0 ] );
	layers_.push_back( perEye[ 1 ] );
}

void DirectPresenter::Present( vr::SharedTextureHandle_t syncTexture )
{
	std::lock_guard< std::mutex > hold( lock_ );
	std::vector< SubmitLayerPerEye_t > layers;
	layers.swap( layers_ );
	if ( !ok_ ) { DiagnosticLog( "present skipped: presenter not initialized" ); return; }
	if ( layers.empty() ) DiagnosticLog( "present has no layers: output will be black" );
	else if ( layers.size() % 2 != 0 ) DiagnosticLog( "present has odd layer count=%zu", layers.size() );

	// The compositor holds the sync texture's keyed mutex until its layer textures are finished.
	ID3D11Texture2D *sync = nullptr;
	IDXGIKeyedMutex *mutex = nullptr;
	HRESULT syncHr = E_FAIL;
	if ( syncTexture )
	{
		ID3D11Device1 *device1 = nullptr;
		if ( SUCCEEDED( dev_->QueryInterface( __uuidof( ID3D11Device1 ), (void **)&device1 ) ) )
		{
			syncHr = device1->OpenSharedResource1( (HANDLE)syncTexture, __uuidof( ID3D11Texture2D ), (void **)&sync );
			device1->Release();
		}
		if ( FAILED( syncHr ) ) syncHr = dev_->OpenSharedResource( (HANDLE)syncTexture, __uuidof( ID3D11Texture2D ), (void **)&sync );
	}
	if ( SUCCEEDED( syncHr ) && sync )
		sync->QueryInterface( __uuidof( IDXGIKeyedMutex ), (void **)&mutex );
	if ( mutex && mutex->AcquireSync( 0, 100 ) != S_OK ) { DiagnosticLog( "present skipped: sync texture AcquireSync failed" ); Release( mutex ); Release( sync ); return; }

	if ( half_ || late_draw_s_ > 0 )
	{
		// Copy the finished eye views to our own textures; VsyncLoop shows them on every vblank.
		held_.resize( layers.size() );
		for ( size_t k = 0; k < layers.size(); k++ )
		{
			ID3D11ShaderResourceView *v = Srv( layers[ k ].hTexture );
			if ( !v ) continue;
			ID3D11Resource *src = nullptr; v->GetResource( &src );
			D3D11_TEXTURE2D_DESC d; ( (ID3D11Texture2D *)src )->GetDesc( &d );
			Held &h = held_[ k ];
			if ( !h.tex || h.desc.Width != d.Width || h.desc.Height != d.Height || h.desc.Format != d.Format )
			{
				Release( h.srv ); Release( h.tex );
				D3D11_TEXTURE2D_DESC c = d; c.MiscFlags = 0; c.BindFlags = D3D11_BIND_SHADER_RESOURCE; c.CPUAccessFlags = 0; c.Usage = D3D11_USAGE_DEFAULT;
				if ( SUCCEEDED( dev_->CreateTexture2D( &c, nullptr, &h.tex ) ) )
				{
					D3D11_SHADER_RESOURCE_VIEW_DESC sv; v->GetDesc( &sv );
					dev_->CreateShaderResourceView( h.tex, &sv, &h.srv );
				}
				h.desc = d;
			}
			if ( h.tex ) ctx_->CopyResource( h.tex, src );
			src->Release();
		}
		held_layers_ = layers;
		if ( mutex ) mutex->ReleaseSync( 0 );
		Release( mutex ); Release( sync );
		return;
	}
	std::vector< ID3D11ShaderResourceView * > srv( layers.size() );
	for ( size_t k = 0; k < layers.size(); k++ ) srv[ k ] = Srv( layers[ k ].hTexture );
	Draw( layers, srv );
	if ( mutex ) mutex->ReleaseSync( 0 );
	Release( mutex ); Release( sync );
	PresentFrame();
}

void DirectPresenter::PresentFrame()
{
	const unsigned attempt = ++present_attempts_;
	const bool sample = attempt == 1 || attempt % 120 == 0;
	LARGE_INTEGER start{}, end{};
	if ( sample ) QueryPerformanceCounter( &start );
	const HRESULT result = swap_->Present( 1, 0 );
	if ( FAILED( result ) ) DiagnosticLog( "present failed attempt=%u hr=0x%08X", attempt, result );
	if ( sample && qpf_.QuadPart > 0 )
	{
		QueryPerformanceCounter( &end );
		const double elapsed_ms = 1000.0 * ( end.QuadPart - start.QuadPart ) / qpf_.QuadPart;
		DriverLog( "direct: present %u took %.2f ms, target period %.2f ms, DXGI 0x%08lX",
			attempt, elapsed_ms, period_s_ * 1000.0, static_cast<unsigned long>( result ) );
	}
}

void DirectPresenter::Draw( const std::vector< SubmitLayerPerEye_t > &layers, const std::vector< ID3D11ShaderResourceView * > &srv )
{
	// When each row lights: next vblank + photon delay, then one line time per row.
	LARGE_INTEGER now;
	QueryPerformanceCounter( &now );
	double to_vblank = 0.5 * period_s_;
	DXGI_FRAME_STATISTICS st{};
	if ( SUCCEEDED( swap_->GetFrameStatistics( &st ) ) && st.SyncQPCTime.QuadPart )
	{
		const double period = period_s_, since = double( now.QuadPart - st.SyncQPCTime.QuadPart ) / qpf_.QuadPart;
		to_vblank = period - std::fmod( since, period );
	}
	// photon.txt (ms, in the driver folder) overrides the aim time live, read twice a second, for tuning wobble.
	static ULONGLONG last_read = 0;
	if ( GetTickCount64() - last_read > 500 )
	{
		last_read = GetTickCount64();
		double ms;
		if ( world::ReadLiveFile( "photon.txt", ms ) && ms > -20 && ms < 40 && std::fabs( ms / 1000 - photon_s_ ) > 1e-6 ) { photon_s_ = ms / 1000; DriverLog( "direct: aim time %.1f ms", ms ); }
	}
	// Timing log every 2 s: refreshes vs frames we presented, and how much time was left before the vblank.
	{
		static ULONGLONG last_log = 0;
		static UINT last_sync = 0, last_present = 0, draws = 0;
		static double min_left = 1, sum_left = 0;
		draws++; min_left = std::min( min_left, to_vblank ); sum_left += to_vblank;
		if ( GetTickCount64() - last_log > 2000 )
		{
			if ( last_log && st.SyncRefreshCount )
				DriverLog( "direct: timing %u refreshes, %u presents, %u draws, time left to vblank avg %.2f min %.2f ms",
					st.SyncRefreshCount - last_sync, st.PresentCount - last_present, draws, 1000 * sum_left / draws, 1000 * min_left );
			last_log = GetTickCount64(); last_sync = st.SyncRefreshCount; last_present = st.PresentCount; draws = 0; min_left = 1; sum_left = 0;
		}
	}
	float q0[ 4 ], q1[ 4 ];
	head_( to_vblank + photon_s_, q0 );
	head_( to_vblank + photon_s_ + height_ * line_s_, q1 );

	ctx_->OMSetRenderTargets( 1, &rtv_, nullptr );
	D3D11_VIEWPORT vp{ 0, 0, (float)width_, (float)height_, 0, 1 };
	ctx_->RSSetViewports( 1, &vp );
	const float black[ 4 ] = { 0, 0, 0, 1 };
	ctx_->ClearRenderTargetView( rtv_, black );
	ctx_->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
	ctx_->VSSetShader( vs_, nullptr, 0 );
	ctx_->PSSetShader( ps_, nullptr, 0 );
	ctx_->PSSetSamplers( 0, 1, &samp_ );
	ctx_->PSSetShaderResources( 0, 3, lut_ );
	for ( size_t l = 0; l + 1 < layers.size(); l += 2 )
	{
		ID3D11ShaderResourceView *eyes[ 2 ] = { srv[ l ], srv[ l + 1 ] };
		if ( !eyes[ 0 ] || !eyes[ 1 ] ) { DiagnosticLog( "draw skipped layer=%zu left=%d right=%d total_layers=%zu", l / 2, eyes[ 0 ] ? 1 : 0, eyes[ 1 ] ? 1 : 0, layers.size() / 2 ); continue; }
		D3D11_MAPPED_SUBRESOURCE m;
		if ( FAILED( ctx_->Map( cb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m ) ) ) continue;
		float *c = (float *)m.pData;
		memset( c, 0, 16 * 16 );
		for ( int e = 0; e < 2; e++ )
		{
			const auto &L = layers[ l + e ];
			const float b[ 4 ] = { L.bounds.uMin, L.bounds.vMin, L.bounds.uMax, L.bounds.vMax };
			memcpy( c + e * 4, b, 16 );
			memcpy( c + 8 + e * 4, fov_[ e ], 16 );
			for ( int r = 0; r < 3; r++ )
				for ( int k = 0; k < 3; k++ ) c[ 16 + ( e * 3 + r ) * 4 + k ] = L.mHmdPose.m[ k ][ r ];
		}
		const float qa[ 4 ] = { q0[ 1 ], q0[ 2 ], q0[ 3 ], q0[ 0 ] }, qb[ 4 ] = { q1[ 1 ], q1[ 2 ], q1[ 3 ], q1[ 0 ] };
		memcpy( c + 40, qa, 16 );
		memcpy( c + 44, qb, 16 );
		c[ 48 ] = (float)width_; c[ 49 ] = (float)height_; c[ 50 ] = rolling_ ? 1.f : 0.f; c[ 51 ] = auto_hdr_; c[ 52 ] = sharpen_; c[ 53 ] = top_lock_; c[ 54 ] = no_warp_ ? 1.f : 0.f; c[ 56 ] = row_shift_rows_; c[ 57 ] = frame_lines_; c[ 58 ] = edge_soft_; c[ 59 ] = edge_soft_deg_; c[ 60 ] = edge_mask_grid_; c[ 61 ] = std::tan( edge_mask_deg_ * 3.14159265f / 180.f ); c[ 62 ] = edge_far_tan_;
		ctx_->Unmap( cb_, 0 );
		ctx_->PSSetConstantBuffers( 0, 1, &cb_ );
		ctx_->PSSetShaderResources( 3, 2, eyes );
		ctx_->OMSetBlendState( l == 0 ? nullptr : blend_, nullptr, 0xffffffff );
		ctx_->Draw( 3, 0 );
	}
	ID3D11ShaderResourceView *none[ 5 ] = {};
	ctx_->PSSetShaderResources( 0, 5, none );
}

// half_rate: show the newest copied frame on every vblank, re-aimed at the head pose for that vblank.
void DirectPresenter::VsyncLoop()
{
	while ( running_ )
	{
		output_->WaitForVBlank();   // one pass per refresh, even when Present returns at once
		// late_draw: wait here, on our own thread, until this long before the vblank, so the head pose used
		// for the final turn is fresh and the game is never held up.
		if ( late_draw_s_ > 0 )
		{
			DXGI_FRAME_STATISTICS st{};
			LARGE_INTEGER now;
			QueryPerformanceCounter( &now );
			if ( SUCCEEDED( swap_->GetFrameStatistics( &st ) ) && st.SyncQPCTime.QuadPart )
			{
				const double since = double( now.QuadPart - st.SyncQPCTime.QuadPart ) / qpf_.QuadPart;
				const double wait = ( period_s_ - std::fmod( since, period_s_ ) ) - late_draw_s_;
				static HANDLE timer = CreateWaitableTimerExW( nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS );
				if ( wait > 0 && wait < period_s_ && timer )
				{
					LARGE_INTEGER due;
					due.QuadPart = -(LONGLONG)( wait * 1e7 );
					if ( SetWaitableTimer( timer, &due, 0, nullptr, nullptr, FALSE ) ) WaitForSingleObject( timer, 50 );
				}
			}
		}
		{
			std::lock_guard< std::mutex > hold( lock_ );
			if ( !held_layers_.empty() )
			{
				std::vector< ID3D11ShaderResourceView * > srv( held_.size() );
				for ( size_t k = 0; k < held_.size(); k++ ) srv[ k ] = held_[ k ].srv;
				Draw( held_layers_, srv );
			}
		}
		PresentFrame();   // blocks until the vblank (one frame in flight)
	}
}

void DirectPresenter::PostPresent( const Throttling_t * )
{
	if ( !ok_ ) return;
	output_->WaitForVBlank();
	if ( half_ ) output_->WaitForVBlank();   // the game gets every second vblank; VsyncLoop fills the other
	vr::VRServerDriverHost()->VsyncEvent( 0.0 );
}
