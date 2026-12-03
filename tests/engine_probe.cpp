// Starts the real BrowserArenaEngine exactly like the plugin does (EngineLink), without OpenGL, and checks the
// pixels it sends back. Runs on Windows, macOS and Linux.
//
//   BROWSER_ARENA_ENGINE=<path to engine executable> engine_probe
#include "common/Url.h"
#include "plugin/EngineLink.h"
#include <cstdio>
#include <cstring>

using namespace ba;

static bool WaitForColor( EngineLink& link, int r, int g, int b, double timeout, const char* what )
{
	double end = NowSeconds() + timeout, start = NowSeconds();
	int last[ 4 ] = { -1, -1, -1, -1 };
	while( NowSeconds() < end )
	{
		link.Tick();
		EngineLink::Frame f;
		if( link.AcquireNewFrame( f ) )
		{
			const unsigned char* p = f.pixels + ( (size_t)( f.height / 2 ) * f.width + f.width / 2 ) * 4;// BGRA
			last[ 0 ] = p[ 2 ], last[ 1 ] = p[ 1 ], last[ 2 ] = p[ 0 ], last[ 3 ] = p[ 3 ];
			bool ok = std::abs( last[ 0 ] - r ) <= 3 && std::abs( last[ 1 ] - g ) <= 3 && std::abs( last[ 2 ] - b ) <= 3;
			link.ReleaseFrame();
			if( ok )
			{
				std::printf( "OK   %s: %ux%u frame, centre %d %d %d %d after %.1f s\n", what, f.width, f.height, last[ 0 ], last[ 1 ],
				             last[ 2 ], last[ 3 ], NowSeconds() - start );
				return true;
			}
		}
		SleepMs( 16 );
	}
	std::printf( "FAIL %s: last centre %d %d %d %d, state %u\n", what, last[ 0 ], last[ 1 ], last[ 2 ], last[ 3 ], link.State() );
	return false;
}

static void SetUrl( ControlData& c, const char* url )
{
	CopyText( c.url, NormalizeUrl( url ) );
}

int main()
{
	SetLogName( "BrowserArena.log" );
	std::string searched;
	std::string engine = EngineLink::FindEngine( &searched );
	if( engine.empty() )
	{
		std::printf( "FAIL: engine not found:%s\n", searched.c_str() );
		return 1;
	}
	std::printf( "engine: %s\n", engine.c_str() );

	int fails = 0;
	{
		EngineLink link;
		ControlData c{};
		c.width = 320, c.height = 180, c.fps = 30, c.zoom = 1, c.muted = 1, c.hideScrollbars = 1;
		SetUrl( c, "data:text/html,<body style=\"margin:0;background:%23ff0000\"></body>" );
		link.SetControl( c );
		fails += !WaitForColor( link, 255, 0, 0, 90, "first page" );

		SetUrl( c, "data:text/html,<body style=\"margin:0;background:%230000ff\"></body>" );
		link.SetControl( c );
		fails += !WaitForColor( link, 0, 0, 255, 30, "navigate" );

		c.width = 640, c.height = 360;
		CopyText( c.css, "body{background:#00ff00!important}" );
		link.SetControl( c );
		fails += !WaitForColor( link, 0, 255, 0, 30, "resize + css" );

		double t = NowSeconds();
		link.Stop();
		std::printf( "engine stopped in %.2f s\n", NowSeconds() - t );
	}
	std::printf( fails ? "%d FAILURES\n" : "engine probe passed\n", fails );
	return fails ? 1 : 0;
}
