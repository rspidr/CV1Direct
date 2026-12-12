// Haptics test: buzzes the left controller for 3 s, pauses, then the right for 3 s, three rounds.
#include <openvr.h>
#include <cstdio>
#include <windows.h>

int main()
{
	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None ) { printf( "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) ); return 1; }
	// Sleeping controllers have no device index: wait up to 3 minutes for both to wake.
	for ( int i = 0; i < 360; i++ )
	{
		if ( vr::VRSystem()->GetTrackedDeviceIndexForControllerRole( vr::TrackedControllerRole_LeftHand ) != vr::k_unTrackedDeviceIndexInvalid &&
			vr::VRSystem()->GetTrackedDeviceIndexForControllerRole( vr::TrackedControllerRole_RightHand ) != vr::k_unTrackedDeviceIndexInvalid ) break;
		Sleep( 500 );
	}
	Sleep( 2000 );
	for ( int round = 0; round < 3; round++ )
		for ( int hand = 0; hand < 2; hand++ )
		{
			const vr::TrackedDeviceIndex_t idx = vr::VRSystem()->GetTrackedDeviceIndexForControllerRole( hand == 0 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand );
			printf( "round %d %s controller: device %d\n", round + 1, hand == 0 ? "left" : "right", (int)idx ); fflush( stdout );
			if ( idx != vr::k_unTrackedDeviceIndexInvalid )
				for ( int i = 0; i < 600; i++ ) { vr::VRSystem()->TriggerHapticPulse( idx, 0, 3999 ); Sleep( 5 ); }
			Sleep( 1000 );
		}
	vr::VR_Shutdown();
	return 0;
}
