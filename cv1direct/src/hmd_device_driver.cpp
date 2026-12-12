#include <cstring>
#include <cmath>
// Rift CV1 driver, adapted from Valve's simplehmd sample.
// SteamVR's own compositor drives the Rift panel in direct mode, so frames do not pass
// through the Oculus compositor. Head tracking is still read from the Oculus runtime.
#include "hmd_device_driver.h"
#include "world_offset.h"
#include <mmsystem.h> // timeBeginPeriod
#pragma comment( lib, "winmm.lib" )
#include <dxgi.h> // graphics card name for the auto hidden area
#pragma comment( lib, "dxgi.lib" )

#include "driverlog.h"
#include <algorithm>
#include <cmath>
#include <string.h>

static const char *my_hmd_main_settings_section = "driver_cv1-bindings";
static const char *my_hmd_display_settings_section = "cv1-bindings_display";

// EDID manufacturer bytes 3E D2 ("OVR") and product 04 00, as read from this headset.
// SteamVR matches these against the GPU's direct-mode display list.
static const int32_t k_rift_edid_vendor = 0xD23E;
static const int32_t k_rift_edid_product = 0x0004;

// The dll sits in <driver>/bin/win64, the resources in <driver>/resources.
std::string Cv1ResourcePath( const char *name )
{
	char path[ MAX_PATH ] = "";
	HMODULE self = nullptr;
	GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Cv1ResourcePath, &self );
	GetModuleFileNameA( self, path, sizeof( path ) );
	std::string p = path;
	for ( int up = 0; up < 3; up++ ) p.erase( p.find_last_of( "\\/" ) );
	return p + "\\resources\\" + name;
}

// Reads the table written by timing/calib. Leaves the table empty (curve fallback) on any mismatch.
static void LoadDistortionTable( MyHMDDisplayDriverConfiguration &config )
{
	const std::string path = Cv1ResourcePath( "distortion_table.txt" );
	FILE *f = fopen( path.c_str(), "r" );
	if ( !f ) { DriverLog( "no measured lens table at %s, using the built-in curve", path.c_str() ); return; }
	int version = 0, grid = 0;
	bool ok = fscanf( f, "cv1direct-distortion %d %d", &version, &grid ) == 2 && version == 1 && grid >= 2 && grid <= 257;
	// The table is only valid for the field of view it was written for, so that FOV is the one we render.
	ovrmin::FovPort fov[ 2 ];
	for ( int e = 0; ok && e < 2; e++ )
	{
		int eye;
		ok = fscanf( f, " fov %d %f %f %f %f", &eye, &fov[ e ].UpTan, &fov[ e ].DownTan, &fov[ e ].LeftTan, &fov[ e ].RightTan ) == 5
			&& fov[ e ].UpTan > 0.3f && fov[ e ].DownTan > 0.3f && fov[ e ].LeftTan > 0.3f && fov[ e ].RightTan > 0.3f;
	}
	std::vector< float > table( ok ? 2 * 3 * grid * grid * 2 : 0 );
	for ( float &v : table ) ok = ok && fscanf( f, "%f", &v ) == 1;
	fclose( f );
	if ( !ok ) { DriverLog( "lens table %s is malformed, using the built-in curve", path.c_str() ); return; }
	// A wider view over the same pixels would look softer: grow the render target to keep pixels per degree.
	const ovrmin::FovPort &was = config.fov[ 0 ];
	config.render_width = (int32_t)( config.render_width * ( fov[ 0 ].LeftTan + fov[ 0 ].RightTan ) / ( was.LeftTan + was.RightTan ) );
	config.render_height = (int32_t)( config.render_height * ( fov[ 0 ].UpTan + fov[ 0 ].DownTan ) / ( was.UpTan + was.DownTan ) );
	config.fov[ 0 ] = fov[ 0 ];
	config.fov[ 1 ] = fov[ 1 ];
	config.table = std::move( table );
	config.table_grid = grid;
	DriverLog( "using measured lens table, %d x %d nodes per eye, fov up %.3f down %.3f outer %.3f inner %.3f, render %d x %d", grid, grid,
		fov[ 0 ].UpTan, fov[ 0 ].DownTan, fov[ 0 ].LeftTan, fov[ 0 ].RightTan, config.render_width, config.render_height );
}

// Tells SteamVR which parts of each eye's render target never reach the panel, so games can skip
// shading them. With a widened FOV that is a large share: the panel only fills a pincushion shape.
// hidden_area_rim -2 (Auto): corner cut picked from the graphics card's name. Weaker cards hide more of the
// outer view to save GPU time; strong or unknown cards hide only what the lens cannot show.
// shortcut: name list, not a benchmark; add new card names here when they come out.
static float AutoRim()
{
	IDXGIFactory1 *factory = nullptr;
	if ( FAILED( CreateDXGIFactory1( __uuidof( IDXGIFactory1 ), (void **)&factory ) ) ) return 0.f;
	DXGI_ADAPTER_DESC1 best{};
	IDXGIAdapter1 *adapter = nullptr;
	for ( UINT i = 0; factory->EnumAdapters1( i, &adapter ) != DXGI_ERROR_NOT_FOUND; i++ )
	{
		DXGI_ADAPTER_DESC1 d{};
		adapter->GetDesc1( &d );
		adapter->Release();
		// The card with the most video memory is the one driving the headset; skip software adapters.
		if ( !( d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) && d.DedicatedVideoMemory > best.DedicatedVideoMemory ) best = d;
	}
	factory->Release();
	static const wchar_t *low[] = { L"3050", L"1650", L"1660", L"1060", L"1050", L"RX 580", L"RX 570", L"6500", L"6400", L"A380" };
	static const wchar_t *mid[] = { L"3060", L"2060", L"2070", L"1070", L"1080", L"4060", L"6600", L"7600", L"A750", L"A770" };
	float rim = 0.f;
	for ( const wchar_t *n : mid ) if ( wcsstr( best.Description, n ) ) rim = 0.85f;
	for ( const wchar_t *n : low ) if ( wcsstr( best.Description, n ) ) rim = 0.65f;
	DriverLog( "hidden area auto: graphics card \"%ls\", corner cut %.2f", best.Description, rim );
	return rim;
}

// Call after the headset is activated (the meshes are stored as its properties).
static void SetHiddenAreas( const MyHMDDisplayDriverConfiguration &config, MyHMDDisplayComponent &display )
{
	const int kEdgeMaskGrid = (int)std::min( 1024.0, std::max( 128.0, world::Number( "edge_mask_grid", 512 ) ) );   // edge_mask checker cells per eye side; keep equal to the compositor's
	if ( config.table.empty() ) return;
	const int g = config.table_grid, N = 48; // N x N cells over the render target
	// Corner cut, the driver's stand-in for foveated rendering: also hide cells farther out than this
	// from the view centre, where 1.0 is an ellipse touching the middle of each edge and 1.41 the corners.
	// 0 = hide only what the panel cannot show. Flat projections spend most pixels per degree out there.
	float rim = vr::VRSettings()->GetFloat( "driver_cv1-bindings", "hidden_area_rim" );
	// hidden_area_percent 1-100 (menu slider): hide exactly that share of the render target, overriding rim.
	// 0 = use hidden_area_rim (the friend default -2 = Auto by graphics card).
	// The live file (menu slider while SteamVR runs) wins over the settings value.
	const double percent = std::min( 100.0, std::max( 0.0, world::g_skip >= 0 ? world::g_skip.load() : world::Number( "hidden_area_percent", 0 ) ) );
	if ( percent > 0 ) rim = 0.f;
	else if ( rim < -1.5f ) rim = AutoRim();
	// The lens table has v running down; SteamVR's mesh has v running up unless this is set.
	const bool v_down = vr::VRSettings()->GetBool( "driver_cv1-bindings", "hidden_area_v_down" );
	if ( rim < 0.f ) { DriverLog( "hidden area mesh off" ); return; } // negative rim = no mesh at all
	for ( int e = 0; e < 2; e++ )
	{
		// A cell is visible if any piece of the lens map (any colour) samples from it, plus one cell of margin
		// for reprojection and filtering. Rows here follow the lens table (row 0 = top).
		static bool visible[ N ][ N ];
		memset( visible, 0, sizeof( visible ) );
		// With black strips (above 110 Hz) part of the panel is sent black, so the picture it would have
		// shown is never needed. Ask the real distortion function which texture cells the lit points sample.
		const bool strips = config.black_strips && config.frame_wrap > 0.f && config.frame_wrap < 1.f;
		if ( strips )
		{
			const int S = 192;
			for ( int a = 0; a <= S; a++ ) for ( int b = 0; b <= S; b++ )
			{
				const vr::DistortionCoordinates_t d = display.ComputeDistortion( e == 0 ? vr::Eye_Left : vr::Eye_Right, b / float( S ), a / float( S ) );
				const float *ch[ 3 ] = { d.rfRed, d.rfGreen, d.rfBlue };
				for ( int c = 0; c < 3; c++ )
				{
					if ( ch[ c ][ 0 ] < 0.f || ch[ c ][ 0 ] > 1.f || ch[ c ][ 1 ] < 0.f || ch[ c ][ 1 ] > 1.f ) continue;
					const int cx = (int)( ch[ c ][ 0 ] * N ), cy = (int)( ch[ c ][ 1 ] * N );
					for ( int y = std::max( 0, cy - 1 ); y <= std::min( N - 1, cy + 1 ); y++ ) for ( int x = std::max( 0, cx - 1 ); x <= std::min( N - 1, cx + 1 ); x++ ) visible[ y ][ x ] = true;
				}
			}
		}
		else for ( int c = 0; c < 3; c++ ) for ( int j = 0; j + 1 < g; j++ ) for ( int i = 0; i + 1 < g; i++ )
		{
			float lo[ 2 ] = { 9, 9 }, hi[ 2 ] = { -9, -9 };
			for ( int k = 0; k < 4; k++ )
			{
				const float *n = &config.table[ ( ( ( e * 3 + c ) * g + j + k / 2 ) * g + i + k % 2 ) * 2 ];
				for ( int a = 0; a < 2; a++ ) { lo[ a ] = std::min( lo[ a ], n[ a ] ); hi[ a ] = std::max( hi[ a ], n[ a ] ); }
			}
			const int x0 = std::max( 0, (int)std::floor( lo[ 0 ] * N ) - 1 ), x1 = std::min( N - 1, (int)std::floor( hi[ 0 ] * N ) + 1 );
			const int y0 = std::max( 0, (int)std::floor( lo[ 1 ] * N ) - 1 ), y1 = std::min( N - 1, (int)std::floor( hi[ 1 ] * N ) + 1 );
			for ( int y = y0; y <= y1; y++ ) for ( int x = x0; x <= x1; x++ ) visible[ y ][ x ] = true;
		}

		const auto &fov = config.fov[ e ];
		int unseen = 0, would[ 3 ] = {}; // would: cells a rim of 1.0 / 1.1 / 1.2 hides, for the log
		static std::pair< float, int > order[ N * N ];
		for ( int y = 0; y < N; y++ ) for ( int x = 0; x < N; x++ )
		{
			if ( !visible[ y ][ x ] ) unseen++;
			const float tx = ( x + 0.5f ) / N * ( fov.LeftTan + fov.RightTan ) - fov.LeftTan;
			const float ty = ( y + 0.5f ) / N * ( fov.UpTan + fov.DownTan ) - fov.UpTan;
			const float r = std::hypot( tx / ( tx < 0 ? fov.LeftTan : fov.RightTan ), ty / ( ty < 0 ? fov.UpTan : fov.DownTan ) );
			for ( int k = 0; k < 3; k++ ) if ( !visible[ y ][ x ] || r > 1.0f + 0.1f * k ) would[ k ]++;
			if ( rim > 0.f && r > rim ) visible[ y ][ x ] = false;
			order[ y * N + x ] = { visible[ y ][ x ] ? r : 100.f + r, y * N + x }; // never-lit cells rank first, then outermost
		}
		if ( percent > 0 )
		{
			// Hide the top `percent` cells: everything the lens never shows first, then the view from the outside in.
			const int count = (int)std::lround( percent / 100.0 * N * N );
			std::sort( order, order + N * N, []( const std::pair< float, int > &a, const std::pair< float, int > &b ) { return a.first > b.first; } );
			for ( int i = 0; i < N * N; i++ ) visible[ order[ i ].second / N ][ order[ i ].second % N ] = i >= count;
		}

		std::vector< vr::HmdVector2_t > mesh[ 2 ]; // 0 = hidden triangles, 1 = visible triangles
		int hidden = 0;
		for ( int y = 0; y < N; y++ )
		{
			const bool *row = visible[ v_down ? y : N - 1 - y ];
			for ( int x = 0; x < N; )
			{
				const bool hide = !row[ x ];
				int end = x;
				while ( end < N && !row[ end ] == hide ) end++;
				if ( hide ) hidden += end - x;
				// One rectangle per run of equal cells, as two triangles.
				const float u0 = x / float( N ), u1 = end / float( N ), v0 = y / float( N ), v1 = ( y + 1 ) / float( N );
				const vr::HmdVector2_t quad[ 6 ] = { { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v0 }, { u1, v1 }, { u0, v1 } };
				mesh[ hide ? 0 : 1 ].insert( mesh[ hide ? 0 : 1 ].end(), quad, quad + 6 );
				x = end;
			}
		}
		// edge_mask (radial density mask): beyond edge_mask_deg from straight ahead, hide every other cell of a
		// fine checkerboard, so games that use this mask draw only half the pixels out there. The compositor
		// rebuilds the hidden cells from their neighbours (same grid and angle in direct_present.cpp).
		int ring = 0;
		if ( world::Number( "edge_mask", 0 ) != 0 && ( world::Number( "driver_direct", 0 ) != 0 || world::Number( "edge_mask_steamvr", 0 ) != 0 ) )
		{
			const int M = kEdgeMaskGrid;
			const double start = std::tan( world::Number( "edge_mask_deg", 42 ) * 3.14159265358979 / 180.0 );
			const double far_start = world::Number( "edge_mask", 0 ) >= 2 ? std::tan( world::Number( "edge_far_deg", 52 ) * 3.14159265358979 / 180.0 ) : 1e9;
			for ( int ty = 0; ty < M; ty++ )   // texture rows, 0 = top
			{
				const float vy = fov.UpTan - ( ty + 0.5f ) / M * ( fov.UpTan + fov.DownTan );
				const int my = v_down ? ty : M - 1 - ty;
				int run = -1;   // first cell of the current hidden run, merged into one quad
				for ( int tx = 0; tx <= M; tx++ )
				{
					bool hide = false;
					if ( tx < M && visible[ ty * N / M ][ tx * N / M ] )   // else already fully hidden
					{
						const float vx = ( tx + 0.5f ) / M * ( fov.LeftTan + fov.RightTan ) - fov.LeftTan;
						const float r = std::hypot( vx, vy );
						// checkerboard: (tx + ty) even is skipped; edge_mask 2 also skips odd rows beyond the far angle
						hide = r >= start && ( ( ( tx + ty ) & 1 ) == 0 || ( r >= far_start && ( ty & 1 ) ) );
					}
					if ( hide ) { if ( run < 0 ) run = tx; ring++; continue; }
					if ( run < 0 ) continue;
					const float u0 = run / float( M ), u1 = tx / float( M ), v0 = my / float( M ), v1 = ( my + 1 ) / float( M );
					const vr::HmdVector2_t quad[ 6 ] = { { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v0 }, { u1, v1 }, { u0, v1 } };
					mesh[ 0 ].insert( mesh[ 0 ].end(), quad, quad + 6 );
					run = -1;
				}
			}
			DriverLog( "eye %d edge mask: %d checker cells hidden beyond %.0f degrees (grid %d)", e, ring, world::Number( "edge_mask_deg", 42 ), M );
		}
		const vr::EVREye eye = e == 0 ? vr::Eye_Left : vr::Eye_Right;
		vr::VRHiddenArea()->SetHiddenArea( eye, vr::k_eHiddenAreaMesh_Standard, mesh[ 0 ].data(), (uint32_t)mesh[ 0 ].size() );
		vr::VRHiddenArea()->SetHiddenArea( eye, vr::k_eHiddenAreaMesh_Inverse, mesh[ 1 ].data(), (uint32_t)mesh[ 1 ].size() );
		const int all = N * N;
		DriverLog( "eye %d hidden area %d%% of the render target (rim %.2f, v %s); never lit %d%%; a rim of 1.0 / 1.1 / 1.2 would hide %d%% / %d%% / %d%%",
			e, hidden * 100 / all, rim, v_down ? "down" : "up", unseen * 100 / all, would[ 0 ] * 100 / all, would[ 1 ] * 100 / all, would[ 2 ] * 100 / all );
		if ( e == 0 )
		{
			// For the menu's "Recommended" Skip edges: never-lit share and the view it belongs to (up down outer inner),
			// kept next to the driver because SteamVR's log is replaced at every start.
			HMODULE self = nullptr;
			GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&SetHiddenAreas, &self );
			char path[ MAX_PATH ] = "";
			GetModuleFileNameA( self, path, MAX_PATH );
			const std::string dll = path;
			if ( FILE *f = fopen( ( dll.substr( 0, dll.find_last_of( "\\/" ) ) + "/../../never_lit.txt" ).c_str(), "w" ) )
			{
				fprintf( f, "%d %.4f %.4f %.4f %.4f\n", unseen * 100 / all, fov.UpTan, fov.DownTan, fov.LeftTan, fov.RightTan );
				fclose( f );
			}
		}
	}
}
MyHMDControllerDeviceDriver::MyHMDControllerDeviceDriver()
{
	is_active_ = false;

	char model_number[ 1024 ];
	vr::VRSettings()->GetString( my_hmd_main_settings_section, "model_number", model_number, sizeof( model_number ) );
	my_hmd_model_number_ = model_number;

	char serial_number[ 1024 ];
	vr::VRSettings()->GetString( my_hmd_main_settings_section, "serial_number", serial_number, sizeof( serial_number ) );
	my_hmd_serial_number_ = serial_number;

	angular_velocity_mode_ = vr::VRSettings()->GetInt32( my_hmd_main_settings_section, "angular_velocity_mode" );

	MyHMDDisplayDriverConfiguration display_configuration{};
	display_configuration.window_x = vr::VRSettings()->GetInt32( my_hmd_display_settings_section, "window_x" );
	display_configuration.window_y = vr::VRSettings()->GetInt32( my_hmd_display_settings_section, "window_y" );
	display_configuration.window_width = vr::VRSettings()->GetInt32( my_hmd_display_settings_section, "window_width" );
	display_configuration.window_height = vr::VRSettings()->GetInt32( my_hmd_display_settings_section, "window_height" );
	display_configuration.render_width = vr::VRSettings()->GetInt32( my_hmd_display_settings_section, "render_width" );
	display_configuration.render_height = vr::VRSettings()->GetInt32( my_hmd_display_settings_section, "render_height" );

	static const char *k_names[ 4 ] = { "distortion_k0", "distortion_k1", "distortion_k2", "distortion_k3" };
	for ( int i = 0; i < 4; i++ )
		display_configuration.distortion_k[ i ] = vr::VRSettings()->GetFloat( my_hmd_display_settings_section, k_names[ i ] );
	display_configuration.aberration[ 0 ] = vr::VRSettings()->GetFloat( my_hmd_display_settings_section, "aberration_red" );
	display_configuration.aberration[ 1 ] = 1.0f;
	display_configuration.aberration[ 2 ] = vr::VRSettings()->GetFloat( my_hmd_display_settings_section, "aberration_blue" );
	const float configured_hz = vr::VRSettings()->GetFloat( my_hmd_display_settings_section, "display_frequency" );
	const bool above_110 = configured_hz > 110.5f;
	const bool legacy_110 = configured_hz >= 109.5f && configured_hz <= 110.5f;

	// Above 90 Hz (EDID override) there are fewer blank lines between the sync pulse and the picture than
	// the stock 222. Working theory: the panel starts taking rows 222 lines after the sync pulse whatever
	// it is sent, so the first rows are lost, the rest land that many rows too high and the bottom of the
	// panel stays dark. row_shift = how many rows too high; the lens map is moved to match. 0 = off.
	display_configuration.row_shift = (float)( std::min( std::max( world::Number( "row_shift", 0 ), -400.0 ), 400.0 ) / 1200.0 );
	display_configuration.row_scale = std::min( std::max( display_configuration.window_height, 600 ), 4095 ) / 1200.f;
	display_configuration.black_strips = above_110 && world::Number( "black_strips", 1 ) != 0;
	display_configuration.black_below_line = above_110 && world::Number( "black_below_line", 0 ) != 0;
	display_configuration.color_fringe = (float)std::min( 2.0, std::max( 0.0, world::Number( "color_fringe", 100 ) / 100.0 ) );
	display_configuration.lens_scale = (float)std::min( 1.15, std::max( 0.85, world::Number( "lens_scale", 100 ) / 100.0 ) );
	display_configuration.lens_shift_x = (float)( std::min( 50.0, std::max( -50.0, world::Number( "lens_shift_x", 0 ) ) ) / 1000.0 );
	display_configuration.lens_shift_y = (float)( std::min( 50.0, std::max( -50.0, world::Number( "lens_shift_y", 0 ) ) ) / 1000.0 );
	display_configuration.line_band = above_110 ? (float)( std::min( std::max( world::Number( "line_band", 0 ), 0.0 ), 200.0 ) / std::max( 600, display_configuration.window_height ) ) : 0.0f;
	display_configuration.edge_squeeze = above_110 ? (float)std::min( std::max( world::Number( "edge_squeeze", 0 ), 0.0 ), 1.0 ) : 0.0f;
	display_configuration.squeeze_shape = (float)std::min( std::max( world::Number( "squeeze_shape", 3 ), 1.0 ), 3.0 );
	display_configuration.frame_wrap = ( above_110 || legacy_110 ) ? (float)( std::min( std::max( world::Number( "frame_lines", 0 ), 0.0 ), 1500.0 ) / 1200.0 ) : 0.0f;
	DriverLog( "lens map moved by %.0f rows, picture %d rows tall, %.0f lines per frame, black strips %d, squeeze %.2f", display_configuration.row_shift * 1200, display_configuration.window_height, display_configuration.frame_wrap * 1200, (int)display_configuration.black_strips, display_configuration.edge_squeeze );

	// The black strips above 110 Hz have flat inner edges. 1 rounds them into a full oval per eye, 0 = flat.
	display_configuration.edge_curve = above_110 ? (float)std::min( std::max( world::Number( "edge_curve", 0 ), 0.0 ), 1.0 ) : 0.0f;
	display_configuration.edge_power = (float)std::min( std::max( world::Number( "edge_power", 2 ), 1.0 ), 8.0 );
	DriverLog( "strip edges rounded, strength %.2f", display_configuration.edge_curve );

	// Above about 92 Hz the panel's bottom rows get no signal and keep whatever was last written there.
	// Running briefly at a rate where they still get data, with this many bottom rows sent black,
	// leaves black in them for the faster rate.
	display_configuration.blank_bottom = above_110 ? (float)( std::min( std::max( world::Number( "blank_bottom", 0 ), 0.0 ), 400.0 ) / 1200.0 ) : 0.0f;
	DriverLog( "bottom %.0f rows sent black", display_configuration.blank_bottom * 1200 );

	// Symmetric 90 degree fallback, replaced by the headset's own values when the runtime answers.
	for ( auto &f : display_configuration.fov ) f = { 1.0f, 1.0f, 1.0f, 1.0f };

	// SteamVR is often started before the Oculus service is ready: keep trying for a while.
	// shortcut: this holds up SteamVR's start when Oculus is absent; connecting later instead would mean
	// adding the controllers and eye spacing after start-up. SteamVR's watchdog kills a driver that
	// takes more than about 20 s to load (and then blocks it), so the wait stops at 12 s.
	const char *err = ovr_.Open();
	for ( int tries = 0; err && tries < 11; tries++ )
	{
		ovr_.Close();
		Sleep( 1000 );
		err = ovr_.Open();
	}
	if ( err )
	{
		DriverLog( "no head tracking, Oculus runtime not usable: %s", err );
		ovr_.Close();
	}
	else
	{
		has_tracking_ = true;
		display_configuration.fov[ 0 ] = ovr_.Desc().DefaultEyeFov[ 0 ];
		display_configuration.fov[ 1 ] = ovr_.Desc().DefaultEyeFov[ 1 ];
		DriverLog( "tracking from Oculus runtime, headset '%s' serial %s", ovr_.Desc().ProductName, ovr_.Desc().SerialNumber );
	}

	// The table was measured with the headset's default FOV, so it only fits when that FOV is in use.
	if ( has_tracking_ ) LoadDistortionTable( display_configuration );

	my_display_component_ = std::make_unique< MyHMDDisplayComponent >( display_configuration );
}

MyHMDControllerDeviceDriver::~MyHMDControllerDeviceDriver()
{
	Deactivate();
	if ( has_tracking_ ) ovr_.Close();
}

vr::EVRInitError MyHMDControllerDeviceDriver::Activate( uint32_t unObjectId )
{
	device_index_ = unObjectId;
	is_active_ = true;

	vr::PropertyContainerHandle_t container = vr::VRProperties()->TrackedDeviceToPropertyContainer( device_index_ );

	vr::VRProperties()->SetStringProperty( container, vr::Prop_ModelNumber_String, my_hmd_model_number_.c_str() );
	// Same identity as SteamVR's stock oculus driver: games pick their headset profile from these
	// (Rec Room turned VR off 6 seconds after start when it saw tracking system "cv1direct").
	vr::VRProperties()->SetStringProperty( container, vr::Prop_TrackingSystemName_String, "oculus" );
	SetCv1Icons( container, "cv1_headset", true );
	// Without a universe id SteamVR has no play-space to edit, so floor and centre tools (fpsVR, room setup) do nothing.
	// 30 is the id SteamVR's own oculus driver uses, so its saved room setup carries over.
	vr::VRProperties()->SetUint64Property( container, vr::Prop_CurrentUniverseId_Uint64, 30 );
	vr::VRProperties()->SetStringProperty( container, vr::Prop_ManufacturerName_String, "Oculus" );

	// Eye spacing as set in the Oculus software; SteamVR's own setting only when the runtime gives none.
	float ipd = has_tracking_ ? ovr_.Ipd() : 0.f;
	if ( ipd < 0.05f || ipd > 0.08f ) ipd = vr::VRSettings()->GetFloat( vr::k_pch_SteamVR_Section, vr::k_pch_SteamVR_IPD_Float );
	DriverLog( "eye spacing %.1f mm", ipd * 1000 );
	vr::VRProperties()->SetFloatProperty( container, vr::Prop_UserIpdMeters_Float, ipd );

	// The panel's only mode is 90 Hz; the compositor picks the mode from the GPU's list.
	const float frequency = vr::VRSettings()->GetFloat( my_hmd_display_settings_section, "display_frequency" );
	// predict_extra_ms (settings panel): look further ahead (+) or less far (-) than the measured panel delay.
	const float extra = (float)world::Number( "predict_extra_ms", 0 ) / 1000.f;
	// vsync_to_photons (0.011 s) is measured at 90 Hz. It is NOT scaled with the refresh rate: every rate runs
	// at the stock pixel clock, so the line rate is fixed (about 132,478 lines/s). The panel starts latching
	// 222 lines after vsync, always scans all 1200 rows, then flashes, so the delay to light is the same
	// number of lines, and the same time, at 90 Hz and at 165 Hz.
	const float vsync_to_photons = vr::VRSettings()->GetFloat( my_hmd_display_settings_section, "vsync_to_photons" ) + extra;
	DriverLog( "predicting %.1f ms past vsync (%+.1f ms from the panel option)", vsync_to_photons * 1000, extra * 1000 );
	vr::VRProperties()->SetFloatProperty( container, vr::Prop_DisplayFrequency_Float, frequency );
	vr::VRProperties()->SetFloatProperty( container, vr::Prop_SecondsFromVsyncToPhotons_Float, vsync_to_photons );
	vr::VRProperties()->SetFloatProperty( container, vr::Prop_UserHeadToEyeDepthMeters_Float, 0.f );
	// SteamVR's default warp mesh (49 points) is coarser than the 65-node lens table and smears the row-wrap edge.
	vr::VRProperties()->SetInt32Property( container, vr::Prop_DistortionMeshResolution_Int32, (int32_t)std::min( 513.0, std::max( 49.0, world::Number( "warp_mesh", 129 ) ) ) );

	// Identify the physical panel so the compositor opens it in direct mode.
	vr::VRProperties()->SetInt32Property( container, vr::Prop_EdidVendorID_Int32, k_rift_edid_vendor );
	vr::VRProperties()->SetInt32Property( container, vr::Prop_EdidProductID_Int32, k_rift_edid_product );
	// SteamVR 2.19 keeps this headset in direct mode whatever is reported here (tried true, with
	// steamvr.directMode false): extended mode is not available, so a Windows EDID override never applies.
	vr::VRProperties()->SetBoolProperty( container, vr::Prop_IsOnDesktop_Bool, false );

	DriverLog( "requesting %.3f Hz on EDID vendor 0x%04X product 0x%04X", frequency, k_rift_edid_vendor, k_rift_edid_product );

	world::Load();
	SetHiddenAreas( my_display_component_->Config(), *my_display_component_ );

	// driver_direct (experiment, off by default): show frames ourselves, with rolling_warp turning each row to
	// the head pose of the moment it lights. Needs direct_mode.enable false so the Rift is a Windows monitor.
	if ( has_tracking_ && world::Number( "driver_direct", 0 ) != 0 )
	{
		const MyHMDDisplayDriverConfiguration &c = my_display_component_->Config();
		float fov[ 2 ][ 4 ];
		for ( int e = 0; e < 2; e++ ) { fov[ e ][ 0 ] = c.fov[ e ].LeftTan; fov[ e ][ 1 ] = c.fov[ e ].RightTan; fov[ e ][ 2 ] = c.fov[ e ].UpTan; fov[ e ][ 3 ] = c.fov[ e ].DownTan; }
		MyHMDDisplayComponent *display = my_display_component_.get();
		my_direct_ = std::make_unique< DirectPresenter >( c.window_width, c.window_height,
			[ display ]( vr::EVREye e, float u, float v ) { return display->ComputeDistortion( e, u, v ); },
			[ this ]( double ahead, float *out )
			{
				// Same source as the pose the game renders with: the sample sent to SteamVR (Oculus prediction
				// g_predict_s ahead), then turned on at its angular velocity for the rest, as SteamVR does.
				const ovrmin::PoseStatef h = ovr_.Tracking( world::g_predict_s ).HeadPose;
				const ovrmin::Quatf &s0 = h.ThePose.Orientation;
				const double dt = ahead - world::g_predict_s, wx = h.AngularVelocity.x, wy = h.AngularVelocity.y, wz = h.AngularVelocity.z;
				const double len = std::sqrt( wx * wx + wy * wy + wz * wz ), half_angle = 0.5 * len * dt;
				const double sn = len > 1e-9 ? std::sin( half_angle ) / len : 0.0, cs = std::cos( half_angle );
				const double dx = wx * sn, dy = wy * sn, dz = wz * sn;   // world-frame turn dq, applied as dq * s0
				ovrmin::Quatf q;
				q.w = (float)( cs * s0.w - dx * s0.x - dy * s0.y - dz * s0.z );
				q.x = (float)( cs * s0.x + dx * s0.w + dy * s0.z - dz * s0.y );
				q.y = (float)( cs * s0.y - dx * s0.z + dy * s0.w + dz * s0.x );
				q.z = (float)( cs * s0.z + dx * s0.y - dy * s0.x + dz * s0.w );
				vr::DriverPose_t w{};
				world::Apply( w );
				const vr::HmdQuaternion_t a = w.qWorldFromDriverRotation;   // world = a * head
				out[ 0 ] = (float)( a.w * q.w - a.x * q.x - a.y * q.y - a.z * q.z );
				out[ 1 ] = (float)( a.w * q.x + a.x * q.w + a.y * q.z - a.z * q.y );
				out[ 2 ] = (float)( a.w * q.y - a.x * q.z + a.y * q.w + a.z * q.x );
				out[ 3 ] = (float)( a.w * q.z + a.x * q.y - a.y * q.x + a.z * q.w );
			},
			fov, world::Number( "rolling_warp", 1 ) != 0, world::Number( "direct_photon_ms", 11 ) / 1000.0, 2240.0 / 296.75e6, 1.0 / std::max( 60.f, frequency ) );
		my_direct_->sharpen_ = (float)std::fmin( 1.0, std::fmax( 0.0, world::Number( "sharpen", 0 ) ) );
		my_direct_->half_ = world::Number( "half_rate", 0 ) != 0;
		my_direct_->row_shift_rows_ = c.row_shift * 1200.f;
		my_direct_->frame_lines_ = c.frame_wrap * 1200.f;
		my_direct_->late_draw_s_ = std::fmin( 8.0, std::fmax( 0.0, world::Number( "late_draw_ms", 2.5 ) ) ) / 1000.0;
		my_direct_->edge_soft_ = (float)std::fmin( 1.0, std::fmax( 0.0, world::Number( "edge_soft", 0 ) ) );
		my_direct_->edge_soft_deg_ = (float)std::fmin( 60.0, std::fmax( 5.0, world::Number( "edge_soft_deg", 30 ) ) );
		if ( world::Number( "edge_mask", 0 ) != 0 ) { my_direct_->edge_mask_grid_ = (float)std::min( 1024.0, std::max( 128.0, world::Number( "edge_mask_grid", 512 ) ) ); my_direct_->edge_mask_deg_ = (float)world::Number( "edge_mask_deg", 42 ); }
		if ( world::Number( "edge_mask", 0 ) >= 2 ) my_direct_->edge_far_tan_ = (float)std::tan( world::Number( "edge_far_deg", 52 ) * 3.14159265358979 / 180.0 );
		my_direct_->no_warp_ = world::Number( "timewarp", 1 ) == 0;
		my_direct_->top_lock_ = (float)std::fmin( 1.0, std::fmax( 0.0, world::Number( "top_lock", 0 ) ) );
		my_direct_->auto_hdr_ = (float)std::fmin( 1.0, std::fmax( 0.0, world::Number( "auto_hdr", 0 ) ) );
		vr::VRProperties()->SetBoolProperty( container, vr::Prop_DriverDirectModeSendsVsyncEvents_Bool, true );
		DriverLog( "driver direct mode on, rolling warp %d", (int)( world::Number( "rolling_warp", 1 ) != 0 ) );
	}

	my_pose_update_thread_ = std::thread( &MyHMDControllerDeviceDriver::MyPoseUpdateThread, this );

	return vr::VRInitError_None;
}

void *MyHMDControllerDeviceDriver::GetComponent( const char *pchComponentNameAndVersion )
{
	if ( strcmp( pchComponentNameAndVersion, vr::IVRDisplayComponent_Version ) == 0 )
	{
		return my_display_component_.get();
	}
	if ( my_direct_ && strcmp( pchComponentNameAndVersion, vr::IVRDriverDirectModeComponent_Version ) == 0 )
		return my_direct_.get();

	return nullptr;
}

void MyHMDControllerDeviceDriver::DebugRequest( const char *pchRequest, char *pchResponseBuffer, uint32_t unResponseBufferSize )
{
	if ( unResponseBufferSize >= 1 )
		pchResponseBuffer[ 0 ] = 0;
}

vr::DriverPose_t MyHMDControllerDeviceDriver::GetPose()
{
	vr::DriverPose_t pose = { 0 };

	pose.qWorldFromDriverRotation.w = 1.f;
	world::Apply( pose );
	pose.qDriverFromHeadRotation.w = 1.f;
	pose.qRotation.w = 1.f;
	pose.poseIsValid = true;
	pose.deviceIsConnected = true;
	pose.result = vr::TrackingResult_Running_OK;

	if ( !has_tracking_ )
	{
		// Fixed pose at standing eye height.
		pose.vecPosition[ 1 ] = 1.6f;
		return pose;
	}

	// Oculus and OpenVR share the same axes (right-handed, +Y up, -Z forward, metres).
	// oculus_predict_ms: the Oculus runtime (1000 Hz IMU, uses acceleration) predicts this far ahead, and
	// poseTimeOffset tells SteamVR the pose is already that far in the future, so it only extrapolates the rest.
	const double ahead = world::g_predict_s;
	const ovrmin::TrackingState state = ovr_.Tracking( ahead );
	pose.poseTimeOffset = ahead;
	const ovrmin::PoseStatef &head = state.HeadPose;
	const ovrmin::Quatf &q = head.ThePose.Orientation;

	pose.qRotation = { q.w, q.x, q.y, q.z };
	pose.vecPosition[ 0 ] = head.ThePose.Position.x;
	pose.vecPosition[ 1 ] = head.ThePose.Position.y;
	pose.vecPosition[ 2 ] = head.ThePose.Position.z;
	pose.vecVelocity[ 0 ] = head.LinearVelocity.x;
	pose.vecVelocity[ 1 ] = head.LinearVelocity.y;
	pose.vecVelocity[ 2 ] = head.LinearVelocity.z;
	world::Tall( pose, true );

	double wx = head.AngularVelocity.x, wy = head.AngularVelocity.y, wz = head.AngularVelocity.z;
	if ( angular_velocity_mode_ == 1 || angular_velocity_mode_ == 2 )
	{
		// Rotate by q^-1 (mode 1, world to headset) or by q (mode 2, headset to world): v' = v + 2w(u x v) + 2 u x (u x v).
		const double s = angular_velocity_mode_ == 1 ? -1.0 : 1.0, ux = s * q.x, uy = s * q.y, uz = s * q.z;
		const double tx = 2.0 * ( uy * wz - uz * wy ), ty = 2.0 * ( uz * wx - ux * wz ), tz = 2.0 * ( ux * wy - uy * wx );
		const double rx = wx + q.w * tx + ( uy * tz - uz * ty );
		const double ry = wy + q.w * ty + ( uz * tx - ux * tz );
		const double rz = wz + q.w * tz + ( ux * ty - uy * tx );
		wx = rx; wy = ry; wz = rz;
	}
	pose.vecAngularVelocity[ 0 ] = wx;
	pose.vecAngularVelocity[ 1 ] = wy;
	pose.vecAngularVelocity[ 2 ] = wz;

	// Flags of zero mean the runtime session is dead or the headset is not reporting.
	if ( !( state.StatusFlags & ovrmin::Status_OrientationTracked ) )
	{
		if ( !logged_lost_ ) DriverLog( "head tracking lost, runtime status flags 0x%X", state.StatusFlags );
		logged_lost_ = true;
		pose.poseIsValid = false;
		pose.result = vr::TrackingResult_Running_OutOfRange;
	}

	return pose;
}

void MyHMDControllerDeviceDriver::MyPoseUpdateThread()
{
	// High priority: a busy game cannot delay the head pose. 1 ms timer so the 1 ms sleep below is really 1 ms.
	SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST );
	timeBeginPeriod( 1 );
	ULONGLONG rate_since = GetTickCount64();
	int rate_count = 0;
	for ( int tick = 0; is_active_; tick++ )
	{
		if ( ++rate_count, GetTickCount64() - rate_since >= 10000 )
		{
			DriverLog( "head pose sent %d times a second", rate_count / 10 );
			rate_since = GetTickCount64();
			rate_count = 0;
		}
		if ( tick % 200 == 0 )
		{
			angular_velocity_mode_ = vr::VRSettings()->GetInt32( my_hmd_main_settings_section, "angular_velocity_mode" );
			world::g_predict_s = std::min( 20.0, std::max( 0.0, world::Number( "oculus_predict_ms", 0 ) ) ) / 1000.0;
			// Skip edges slider moved while SteamVR runs: send the new mask (games see it when they next start).
			double skip = 0;
			if ( world::ReadLiveFile( "skip.txt", skip ) && skip != world::g_skip )
			{
				const bool first = world::g_skip < 0;
				world::g_skip = skip;
				if ( !first || skip != world::Number( "hidden_area_percent", 0 ) ) SetHiddenAreas( my_display_component_->Config(), *my_display_component_ );
			}
		}
		vr::VRServerDriverHost()->TrackedDevicePoseUpdated( device_index_, GetPose(), sizeof( vr::DriverPose_t ) );
		// 1 ms: a pose about 1000 times a second, as often as the runtime's IMU updates.
		world::SleepOneMs();
	}
	timeEndPeriod( 1 );
}

void MyHMDControllerDeviceDriver::EnterStandby()
{
}

void MyHMDControllerDeviceDriver::Deactivate()
{
	if ( is_active_.exchange( false ) )
	{
		my_pose_update_thread_.join();
	}

	device_index_ = vr::k_unTrackedDeviceIndexInvalid;
}

void MyHMDControllerDeviceDriver::MyRunFrame()
{
}

void MyHMDControllerDeviceDriver::MyProcessEvent( const vr::VREvent_t &vrevent )
{
}

const std::string &MyHMDControllerDeviceDriver::MyGetSerialNumber()
{
	return my_hmd_serial_number_;
}

//-----------------------------------------------------------------------------
// DISPLAY COMPONENT
//-----------------------------------------------------------------------------

MyHMDDisplayComponent::MyHMDDisplayComponent( const MyHMDDisplayDriverConfiguration &config )
	: config_( config )
{
}

// Not a desktop window: the panel is a real display the compositor owns exclusively.
bool MyHMDDisplayComponent::IsDisplayOnDesktop()
{
	return false;
}

bool MyHMDDisplayComponent::IsDisplayRealDisplay()
{
	return true;
}

void MyHMDDisplayComponent::GetRecommendedRenderTargetSize( uint32_t *pnWidth, uint32_t *pnHeight )
{
	*pnWidth = config_.render_width;
	*pnHeight = config_.render_height;
}

// Left eye on the left half of the 2160x1200 panel, right eye on the right half.
void MyHMDDisplayComponent::GetEyeOutputViewport( vr::EVREye eEye, uint32_t *pnX, uint32_t *pnY, uint32_t *pnWidth, uint32_t *pnHeight )
{
	*pnY = 0;
	*pnWidth = config_.window_width / 2;
	*pnHeight = config_.window_height;
	*pnX = ( eEye == vr::Eye_Left ) ? 0 : config_.window_width / 2;
}

void MyHMDDisplayComponent::GetProjectionRaw( vr::EVREye eEye, float *pfLeft, float *pfRight, float *pfTop, float *pfBottom )
{
	const ovrmin::FovPort &f = config_.fov[ eEye == vr::Eye_Left ? 0 : 1 ];
	*pfLeft = -f.LeftTan;
	*pfRight = f.RightTan;
	// SteamVR builds its y-up projection as (bottom+top)/(bottom-top), so "top" is the lower bound:
	// measured with timing/optics, -UpTan/+DownTan here gave a frustum reaching DownTan upward.
	*pfTop = -f.DownTan;
	*pfBottom = f.UpTan;
}

// Maps a point on the panel (u,v in the eye's viewport) to where it samples the rendered image.
// The lens magnifies more toward the edge, so the image is pre-squeezed with the opposite curve.
// shortcut: one radial curve from OpenHMD's hand calibration, not Oculus's per-headset data;
// tune distortion_k* and aberration_* in default.vrsettings if straight lines look bent.
// lens_scale (percent): magnifies (above 100) or shrinks the picture about each lens centre. If an object you
// stare at drifts while you turn your head, the picture's size does not match the lens; this fine-tunes it.
vr::DistortionCoordinates_t MyHMDDisplayComponent::ComputeDistortion( vr::EVREye eEye, float fU, float fV )
{
	// Moving the lens centre by d on the panel = asking the map for the point d the other way.
	const float sx = eEye == vr::Eye_Left ? config_.lens_shift_x : -config_.lens_shift_x;
	vr::DistortionCoordinates_t out = ComputeDistortionRaw( eEye, fU - sx, fV + config_.lens_shift_y );
	const float s = config_.lens_scale;
	if ( s == 1.f ) return out;
	const ovrmin::FovPort &f = config_.fov[ eEye == vr::Eye_Left ? 0 : 1 ];
	const float c[ 2 ] = { f.LeftTan / ( f.LeftTan + f.RightTan ), f.UpTan / ( f.UpTan + f.DownTan ) }; // lens centre in texture space
	float *channels[ 3 ] = { out.rfRed, out.rfGreen, out.rfBlue };
	// A bigger picture means each panel point samples closer to the centre, hence the division.
	for ( int ch = 0; ch < 3; ch++ )
		for ( int k = 0; k < 2; k++ ) channels[ ch ][ k ] = c[ k ] + ( channels[ ch ][ k ] - c[ k ] ) / s;
	return out;
}

vr::DistortionCoordinates_t MyHMDDisplayComponent::ComputeDistortionRaw( vr::EVREye eEye, float fU, float fV )
{
	// The last sent rows land just above the red line and the first ones just below it (after the wrap).
	const bool blanked = fV > 1.f - config_.blank_bottom;
	// A row sent as fV shows up row_shift higher on the panel, so give it the picture for that place.
	fV = fV * config_.row_scale - config_.row_shift;
	// The panel does not stop at the next frame's start: it goes on down to its last row, drawing
	// that next frame's first rows there. So a row sent too early for the top lands near the bottom,
	// one frame length (minus the shift, already taken off) lower.
	const bool wrapped = fV < 0.f && config_.frame_wrap > 0.f;
	if ( wrapped )
	{
		// Preserve the pre-experiment row wrapping. The above-110 timing profiles
		// use this path deliberately; 110 Hz and below keep frame_wrap at zero.
		fV += config_.frame_wrap;
	}
	// Above 110 Hz a frame has fewer lines than the panel has rows. The panel's last rows are then
	// drawn together with its first rows and show a copy of them. Black on both beats junk at the bottom.
	const bool doubled = config_.black_strips && !wrapped && config_.frame_wrap > 0.f && fV >= 0.f && fV < 1.f - config_.frame_wrap;
	// The black strips above 110 Hz have flat inner edges. edge_curve rounds the picture between them into
	// an oval per eye (1 = the oval touches the eye's left and right edge). Points outside the oval keep
	// their real lens-map value plus a push out of the eye texture that grows with the distance, so the
	// compositor's coarse mesh puts the black edge on the curve instead of on its own grid steps.
	float push = 0.f;
	if ( config_.edge_curve > 0.f && config_.black_strips && config_.frame_wrap > 0.5f && config_.frame_wrap < 1.f && fV >= 0.f && fV <= 1.f )
	{
		const float side = config_.edge_curve * ( 2.f * fU - 1.f ), h = config_.frame_wrap - 0.5f;
		const float half = h * std::pow( std::max( 0.f, 1.f - std::pow( std::fabs( side ), config_.edge_power ) ), 1.f / config_.edge_power );
		push = std::min( 8.f, 200.f * std::max( 0.f, std::fabs( fV - 0.5f ) - half ) );
	}
	if ( blanked || ( wrapped && config_.black_below_line ) || ( doubled && push == 0.f ) || fV < 0.f || fV > 1.f )
	{
		// These rows never reach the panel. Far outside the eye texture = black.
		vr::DistortionCoordinates_t black{};
		black.rfRed[ 0 ] = black.rfGreen[ 0 ] = black.rfBlue[ 0 ] = 0.5f;
		black.rfRed[ 1 ] = black.rfGreen[ 1 ] = black.rfBlue[ 1 ] = 8.f;
		return black;
	}
	if ( config_.edge_squeeze > 0.f && config_.black_strips && config_.frame_wrap > 0.5f && config_.frame_wrap < 1.f )
	{
		// Only the middle rows are left for picture. Keep the centre true to size and pack the view that
		// belonged to the black strips into the rows next to them: u runs -1..1 over the rows left,
		// slope a at the centre is 1:1, the cubic term reaches the full height at edge_squeeze 1.
		const float h = config_.frame_wrap - 0.5f, a = h / 0.5f, u = ( fV - 0.5f ) / h;
		fV = 0.5f + 0.5f * ( a * u + config_.edge_squeeze * ( 1.f - a ) * std::copysign( std::pow( std::fabs( u ), config_.squeeze_shape ), u ) );
	}
	if ( !config_.table.empty() )
	{
		// Measured table: bilinear lookup between the four nodes around the panel point.
		const int g = config_.table_grid, e = eEye == vr::Eye_Left ? 0 : 1;
		const float x = std::min( std::max( fU, 0.f ), 1.f ) * ( g - 1 ), y = std::min( std::max( fV, 0.f ), 1.f ) * ( g - 1 );
		const int i = std::min( (int)x, g - 2 ), j = std::min( (int)y, g - 2 );
		const float ax = x - i, ay = y - j;
		vr::DistortionCoordinates_t out{};
		float *channels[ 3 ] = { out.rfRed, out.rfGreen, out.rfBlue };
		for ( int c = 0; c < 3; c++ )
		{
			const float *n = &config_.table[ ( ( ( e * 3 + c ) * g + j ) * g + i ) * 2 ];
			for ( int k = 0; k < 2; k++ )
				channels[ c ][ k ] = ( n[ k ] * ( 1 - ax ) + n[ 2 + k ] * ax ) * ( 1 - ay ) + ( n[ g * 2 + k ] * ( 1 - ax ) + n[ g * 2 + 2 + k ] * ax ) * ay;
			channels[ c ][ 1 ] += push;
		}
		// color_fringe (percent): scales how far red and blue are moved away from green. 100 = measured table;
		// more if colour edges still show, less if the correction itself makes coloured edges.
		const float cf = config_.color_fringe;
		if ( cf != 1.f )
			for ( int c = 0; c < 3; c += 2 )
				for ( int k = 0; k < 2; k++ ) channels[ c ][ k ] = out.rfGreen[ k ] + cf * ( channels[ c ][ k ] - out.rfGreen[ k ] );
		return out;
	}

	const ovrmin::FovPort &f = config_.fov[ eEye == vr::Eye_Left ? 0 : 1 ];
	const float width = f.LeftTan + f.RightTan, height = f.UpTan + f.DownTan;

	// Panel point as a view tangent, measured from the lens axis.
	const float tx = -f.LeftTan + fU * width;
	const float ty = -f.UpTan + fV * height;

	const float *k = config_.distortion_k;
	const float r = std::sqrt( tx * tx + ty * ty ) / std::max( f.LeftTan, f.RightTan );
	const float scale = k[ 3 ] + k[ 2 ] * r + k[ 1 ] * r * r + k[ 0 ] * r * r * r;

	vr::DistortionCoordinates_t out{};
	float *channels[ 3 ] = { out.rfRed, out.rfGreen, out.rfBlue };
	for ( int c = 0; c < 3; c++ )
	{
		const float s = scale * ( 1.f + config_.color_fringe * ( config_.aberration[ c ] - 1.f ) );
		channels[ c ][ 0 ] = ( tx * s + f.LeftTan ) / width;
		channels[ c ][ 1 ] = ( ty * s + f.UpTan ) / height + push;
	}
	return out;
}

void MyHMDDisplayComponent::GetWindowBounds( int32_t *pnX, int32_t *pnY, uint32_t *pnWidth, uint32_t *pnHeight )
{
	*pnX = config_.window_x;
	*pnY = config_.window_y;
	*pnWidth = config_.window_width;
	*pnHeight = config_.window_height;
}

bool MyHMDDisplayComponent::ComputeInverseDistortion( vr::HmdVector2_t *pResult, vr::EVREye eEye, uint32_t unChannel, float fU, float fV )
{
	return false;
}
