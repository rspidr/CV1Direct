//============ Copyright (c) Valve Corporation, All rights reserved. ============
#include "driverlog.h"

#include <stdarg.h>
#include <stdio.h>
#include <windows.h>
#include <mutex>

#if !defined( WIN32 )
#define vsnprintf_s vsnprintf
#endif

static void DriverLogVarArgs( const char *pMsgFormat, va_list args )
{
	char buf[ 1024 ];
	vsnprintf_s( buf, sizeof( buf ), pMsgFormat, args );

	vr::VRDriverLog()->Log( buf );
}


void DriverLog( const char *pMsgFormat, ... )
{
	va_list args;
	va_start( args, pMsgFormat );

	DriverLogVarArgs( pMsgFormat, args );

	va_end( args );
}


void DebugDriverLog( const char *pMsgFormat, ... )
{
#ifdef _DEBUG
	va_list args;
	va_start( args, pMsgFormat );

	DriverLogVarArgs( pMsgFormat, args );

	va_end( args );
#endif
}

void DiagnosticLog( const char *pMsgFormat, ... )
{
	char path[ MAX_PATH ] = {};
	DWORD n = GetTempPathA( sizeof( path ), path );
	if ( !n || n >= sizeof( path ) - 32 ) return;
	strcat_s( path, "cv1direct-debug.log" );
	static std::mutex lock;
	std::lock_guard< std::mutex > hold( lock );
	FILE *f = nullptr;
	if ( fopen_s( &f, path, "a" ) != 0 || !f ) return;
	SYSTEMTIME t{};
	GetLocalTime( &t );
	fprintf( f, "%04u-%02u-%02u %02u:%02u:%02u.%03u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds );
	va_list args;
	va_start( args, pMsgFormat );
	vfprintf_s( f, pMsgFormat, args );
	va_end( args );
	fputc( '\n', f );
	fclose( f );
}
