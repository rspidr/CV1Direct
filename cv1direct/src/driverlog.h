//============ Copyright (c) Valve Corporation, All rights reserved. ============
#pragma once

#include <string>
#include <openvr_driver.h>

extern void DriverLog( const char *pchFormat, ... );

extern void DebugDriverLog( const char *pchFormat, ... );

// Writes a small driver-owned diagnostic trace outside SteamVR's rotating logs.
// Intended for black-screen/one-eye failures where SteamVR's final error is generic.
extern void DiagnosticLog( const char *pchFormat, ... );
