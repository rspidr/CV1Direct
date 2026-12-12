// Adapted from Valve's simplehmd sample.
#include "device_provider.h"

#include "driverlog.h"
#include <algorithm>

vr::EVRInitError MyDeviceProvider::Init( vr::IVRDriverContext *pDriverContext )
{
	VR_INIT_SERVER_DRIVER_CONTEXT( pDriverContext );

	my_hmd_device_ = std::make_unique< MyHMDControllerDeviceDriver >();

	if ( !vr::VRServerDriverHost()->TrackedDeviceAdded( my_hmd_device_->MyGetSerialNumber().c_str(), vr::TrackedDeviceClass_HMD, my_hmd_device_.get() ) )
	{
		DriverLog( "Failed to create hmd device!" );
		return vr::VRInitError_Driver_Unknown;
	}

	// Touch controllers need the Oculus runtime session; without it there is nothing to read them from.
	if ( ovrmin::OvrMin *ovr = my_hmd_device_->Ovr() )
	{
		for ( int hand = 0; hand < 2; hand++ )
		{
			touch_[ hand ] = std::make_unique< TouchController >( ovr, hand );
			if ( !vr::VRServerDriverHost()->TrackedDeviceAdded( touch_[ hand ]->Serial().c_str(), vr::TrackedDeviceClass_Controller, touch_[ hand ].get() ) )
				DriverLog( "failed to add Touch controller %d", hand );
		}

		// The tracking sensors, so they show in SteamVR's status window and in the headset.
		const unsigned int count = std::min( ovr->TrackerCount(), 4u );
		for ( unsigned int i = 0; i < count; i++ )
		{
			sensors_.push_back( std::make_unique< Sensor >( ovr, i ) );
			if ( !vr::VRServerDriverHost()->TrackedDeviceAdded( sensors_.back()->Serial().c_str(), vr::TrackedDeviceClass_TrackingReference, sensors_.back().get() ) )
				DriverLog( "failed to add sensor %u", i );
		}
		DriverLog( "%u tracking sensor(s) reported by the Oculus runtime", count );
	}

	return vr::VRInitError_None;
}

const char *const *MyDeviceProvider::GetInterfaceVersions()
{
	return vr::k_InterfaceVersions;
}

bool MyDeviceProvider::ShouldBlockStandbyMode()
{
	return false;
}

void MyDeviceProvider::RunFrame()
{
	if ( frame_++ % 90 == 0 ) for ( auto &sensor : sensors_ ) sensor->Update();

	// Devices update from their own threads; the event queue only carries haptics for the controllers.
	vr::VREvent_t vrevent{};
	while ( vr::VRServerDriverHost()->PollNextEvent( &vrevent, sizeof( vr::VREvent_t ) ) )
	{
		if ( vrevent.eventType != vr::VREvent_Input_HapticVibration ) continue;
		for ( auto &touch : touch_ )
			if ( touch && touch->Haptic( vrevent.data.hapticVibration ) ) break;
	}
}

void MyDeviceProvider::EnterStandby()
{
}

void MyDeviceProvider::LeaveStandby()
{
}

void MyDeviceProvider::Cleanup()
{
	// Controllers first: they use the runtime session the headset device owns.
	touch_[ 0 ] = nullptr;
	touch_[ 1 ] = nullptr;
	sensors_.clear();
	my_hmd_device_ = nullptr;
}
