// Samples SteamVR compositor frame timings for about 10 seconds and prints averages.
// Measures compositor-side cost only, not motion-to-photon latency.
#include <openvr.h>
#include <chrono>
#include <cstdio>
#include <set>
#include <thread>
#include <vector>

int main()
{
	vr::EVRInitError err = vr::VRInitError_None;
	vr::VR_Init( &err, vr::VRApplication_Background );
	if ( err != vr::VRInitError_None )
	{
		printf( "VR_Init failed: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription( err ) );
		return 1;
	}

	char driver[ 256 ] = "";
	vr::VRSystem()->GetStringTrackedDeviceProperty( vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_TrackingSystemName_String, driver, sizeof( driver ) );
	float hz = vr::VRSystem()->GetFloatTrackedDeviceProperty( vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_DisplayFrequency_Float );
	float v2p = vr::VRSystem()->GetFloatTrackedDeviceProperty( vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_SecondsFromVsyncToPhotons_Float );

	const uint32_t kBatch = 128;
	std::set< uint32_t > seen;
	double gpu = 0, cpu = 0, idle = 0, present = 0, waitPresent = 0, total = 0, interval = 0;
	uint32_t dropped = 0, misPresented = 0, reprojected = 0, overGpu = 0, lateClient = 0, repeated = 0;
	double maxTotal = 0;

	for ( int round = 0; round < 10; round++ )
	{
		std::this_thread::sleep_for( std::chrono::seconds( 1 ) );
		std::vector< vr::Compositor_FrameTiming > t( kBatch );
		for ( auto &f : t ) f.m_nSize = sizeof( vr::Compositor_FrameTiming );
		uint32_t n = vr::VRCompositor()->GetFrameTimings( t.data(), kBatch );
		for ( uint32_t i = 0; i < n; i++ )
		{
			// Batches overlap, so count each frame once.
			if ( !seen.insert( t[ i ].m_nFrameIndex ).second ) continue;
			gpu += t[ i ].m_flCompositorRenderGpuMs;
			cpu += t[ i ].m_flCompositorRenderCpuMs;
			idle += t[ i ].m_flCompositorIdleCpuMs;
			present += t[ i ].m_flPresentCallCpuMs;
			waitPresent += t[ i ].m_flWaitForPresentCpuMs;
			total += t[ i ].m_flTotalRenderGpuMs;
			if ( t[ i ].m_flTotalRenderGpuMs > maxTotal ) maxTotal = t[ i ].m_flTotalRenderGpuMs;
			if ( t[ i ].m_flTotalRenderGpuMs > 1000.0 / hz ) overGpu++;
			if ( t[ i ].m_flClientFrameIntervalMs > 1500.0 / hz ) lateClient++;
			if ( t[ i ].m_nNumFramePresents > 1 ) repeated++;
			interval += t[ i ].m_flClientFrameIntervalMs;
			dropped += t[ i ].m_nNumDroppedFrames;
			misPresented += t[ i ].m_nNumMisPresented;
			if ( t[ i ].m_nReprojectionFlags & vr::VRCompositor_ReprojectionReason_Cpu ) reprojected++;
		}
	}

	const double n = seen.empty() ? 1.0 : (double)seen.size();
	printf( "driver                 : %s\n", driver );
	printf( "display frequency      : %.3f Hz\n", hz );
	printf( "driver vsync-to-photons: %.2f ms (value the driver reports, not measured)\n", v2p * 1000.0 );
	printf( "frames sampled         : %zu\n", seen.size() );
	printf( "compositor GPU         : %.3f ms\n", gpu / n );
	printf( "compositor CPU         : %.3f ms\n", cpu / n );
	printf( "compositor idle CPU    : %.3f ms\n", idle / n );
	printf( "present call CPU       : %.3f ms\n", present / n );
	printf( "wait for present CPU   : %.3f ms\n", waitPresent / n );
	printf( "total render GPU       : %.3f ms\n", total / n );
	printf( "frame budget           : %.3f ms\n", 1000.0 / hz );
	printf( "worst total render GPU : %.3f ms\n", maxTotal );
	printf( "game frame interval    : %.3f ms\n", interval / n );
	printf( "frames: GPU over budget %u, game late (CPU or GPU) %u, shown more than once %u\n", overGpu, lateClient, repeated );
	printf( "dropped %u, mis-presented %u, cpu-reprojected %u\n", dropped, misPresented, reprojected );

	vr::VR_Shutdown();
	return 0;
}
