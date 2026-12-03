// A stand-in for BrowserArenaEngine used by the tests: speaks the same shared-memory protocol but draws
// test patterns instead of web pages, so the plugin, the IPC and the process handling can be tested without
// Chromium. URLs it understands:
//   fake:xRRGGBB     solid colour
//   fake:transparent fully transparent
//   fake:crash       exits immediately with an error (to test the automatic restart)
// Pixel (0..7, 0..7) shows the reload counter in green (reloads * 40), pixel row 8.. shows the solid colour.
#include "common/Platform.h"
#include "common/Protocol.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace ba;

int main( int argc, char** argv )
{
	SetLogName( "BrowserArenaFakeEngine.log" );
	std::string shmName;
	uint64_t hostPid = 0;
	for( int i = 1; i < argc; ++i )
	{
		std::string a = argv[ i ];
		if( a.rfind( "--ba-shm=", 0 ) == 0 )
			shmName = a.substr( 9 );
		else if( a.rfind( "--ba-host-pid=", 0 ) == 0 )
			hostPid = std::strtoull( a.c_str() + 14, nullptr, 10 );
	}
	SharedMemory shm;
	if( shmName.empty() || !shm.Open( shmName, TotalBytes() ) )
		return 2;
	Header* h = (Header*)shm.Data();
	if( h->magic != kMagic || h->version != kProtocolVersion )
		return 3;
	h->enginePid.store( CurrentPid() );
	h->engineAttached.store( 1 );
	h->engineState.store( STATE_LOADING );
	Log( "fake engine attached to %s", shmName.c_str() );

	ControlData c{};
	uint32_t seq = 0;
	std::vector< uint32_t > px;
	double lastAlive = NowSeconds();
	while( !h->quit.load() )
	{
		if( NowSeconds() - lastAlive > 0.5 )
		{
			lastAlive = NowSeconds();
			if( !ProcessAlive( hostPid ) )
			{
				Log( "host is gone, exiting" );
				break;
			}
		}
		if( ReadControl( h, c, seq ) )
			Log( "control: %ux%u url=%s reload=%u", c.width, c.height, c.url, c.reloadCounter );
		std::string url = c.url;
		if( url == "fake:crash" )
		{
			Log( "simulated crash" );
			return 9;
		}
		uint32_t color = 0xFF000000;// BGRA little-endian: 0xAARRGGBB
		if( url == "fake:transparent" )
			color = 0;
		else if( url.rfind( "fake:", 0 ) == 0 && url.size() == 12 && url[ 5 ] == 'x' )
			color = 0xFF000000u | (uint32_t)std::strtoul( url.c_str() + 6, nullptr, 16 );
		uint32_t w = c.width ? c.width : 64, hgt = c.height ? c.height : 64;
		px.assign( (size_t)w * hgt, color );
		uint32_t g = ( c.reloadCounter * 40 ) & 0xFF;
		for( uint32_t y = 0; y < 8 && y < hgt; ++y )
			for( uint32_t x = 0; x < 8 && x < w; ++x )
				px[ (size_t)y * w + x ] = 0xFF000000u | ( g << 8 );
		WriteFrame( h, px.data(), w, hgt, (size_t)w * 4 );
		h->engineState.store( STATE_READY );
		SleepMs( (int)( 1000.0f / ( c.fps > 0 ? c.fps : 30.0f ) ) );
	}
	h->engineState.store( STATE_EXITED );
	Log( "fake engine exits" );
	return 0;
}
