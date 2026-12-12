// Minimal hand-written binding to the Oculus runtime (LibOVRRT64_1.dll), loaded at run time.
// Only what this driver needs: session, head pose, headset description.
// shortcut: struct layouts are declared by hand to match LibOVR 1.x, not taken from the SDK
// headers; OvrMin::Open() checks them against known CV1 values. Switch to the SDK if it fails.
#pragma once

#include <cstdint>
#include <windows.h>
#pragma comment( lib, "advapi32.lib" )

namespace ovrmin
{
struct Quatf { float x, y, z, w; };
struct Vector3f { float x, y, z; };
struct Posef { Quatf Orientation; Vector3f Position; };

struct alignas( 8 ) PoseStatef
{
	Posef ThePose;
	Vector3f AngularVelocity;
	Vector3f LinearVelocity;
	Vector3f AngularAcceleration;
	Vector3f LinearAcceleration;
	double TimeInSeconds;
};

struct alignas( 8 ) TrackingState
{
	PoseStatef HeadPose;
	unsigned int StatusFlags;
	PoseStatef HandPoses[ 2 ];
	unsigned int HandStatusFlags[ 2 ];
	Posef CalibratedOrigin;
};

struct FovPort { float UpTan, DownTan, LeftTan, RightTan; };
struct Sizei { int w, h; };

struct alignas( 8 ) HmdDesc
{
	int Type;
	int pad0; // present in the 64-bit layout
	char ProductName[ 64 ];
	char Manufacturer[ 64 ];
	short VendorId;
	short ProductId;
	char SerialNumber[ 24 ];
	short FirmwareMajor;
	short FirmwareMinor;
	unsigned int AvailableHmdCaps;
	unsigned int DefaultHmdCaps;
	unsigned int AvailableTrackingCaps;
	unsigned int DefaultTrackingCaps;
	FovPort DefaultEyeFov[ 2 ];
	FovPort MaxEyeFov[ 2 ];
	Sizei Resolution;
	float DisplayRefreshRate;
};

struct alignas( 8 ) InitParams
{
	uint32_t Flags;
	uint32_t RequestedMinorVersion;
	void *LogCallback;
	uintptr_t UserData;
	uint32_t ConnectionTimeoutMS;
};

struct Vector2f { float x, y; };

// Touch controller state. Index 0 is the left hand, 1 the right.
struct alignas( 8 ) InputState
{
	double TimeInSeconds;
	unsigned int Buttons;
	unsigned int Touches;
	float IndexTrigger[ 2 ];
	float HandTrigger[ 2 ];
	Vector2f Thumbstick[ 2 ];
	int ControllerType;
	// The runtime writes more fields after these (no-deadzone and raw values); leave room for them.
	char reserved[ 192 ];
};

const int Controller_Touch = 0x3;
const unsigned int Button_A = 0x1, Button_B = 0x2, Button_RThumb = 0x4;
const unsigned int Button_X = 0x100, Button_Y = 0x200, Button_LThumb = 0x400, Button_Enter = 0x100000;
const unsigned int Touch_A = 0x1, Touch_B = 0x2, Touch_RThumb = 0x4, Touch_RThumbRest = 0x8, Touch_RIndexTrigger = 0x10;
const unsigned int Touch_X = 0x100, Touch_Y = 0x200, Touch_LThumb = 0x400, Touch_LThumbRest = 0x800, Touch_LIndexTrigger = 0x1000;

struct GraphicsLuid { char Reserved[ 8 ]; };
typedef void *Session;

static_assert( sizeof( PoseStatef ) == 88, "PoseStatef layout" );
static_assert( sizeof( TrackingState ) == 312, "TrackingState layout" );

const uint32_t Init_RequestVersion = 0x04;
// Invisible: use tracking without rendering, so the runtime's compositor leaves the panel alone.
const uint32_t Init_Invisible = 0x10;
const unsigned int Status_OrientationTracked = 0x1;
const unsigned int Status_PositionTracked = 0x2;

class OvrMin
{
public:
	// Returns nullptr on success, otherwise a short reason.
	const char *Open()
	{
		// The Oculus installer records its folder in the registry; it is not always on C:.
		wchar_t base[ 400 ] = L"C:\\Program Files\\Oculus";
		DWORD size = sizeof( base ) - 200 * sizeof( wchar_t ); // room left for the rest of the path
		RegGetValueW( HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Oculus VR, LLC\\Oculus", L"Base", RRF_RT_REG_SZ, nullptr, base, &size );
		wcscat_s( base, L"\\Support\\oculus-runtime\\LibOVRRT64_1.dll" );
		dll_ = LoadLibraryW( base );
		if ( !dll_ ) return "LibOVRRT64_1.dll not found (is the Oculus PC software installed?)";

		initialize_ = (int( * )( const InitParams * ))GetProcAddress( dll_, "ovr_Initialize" );
		shutdown_ = (void( * )())GetProcAddress( dll_, "ovr_Shutdown" );
		create_ = (int( * )( Session *, GraphicsLuid * ))GetProcAddress( dll_, "ovr_Create" );
		destroy_ = (void( * )( Session ))GetProcAddress( dll_, "ovr_Destroy" );
		getTime_ = (double( * )())GetProcAddress( dll_, "ovr_GetTimeInSeconds" );
		getTracking_ = (TrackingState( * )( Session, double, char ))GetProcAddress( dll_, "ovr_GetTrackingState" );
		getHmdDesc_ = (HmdDesc( * )( Session ))GetProcAddress( dll_, "ovr_GetHmdDesc" );
		getInput_ = (int( * )( Session, int, InputState * ))GetProcAddress( dll_, "ovr_GetInputState" );
		if ( !initialize_ || !shutdown_ || !create_ || !destroy_ || !getTime_ || !getTracking_ || !getHmdDesc_ || !getInput_ )
			return "runtime is missing an expected export";

		InitParams params{};
		params.Flags = Init_RequestVersion | Init_Invisible;
		// Must match what SteamVR's own oculus driver requests (1.55): both live in vrserver,
		// and the runtime refuses a second initialisation with a different version.
		params.RequestedMinorVersion = 55;
		if ( initialize_( &params ) < 0 ) return "ovr_Initialize failed (is the Oculus runtime running?)";
		initialized_ = true;

		GraphicsLuid luid{};
		if ( create_( &session_, &luid ) < 0 ) return "ovr_Create failed (is the headset connected?)";

		// Floor-level origin (1), so standing height is right in SteamVR. Optional: older runtimes lack it.
		if ( auto setOrigin = (int( * )( Session, int ))GetProcAddress( dll_, "ovr_SetTrackingOriginType" ) )
			setOrigin( session_, 1 );

		// Layout check: a wrong struct would give garbage here.
		desc_ = getHmdDesc_( session_ );
		if ( desc_.Resolution.w != 2160 || desc_.Resolution.h != 1200 ) return "headset description does not look like a CV1";
		return nullptr;
	}

	void Close()
	{
		if ( session_ ) destroy_( session_ );
		if ( initialized_ ) shutdown_();
		if ( dll_ ) FreeLibrary( dll_ );
		session_ = nullptr; initialized_ = false; dll_ = nullptr;
	}

	// Head and hand poses predicted for a time `secondsAhead` from now.
	// Not shared between threads on purpose: a shared read (2026-12-09) cut runtime calls from about 1950 to 710
	// a second but left the driver's CPU at 6.5% of one core, and made hand poses up to 0.5 ms older.
	TrackingState Tracking( double secondsAhead ) { return getTracking_( session_, getTime_() + secondsAhead, 0 ); }
	const HmdDesc &Desc() const { return desc_; }
	// Eye spacing set in the Oculus software, metres; 0 when the runtime does not say.
	float Ipd()
	{
		// Distance between the two eye poses: this follows the headset's IPD slider.
		// (ovr_GetFloat "IPD" only gives the 64 mm profile default.) The caller range-checks the result.
		struct EyeRenderDesc { int Eye; FovPort Fov; int Viewport[ 4 ]; Vector2f PixelsPerTan; Posef HmdToEyePose; };
		auto getDesc = (EyeRenderDesc( * )( Session, int, FovPort ))GetProcAddress( dll_, "ovr_GetRenderDesc2" );
		if ( !getDesc ) return 0.f;
		return getDesc( session_, 1, desc_.DefaultEyeFov[ 1 ] ).HmdToEyePose.Position.x - getDesc( session_, 0, desc_.DefaultEyeFov[ 0 ] ).HmdToEyePose.Position.x;
	}

	// Buzzes one Touch controller (hand 0 left, 1 right). frequency 0.5 = 160 Hz, 1.0 = 320 Hz; amplitude 0..1, 0 stops.
	// The runtime stops a buzz by itself after 2.5 seconds.
	// Returns the runtime's result code (negative = refused), or -1 when the export is missing.
	int Vibrate( int hand, float frequency, float amplitude )
	{
		if ( !setVibration_ ) setVibration_ = (int( * )( Session, int, float, float ))GetProcAddress( dll_, "ovr_SetControllerVibration" );
		return setVibration_ ? setVibration_( session_, hand == 0 ? 0x1 : 0x2, frequency, amplitude ) : -1;
	}

	// Queues buzz samples for one Touch controller (hand 0 left, 1 right): amplitudes 0..255 at 320 per second.
	// Returns the runtime's result code, or -1 when the export is missing.
	int VibrateSamples( int hand, const unsigned char *samples, int count )
	{
		struct HapticsBuffer { const void *Samples; int SamplesCount; int SubmitMode; } buffer{ samples, count, 0 };
		if ( !submitVibration_ ) submitVibration_ = (int( * )( Session, int, const void * ))GetProcAddress( dll_, "ovr_SubmitControllerVibration" );
		return submitVibration_ ? submitVibration_( session_, hand == 0 ? 0x1 : 0x2, &buffer ) : -1;
	}

	// Tracking sensors (the desk cameras). Pose is in the same space as the head pose.
	struct alignas( 8 ) TrackerPose { unsigned int TrackerFlags; Posef Pose; Posef LeveledPose; };
	static const unsigned int Tracker_Connected = 0x20, Tracker_PoseTracked = 0x4;
	unsigned int TrackerCount()
	{
		auto count = (unsigned int( * )( Session ))GetProcAddress( dll_, "ovr_GetTrackerCount" );
		return count ? count( session_ ) : 0;
	}
	TrackerPose Tracker( unsigned int index )
	{
		auto get = (TrackerPose( * )( Session, unsigned int ))GetProcAddress( dll_, "ovr_GetTrackerPose" );
		return get ? get( session_, index ) : TrackerPose{};
	}

	// Touch buttons, triggers and sticks. False when the runtime gives no input (no focus, no controllers).
	bool Input( InputState &out ) { out = {}; return getInput_( session_, Controller_Touch, &out ) >= 0; }

private:
	HMODULE dll_ = nullptr;
	Session session_ = nullptr;
	bool initialized_ = false;
	HmdDesc desc_{};
	int ( *initialize_ )( const InitParams * ) = nullptr;
	void ( *shutdown_ )() = nullptr;
	int ( *create_ )( Session *, GraphicsLuid * ) = nullptr;
	void ( *destroy_ )( Session ) = nullptr;
	double ( *getTime_ )() = nullptr;
	TrackingState ( *getTracking_ )( Session, double, char ) = nullptr;
	HmdDesc ( *getHmdDesc_ )( Session ) = nullptr;
	int ( *getInput_ )( Session, int, InputState * ) = nullptr;
	int ( *setVibration_ )( Session, int, float, float ) = nullptr;
	int ( *submitVibration_ )( Session, int, const void * ) = nullptr;
};
} // namespace ovrmin
