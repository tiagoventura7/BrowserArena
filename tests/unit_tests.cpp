// Unit tests without OpenGL / Chromium: URL handling and the triple-buffer protocol (threads + real shared memory).
#include "common/Platform.h"
#include "common/Protocol.h"
#include "common/Url.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using namespace ba;

static int gFails = 0;
#define CHECK_EQ( a, b )                                                                                  \
	do                                                                                                    \
	{                                                                                                     \
		auto _a = ( a );                                                                                  \
		auto _b = ( b );                                                                                  \
		if( !( _a == _b ) )                                                                               \
		{                                                                                                 \
			std::printf( "FAIL %s:%d: %s\n", __FILE__, __LINE__, #a " == " #b );                          \
			++gFails;                                                                                     \
		}                                                                                                 \
	} while( 0 )
#define CHECK_STR( a, b )                                                                                 \
	do                                                                                                    \
	{                                                                                                     \
		std::string _a = ( a ), _b = ( b );                                                               \
		if( _a != _b )                                                                                    \
		{                                                                                                 \
			std::printf( "FAIL %s:%d: got \"%s\" want \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str() ); \
			++gFails;                                                                                     \
		}                                                                                                 \
	} while( 0 )

static void TestUrls()
{
	CHECK_STR( NormalizeUrl( "" ), "about:blank" );
	CHECK_STR( NormalizeUrl( "   " ), "about:blank" );
	CHECK_STR( NormalizeUrl( "resolume.com" ), "https://resolume.com" );
	CHECK_STR( NormalizeUrl( "  www.google.com/search?q=a b " ), "https://www.google.com/search?q=a b" );
	CHECK_STR( NormalizeUrl( "https://vdo.ninja/?view=abc" ), "https://vdo.ninja/?view=abc" );
	CHECK_STR( NormalizeUrl( "HTTP://X.COM" ), "HTTP://X.COM" );
	CHECK_STR( NormalizeUrl( "localhost:3000/overlay" ), "http://localhost:3000/overlay" );
	CHECK_STR( NormalizeUrl( "localhost" ), "http://localhost" );
	CHECK_STR( NormalizeUrl( "192.168.1.20:8080" ), "http://192.168.1.20:8080" );
	CHECK_STR( NormalizeUrl( "10.0.0.5" ), "http://10.0.0.5" );
	CHECK_STR( NormalizeUrl( "mixer.local/page" ), "http://mixer.local/page" );
	CHECK_STR( NormalizeUrl( "about:blank" ), "about:blank" );
	CHECK_STR( NormalizeUrl( "data:text/html,<h1>Hi</h1>" ), "data:text/html,<h1>Hi</h1>" );
	CHECK_STR( NormalizeUrl( "file:///C:/x.html" ), "file:///C:/x.html" );
	CHECK_STR( NormalizeUrl( "C:\\Shows\\Gala 2026\\index.html" ), "file:///C:/Shows/Gala%202026/index.html" );
	CHECK_STR( NormalizeUrl( "d:/a#b.html" ), "file:///d:/a%23b.html" );
	CHECK_STR( NormalizeUrl( "\\\\server\\share\\a.html" ), "file://server/share/a.html" );
	CHECK_STR( NormalizeUrl( "/Users/tiago/Show/index.html" ), "file:///Users/tiago/Show/index.html" );
	CHECK_STR( NormalizeUrl( "~/Show/a b.html", "/Users/tiago" ), "file:///Users/tiago/Show/a%20b.html" );
	CHECK_STR( NormalizeUrl( "/Users/t/Ação.html" ), "file:///Users/t/Ação.html" );

	CHECK_STR( JsString( "a\"b\\c\n</style>" ), "\"a\\\"b\\\\c\\n\\u003c/style>\"" );
	CHECK_STR( JsString( "x\xE2\x80\xA8y" ), "\"x\\u2028y\"" );

	char small[ 6 ];
	CopyText( small, "abcdefgh" );
	CHECK_STR( small, "abcde" );
	CopyText( small, "abcç" );// 'ç' is 2 bytes: fits exactly (5 bytes)
	CHECK_STR( small, "abcç" );
	CopyText( small, "abcdç" );// would cut 'ç' in half -> dropped
	CHECK_STR( small, "abcd" );
}

static void TestProtocolSingleThread()
{
	std::vector< unsigned char > mem( TotalBytes() );
	Header* h = (Header*)mem.data();
	std::memset( (void*)h, 0, sizeof( Header ) );
	h->latest.store( kNoSlot );
	h->reading.store( kNoSlot );

	CHECK_EQ( BeginRead( h ), kNoSlot );
	std::vector< uint32_t > px( 4 * 4, 0x11223344 );
	WriteFrame( h, px.data(), 4, 4, 16 );
	uint32_t r = BeginRead( h );
	CHECK_EQ( r, h->latest.load() );
	CHECK_EQ( h->slots[ r ].width, 4u );
	// While slot r is being read, two more frames must not touch it.
	px.assign( 16, 0x55555555 );
	WriteFrame( h, px.data(), 4, 4, 16 );
	WriteFrame( h, px.data(), 4, 4, 16 );
	WriteFrame( h, px.data(), 4, 4, 16 );
	uint32_t v;
	std::memcpy( &v, SlotPixels( mem.data(), r ), 4 );
	CHECK_EQ( v, 0x11223344u );
	EndRead( h );
	CHECK_EQ( h->frameCounter.load(), 4u );

	// Stride handling
	std::vector< uint32_t > padded( 3 * 5, 0 );
	for( int y = 0; y < 3; ++y )
		for( int x = 0; x < 4; ++x )
			padded[ y * 5 + x ] = (uint32_t)( y * 10 + x );
	WriteFrame( h, padded.data(), 4, 3, 20 );
	uint32_t s = h->latest.load();
	const uint32_t* out = (const uint32_t*)SlotPixels( mem.data(), s );
	CHECK_EQ( out[ 2 * 4 + 3 ], 23u );

	// Control seqlock
	ControlData c{};
	uint32_t seq = 0;
	CHECK_EQ( ReadControl( h, c, seq ), false );// seq 0 == last 0
	h->controlSeq.store( 3 );
	CHECK_EQ( ReadControl( h, c, seq ), false );// odd = being written
	h->control.width = 1234;
	h->controlSeq.store( 4 );
	CHECK_EQ( ReadControl( h, c, seq ), true );
	CHECK_EQ( c.width, 1234u );
	CHECK_EQ( ReadControl( h, c, seq ), false );
}

// A writer thread publishes frames filled with a single value; the reader checks frames are never torn.
static void TestProtocolThreads()
{
	SharedMemory a, b;
	std::string name = MakeSharedMemoryName();
	if( !a.Create( name, TotalBytes() ) || !b.Open( name, TotalBytes() ) )
	{
		std::printf( "FAIL: shared memory\n" );
		++gFails;
		return;
	}
	a.Unlink();
	Header* hw = (Header*)a.Data();
	Header* hr = (Header*)b.Data();
	std::memset( (void*)hw, 0, sizeof( Header ) );
	hw->latest.store( kNoSlot );
	hw->reading.store( kNoSlot );

	const uint32_t W = 256, H = 256;
	std::atomic< bool > stop{ false };
	std::thread writer( [ & ] {
		std::vector< uint32_t > px( W * H );
		for( uint32_t n = 1; !stop.load(); ++n )
		{
			std::fill( px.begin(), px.end(), n );
			WriteFrame( a.Data(), px.data(), W, H, W * 4 );
		}
	} );
	int torn = 0, frames = 0;
	double end = NowSeconds() + 1.5;
	uint64_t lastId = 0;
	while( NowSeconds() < end )
	{
		uint32_t s = BeginRead( hr );
		if( s == kNoSlot )
			continue;
		if( hr->slots[ s ].frameId != lastId )
		{
			lastId               = hr->slots[ s ].frameId;
			const uint32_t* p    = (const uint32_t*)SlotPixels( b.Data(), s );
			uint32_t first       = p[ 0 ];
			for( uint32_t i = 0; i < W * H; i += 97 )
				if( p[ i ] != first )
				{
					++torn;
					break;
				}
			if( p[ W * H - 1 ] != first )
				++torn;
			++frames;
		}
		EndRead( hr );
	}
	stop = true;
	writer.join();
	std::printf( "threads: %d frames checked, %d torn\n", frames, torn );
	CHECK_EQ( torn, 0 );
	if( frames < 10 )
	{
		std::printf( "FAIL: too few frames\n" );
		++gFails;
	}
}

int main()
{
	TestUrls();
	TestProtocolSingleThread();
	TestProtocolThreads();
	std::printf( gFails ? "%d FAILURES\n" : "all unit tests passed\n", gFails );
	return gFails ? 1 : 0;
}
