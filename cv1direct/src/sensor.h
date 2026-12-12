// One Oculus tracking sensor, shown in SteamVR as a base station ("tracking reference").
// For display only: tracking itself happens inside the Oculus runtime.
#pragma once

#include <atomic>
#include <string>
#include "openvr_driver.h"
#include "ovr_min.h"
#include "hmd_device_driver.h"
#include "world_offset.h"

class Sensor : public vr::ITrackedDeviceServerDriver
{
public:
	Sensor( ovrmin::OvrMin *ovr, unsigned int index ) : ovr_( ovr ), index_( index ), serial_( "CV1-SENSOR-" + std::to_string( index ) ) {}

	vr::EVRInitError Activate( uint32_t unObjectId ) override
	{
		device_index_ = unObjectId;
		vr::PropertyContainerHandle_t c = vr::VRProperties()->TrackedDeviceToPropertyContainer( unObjectId );
		vr::VRProperties()->SetStringProperty( c, vr::Prop_ModelNumber_String, ( "Oculus Rift CV1 (Camera" + std::to_string( index_ ) + ")" ).c_str() );
		vr::VRProperties()->SetStringProperty( c, vr::Prop_ManufacturerName_String, "Oculus" );
		vr::VRProperties()->SetStringProperty( c, vr::Prop_TrackingSystemName_String, "oculus" );
		vr::VRProperties()->SetStringProperty( c, vr::Prop_RenderModelName_String, "rift_camera" );
		SetCv1Icons( c, "cv1_camera", false );
		return vr::VRInitError_None;
	}
	void Deactivate() override { device_index_ = vr::k_unTrackedDeviceIndexInvalid; }
	void EnterStandby() override {}
	void *GetComponent( const char * ) override { return nullptr; }
	void DebugRequest( const char *, char *pchResponseBuffer, uint32_t unResponseBufferSize ) override { if ( unResponseBufferSize ) pchResponseBuffer[ 0 ] = 0; }

	vr::DriverPose_t GetPose() override
	{
		vr::DriverPose_t pose = { 0 };
		pose.qWorldFromDriverRotation.w = 1.f;
		world::Apply( pose );
		pose.qDriverFromHeadRotation.w = 1.f;
		pose.qRotation.w = 1.f;
		const ovrmin::OvrMin::TrackerPose t = ovr_->Tracker( index_ );
		const bool tracked = ( t.TrackerFlags & ovrmin::OvrMin::Tracker_PoseTracked ) != 0;
		pose.deviceIsConnected = ( t.TrackerFlags & ovrmin::OvrMin::Tracker_Connected ) != 0;
		pose.poseIsValid = tracked;
		pose.result = tracked ? vr::TrackingResult_Running_OK : vr::TrackingResult_Running_OutOfRange;
		if ( tracked ) pose.qRotation = { t.Pose.Orientation.w, t.Pose.Orientation.x, t.Pose.Orientation.y, t.Pose.Orientation.z };
		pose.vecPosition[ 0 ] = t.Pose.Position.x; pose.vecPosition[ 1 ] = t.Pose.Position.y; pose.vecPosition[ 2 ] = t.Pose.Position.z;
		return pose;
	}

	// Sensors do not move; the provider calls this about once a second.
	void Update()
	{
		const uint32_t index = device_index_;
		if ( index != vr::k_unTrackedDeviceIndexInvalid ) vr::VRServerDriverHost()->TrackedDevicePoseUpdated( index, GetPose(), sizeof( vr::DriverPose_t ) );
	}

	const std::string &Serial() const { return serial_; }

private:
	ovrmin::OvrMin *ovr_;
	const unsigned int index_;
	const std::string serial_;
	std::atomic< uint32_t > device_index_{ vr::k_unTrackedDeviceIndexInvalid };
};