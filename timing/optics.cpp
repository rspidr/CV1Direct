// Prints the optics SteamVR is actually using for the running headset driver: raw projection,
// the projection matrix it builds from it, eye offsets, and the distortion map at a few points.
// Diagnostic for checking that a driver's FOV and distortion conventions line up.
#include <openvr.h>
#include <cstdio>

int main()
{
	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None ) { printf( "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) ); return 1; }
	vr::IVRSystem *sys = vr::VRSystem();
	uint32_t w, h; sys->GetRecommendedRenderTargetSize( &w, &h );
	printf( "render target %ux%u per eye\n", w, h );
	for ( int e = 0; e < 2; e++ )
	{
		float l, r, t, b; sys->GetProjectionRaw( (vr::EVREye)e, &l, &r, &t, &b );
		const vr::HmdMatrix44_t p = sys->GetProjectionMatrix( (vr::EVREye)e, 0.1f, 100.f );
		const vr::HmdMatrix34_t x = sys->GetEyeToHeadTransform( (vr::EVREye)e );
		printf( "eye %d raw left %.4f right %.4f top %.4f bottom %.4f\n", e, l, r, t, b );
		// In a y-up projection, m[1][2] < 0 means the view reaches further down than up.
		printf( "eye %d matrix m00 %.4f m02 %.4f m11 %.4f m12 %.4f; eye offset %.4f %.4f %.4f\n", e, p.m[ 0 ][ 0 ], p.m[ 0 ][ 2 ], p.m[ 1 ][ 1 ], p.m[ 1 ][ 2 ], x.m[ 0 ][ 3 ], x.m[ 1 ][ 3 ], x.m[ 2 ][ 3 ] );
		const float pts[][ 2 ] = { { 0.5f, 0.5f }, { 0.5f, 0.0f }, { 0.5f, 1.0f }, { 0.0f, 0.5f }, { 1.0f, 0.5f }, { 0.25f, 0.25f } };
		for ( auto &q : pts )
		{
			vr::DistortionCoordinates_t d{};
			sys->ComputeDistortion( (vr::EVREye)e, q[ 0 ], q[ 1 ], &d );
			printf( "  panel %.2f %.2f -> green %.4f %.4f  red %.4f %.4f  blue %.4f %.4f\n", q[ 0 ], q[ 1 ], d.rfGreen[ 0 ], d.rfGreen[ 1 ], d.rfRed[ 0 ], d.rfRed[ 1 ], d.rfBlue[ 0 ], d.rfBlue[ 1 ] );
		}
	}
	vr::VR_Shutdown();
	return 0;
}
