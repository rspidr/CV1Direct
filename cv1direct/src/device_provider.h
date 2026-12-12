// Adapted from Valve's simplehmd sample.
#pragma once

#include <memory>

#include "hmd_device_driver.h"
#include "touch_controller.h"
#include "sensor.h"
#include <vector>

class MyDeviceProvider : public vr::IServerTrackedDeviceProvider
{
public:
	vr::EVRInitError Init( vr::IVRDriverContext *pDriverContext ) override;
	const char *const *GetInterfaceVersions() override;

	void RunFrame() override;

	bool ShouldBlockStandbyMode() override;
	void EnterStandby() override;
	void LeaveStandby() override;

	void Cleanup() override;

private:
	std::unique_ptr< MyHMDControllerDeviceDriver > my_hmd_device_;
	std::unique_ptr< TouchController > touch_[ 2 ];
	std::vector< std::unique_ptr< Sensor > > sensors_;
	unsigned int frame_ = 0;
};
