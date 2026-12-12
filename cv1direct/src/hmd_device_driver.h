// Adapted from Valve's simplehmd sample.
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "openvr_driver.h"
#include "ovr_min.h"
#include "direct_present.h"

struct MyHMDDisplayDriverConfiguration
{
	int32_t window_x;
	int32_t window_y;

	int32_t window_width;
	int32_t window_height;

	int32_t render_width;
	int32_t render_height;

	// Per-eye field of view as tangents of the half angles.
	ovrmin::FovPort fov[ 2 ];

	// Lens model: source = panel * ( k[3] + k[2] r + k[1] r^2 + k[0] r^3 ), r = 1 at the widest FOV edge.
	float distortion_k[ 4 ];
	// Per-colour scale of the same curve (red, green, blue) for chromatic aberration.
	float aberration[ 3 ];
	// driver_cv1-bindings.color_fringe / 100: strength of the red/blue correction (1 = as measured).
	float color_fringe = 1.f;
	// driver_cv1-bindings.lens_scale / 100: picture size about the lens centre (1 = as measured).
	float lens_scale = 1.f;
	// lens_shift_x / _y (tenths of a percent of the eye's width / height): moves the lens centre the map
	// assumes. x > 0 = toward the nose for each eye, y > 0 = up. For eyes that sit off the lens centre.
	float lens_shift_x = 0.f, lens_shift_y = 0.f;

	// Measured lens table from timing/calib (resources/distortion_table.txt); empty = use the curve above.
	// Layout: eye, colour, row, column, then (u, v) of the eye texture; table_grid nodes per axis.
	std::vector< float > table;
	int table_grid = 0;
	// Share of the panel's height the picture arrives too high by, above 90 Hz (see the constructor).
	float row_shift = 0.f;
	// Rows sent per frame as a share of the panel's 1200 (window_height / 1200). Below 1 at rates where
	// a full-height picture leaves no room for blanking.
	float row_scale = 1.f;
	// Lines per frame / 1200 at rates above 90 Hz; 0 = off. See ComputeDistortion.
	float frame_wrap = 0.f;
	// Above 110 Hz: send black to the top rows so their copy at the bottom is black too. Off = picture at the top, its copy at the bottom.
	bool black_strips = true;
	// Rows below the thin line come from the next frame, so moving things break across the line. true = send black there.
	bool black_below_line = false;
	// Above 110 Hz with black strips: 0 = off, 1 = the whole view height squeezed into the rows left. See ComputeDistortion.
	float edge_squeeze = 0.f;
	// Rounds the picture between the black strips above 110 Hz into an oval per eye. 0 = flat edges, 1 = full oval.
	float edge_curve = 0.f;
	float edge_power = 2.f; // 2 = oval, higher = squarer strip edge (keeps more corner rows)
	// Bottom share of the sent picture painted black (see the constructor). 0 = off.
	float blank_bottom = 0.f;
	// Above 90 Hz: share of sent rows blacked on each side of the red line (first and last sent rows sit next to it). 0 = off.
	float line_band = 0.f;
	// Power of the edge_squeeze curve: 3 = packs at the edges, 2 = spread wider, 1 = even squash. Same view shown.
	float squeeze_shape = 3.f;
};

// Full path of a file in this driver's resources folder.
std::string Cv1ResourcePath( const char *name );

// Status-window icons from SteamVR's own Oculus driver. `stem` is e.g. "cv1_headset" or "cv1_left_controller".
inline void SetCv1Icons( vr::PropertyContainerHandle_t c, const std::string &stem, bool headset )
{
	const std::string base = "{oculus}/icons/" + stem;
	auto set = [ & ]( vr::ETrackedDeviceProperty prop, const char *suffix ) { vr::VRProperties()->SetStringProperty( c, prop, ( base + suffix ).c_str() ); };
	set( vr::Prop_NamedIconPathDeviceOff_String, "_off.png" );
	set( vr::Prop_NamedIconPathDeviceSearching_String, "_searching.gif" );
	set( vr::Prop_NamedIconPathDeviceSearchingAlert_String, headset ? "_alert_searching.gif" : "_searching_alert.gif" );
	set( vr::Prop_NamedIconPathDeviceReady_String, "_ready.png" );
	set( vr::Prop_NamedIconPathDeviceReadyAlert_String, "_ready_alert.png" );
	set( vr::Prop_NamedIconPathDeviceNotReady_String, "_error.png" );
	set( vr::Prop_NamedIconPathDeviceStandby_String, headset ? "_standby.png" : "_off.png" );
	set( vr::Prop_NamedIconPathDeviceAlertLow_String, headset ? "_ready_alert.png" : "_ready_low.png" );
}

class MyHMDDisplayComponent : public vr::IVRDisplayComponent
{
public:
	explicit MyHMDDisplayComponent( const MyHMDDisplayDriverConfiguration &config );
	const MyHMDDisplayDriverConfiguration &Config() const { return config_; }

	bool IsDisplayOnDesktop() override;
	bool IsDisplayRealDisplay() override;
	void GetRecommendedRenderTargetSize( uint32_t *pnWidth, uint32_t *pnHeight ) override;
	void GetEyeOutputViewport( vr::EVREye eEye, uint32_t *pnX, uint32_t *pnY, uint32_t *pnWidth, uint32_t *pnHeight ) override;
	void GetProjectionRaw( vr::EVREye eEye, float *pfLeft, float *pfRight, float *pfTop, float *pfBottom ) override;
	vr::DistortionCoordinates_t ComputeDistortion( vr::EVREye eEye, float fU, float fV ) override;
	vr::DistortionCoordinates_t ComputeDistortionRaw( vr::EVREye eEye, float fU, float fV );
	void GetWindowBounds( int32_t *pnX, int32_t *pnY, uint32_t *pnWidth, uint32_t *pnHeight ) override;
	bool ComputeInverseDistortion( vr::HmdVector2_t *pResult, vr::EVREye eEye, uint32_t unChannel, float fU, float fV ) override;

private:
	MyHMDDisplayDriverConfiguration config_;
};

class MyHMDControllerDeviceDriver : public vr::ITrackedDeviceServerDriver
{
public:
	MyHMDControllerDeviceDriver();
	~MyHMDControllerDeviceDriver();
	vr::EVRInitError Activate( uint32_t unObjectId ) override;
	void EnterStandby() override;
	void *GetComponent( const char *pchComponentNameAndVersion ) override;
	void DebugRequest( const char *pchRequest, char *pchResponseBuffer, uint32_t unResponseBufferSize ) override;
	vr::DriverPose_t GetPose() override;
	void Deactivate() override;

	const std::string &MyGetSerialNumber();
	// The shared Oculus runtime session, or nullptr when it could not be opened.
	ovrmin::OvrMin *Ovr() { return has_tracking_ ? &ovr_ : nullptr; }
	void MyRunFrame();
	void MyProcessEvent( const vr::VREvent_t &vrevent );
	void MyPoseUpdateThread();

private:
	std::unique_ptr< MyHMDDisplayComponent > my_display_component_;
	// Set when driver_direct is on: the driver shows the frames itself (see direct_present.h).
	std::unique_ptr< DirectPresenter > my_direct_;

	std::string my_hmd_model_number_;
	std::string my_hmd_serial_number_;

	// Head tracking comes from the Oculus runtime. False means it could not be opened.
	ovrmin::OvrMin ovr_;
	bool has_tracking_ = false;
	// How the runtime's head spin is handed to SteamVR: 0 as is, 1 rotated world-to-headset, 2 headset-to-world.
	// Re-read while running so timing/predict can compare the three.
	int angular_velocity_mode_ = 0;
	bool logged_lost_ = false;

	std::atomic< bool > is_active_;
	std::atomic< uint32_t > device_index_;

	std::thread my_pose_update_thread_;
};
