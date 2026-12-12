// Checks the hand-written Oculus runtime binding: prints headset description and a few head poses.
#include "../cv1direct/src/ovr_min.h"
#include <cmath>
#include <cstdio>

int main()
{
	ovrmin::OvrMin ovr;
	if ( const char *err = ovr.Open() )
	{
		printf( "FAILED: %s\n", err );
		const ovrmin::HmdDesc &d = ovr.Desc();
		printf( "desc so far: type %d name '%.63s' res %dx%d hz %.3f\n", d.Type, d.ProductName, d.Resolution.w, d.Resolution.h, d.DisplayRefreshRate );
		ovr.Close();
		return 1;
	}

	const ovrmin::HmdDesc &d = ovr.Desc();
	printf( "name '%s' maker '%s' serial '%s' type %d\n", d.ProductName, d.Manufacturer, d.SerialNumber, d.Type );
	printf( "resolution %dx%d refresh %.3f Hz\n", d.Resolution.w, d.Resolution.h, d.DisplayRefreshRate );
	for ( int e = 0; e < 2; e++ )
	{
		printf( "eye %d default fov tan: up %.4f down %.4f left %.4f right %.4f\n", e, d.DefaultEyeFov[ e ].UpTan, d.DefaultEyeFov[ e ].DownTan, d.DefaultEyeFov[ e ].LeftTan, d.DefaultEyeFov[ e ].RightTan );
		printf( "eye %d max     fov tan: up %.4f down %.4f left %.4f right %.4f\n", e, d.MaxEyeFov[ e ].UpTan, d.MaxEyeFov[ e ].DownTan, d.MaxEyeFov[ e ].LeftTan, d.MaxEyeFov[ e ].RightTan );
	}

	for ( int i = 0; i < 5; i++ )
	{
		Sleep( 300 );
		ovrmin::TrackingState t = ovr.Tracking( 0.0 );
		const ovrmin::Posef &p = t.HeadPose.ThePose;
		double norm = sqrt( p.Orientation.x * p.Orientation.x + p.Orientation.y * p.Orientation.y + p.Orientation.z * p.Orientation.z + p.Orientation.w * p.Orientation.w );
		printf( "flags 0x%X pos %.3f %.3f %.3f quat %.3f %.3f %.3f %.3f (norm %.4f) t %.3f\n", t.StatusFlags, p.Position.x, p.Position.y, p.Position.z,
			p.Orientation.x, p.Orientation.y, p.Orientation.z, p.Orientation.w, norm, t.HeadPose.TimeInSeconds );
	}

	// Touch controllers: hand poses and input, sampled for 6 seconds.
	for ( int i = 0; i < 6; i++ )
	{
		Sleep( 1000 );
		ovrmin::TrackingState t = ovr.Tracking( 0.0 );
		ovrmin::InputState in;
		bool ok = ovr.Input( in );
		printf( "input ok %d type 0x%X buttons 0x%X touches 0x%X trig %.2f %.2f grip %.2f %.2f stick L %.2f %.2f R %.2f %.2f\n", ok, in.ControllerType, in.Buttons, in.Touches,
			in.IndexTrigger[ 0 ], in.IndexTrigger[ 1 ], in.HandTrigger[ 0 ], in.HandTrigger[ 1 ], in.Thumbstick[ 0 ].x, in.Thumbstick[ 0 ].y, in.Thumbstick[ 1 ].x, in.Thumbstick[ 1 ].y );
		for ( int h = 0; h < 2; h++ )
			printf( "  hand %d flags 0x%X pos %.3f %.3f %.3f\n", h, t.HandStatusFlags[ h ], t.HandPoses[ h ].ThePose.Position.x, t.HandPoses[ h ].ThePose.Position.y, t.HandPoses[ h ].ThePose.Position.z );
	}

	ovr.Close();
	return 0;
}
