// One Oculus Touch controller, exposed to SteamVR as controller type "oculus_touch"
// so existing game bindings for Touch keep working.
#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "openvr_driver.h"
#include "ovr_min.h"
#include "hand_simulation.h"

class TouchController : public vr::ITrackedDeviceServerDriver
{
public:
	// hand: 0 = left, 1 = right. The runtime session belongs to the headset device.
	TouchController( ovrmin::OvrMin *ovr, int hand );
	~TouchController();

	vr::EVRInitError Activate( uint32_t unObjectId ) override;
	void Deactivate() override;
	void EnterStandby() override {}
	void *GetComponent( const char * ) override { return nullptr; }
	void DebugRequest( const char *, char *pchResponseBuffer, uint32_t unResponseBufferSize ) override { if ( unResponseBufferSize ) pchResponseBuffer[ 0 ] = 0; }
	vr::DriverPose_t GetPose() override;

	const std::string &Serial() const { return serial_; }
	// Handles a SteamVR haptic event if it is for this controller. Returns false when it is not.
	bool Haptic( const vr::VREvent_HapticVibration_t &event );

private:
	void UpdateThread();
	void UpdateInput();

	ovrmin::OvrMin *ovr_;
	const int hand_;
	// Hand pose to SteamVR controller pose: position x y z (metres), then rotation w x y z.
	double offset_[ 7 ] = { 0, 0, 0, 1, 0, 0, 0 };
	std::string serial_;

	std::atomic< bool > is_active_{ false };
	std::atomic< uint32_t > device_index_{ vr::k_unTrackedDeviceIndexInvalid };
	std::thread thread_;
	// Tick (ms) at which the current buzz must be stopped; 0 = not buzzing.
	std::atomic< unsigned long long > buzz_until_{ 0 };
	unsigned long long next_buzz_chunk_ = 0; // update thread only
	std::atomic< bool > logged_buzz_{ false };

	// Tracking-loss rescue state (see GetPose).
	// Stronger grab (see UpdateInput): squeeze that already counts as full; 1 = unchanged.
	std::atomic< float > trigger_full_at_{ 1.f }, grip_full_at_{ 1.f };
	unsigned long long combo_since_ = 0; // floor and centre combo: tick it started, 1 = done, 0 = not held
	unsigned int settings_tick_ = 0;
	void ReadSettings();
	bool trigger_held_ = false, grip_held_ = false;
	std::atomic< float > release_at_{ 0.f };
	std::atomic< int > steady_{ 0 }; // steady hands level 0 (off) to 3
	// Grip angle: the virtual hand tilted up (+) or down (-) by this many degrees about the controller's
	// left-right axis, and moved forward (+) or back (-) by this many cm along the controller.
	std::atomic< double > grip_pitch_{ 0 }, grip_forward_{ 0 };
	std::mutex filt_lock_;
	bool filt_valid_ = false;
	double filt_p_[ 3 ] = {}, filt_q_[ 4 ] = { 1, 0, 0, 0 }, filt_t_ = 0;
	int trigger_release_ = 0, grip_release_ = 0;

	std::atomic< bool > rescue_{ false };
	bool lost_ = false;
	double blend_[ 3 ] = {}, raw_lost_[ 3 ] = {};

	double lost_at_ = 0, blend_start_ = -1;
	int rescue_logs_ = 0;

	vr::VRInputComponentHandle_t system_click_ = 0, trigger_value_ = 0, trigger_touch_ = 0, grip_value_ = 0, grip_touch_ = 0;
	vr::VRInputComponentHandle_t stick_x_ = 0, stick_y_ = 0, stick_click_ = 0, stick_touch_ = 0, thumbrest_touch_ = 0;
	vr::VRInputComponentHandle_t lower_click_ = 0, lower_touch_ = 0, upper_click_ = 0, upper_touch_ = 0, haptic_ = 0;
	// Finger skeleton, estimated from the squeeze values and touch sensors. Games read hand open/close from it.
	vr::VRInputComponentHandle_t skeleton_ = 0;
	MyHandSimulation hand_sim_; // Valve's sample hand model, compiled in from the OpenVR samples
	void UpdateSkeleton( float thumb, float index, float others );
};
