// Shared-memory protocol between the Browser Arena FFGL plugin (inside Resolume) and BrowserArenaEngine
// (a separate process that renders web pages off-screen with Chromium / CEF).
//
// One shared-memory block per plugin instance:
//
//   [ Header (control written by the plugin, status written by the engine) ][ pad to 4 KiB ]
//   [ frame slot 0 : kMaxPixels * 4 bytes BGRA, premultiplied alpha, top row first ]
//   [ frame slot 1 ]
//   [ frame slot 2 ]
//
// Frames use triple buffering: the engine writes into a slot that is neither the latest published slot
// nor the slot the plugin is currently reading, then publishes it through `latest`.
// Control values use a sequence lock: the plugin makes `seq` odd while writing, even when done.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ba
{
constexpr uint32_t kMagic           = 0x31524142;// "BAR1"
constexpr uint32_t kProtocolVersion = 1;

constexpr int kMaxWidth       = 3840;
constexpr int kMaxHeight      = 3840;
constexpr size_t kMaxPixels   = (size_t)3840 * 2160;// any w x h up to this pixel count (e.g. 2160x3840 too)
constexpr int kSlots          = 3;
constexpr uint32_t kNoSlot    = 0xFFFFFFFFu;
constexpr size_t kUrlMax      = 8192;
constexpr size_t kCssMax      = 8192;
constexpr size_t kScriptMax   = 16384;
constexpr size_t kHeaderBytes = 64 * 1024;// header region, page aligned (the header itself is smaller)

enum EngineState : uint32_t
{
	STATE_STARTING = 0,
	STATE_LOADING  = 1,
	STATE_READY    = 2,
	STATE_ERROR    = 3,
	STATE_EXITED   = 4,
};

/// Everything the plugin asks for. Plain data copied under the sequence lock.
struct ControlData
{
	uint32_t width;          // requested page size in pixels
	uint32_t height;
	float fps;               // 1..60
	float zoom;              // page zoom, 1 = 100 %
	uint32_t transparent;    // transparent page background
	uint32_t muted;
	uint32_t hideScrollbars;
	uint32_t reloadCounter;  // incremented by the plugin on "Reload"
	uint32_t scrollCounter;  // incremented whenever `scroll` changes
	float scroll;            // 0 = top, 1 = bottom
	float autoReloadSeconds; // 0 = off
	uint32_t reserved[ 15 ];
	char url[ kUrlMax ];     // UTF-8, already normalised (http(s)://, file://, data:, about:)
	char css[ kCssMax ];     // custom CSS injected after each load
	char script[ kScriptMax ];// custom JavaScript executed after each load
};

struct Header
{
	uint32_t magic;
	uint32_t version;
	uint64_t totalBytes;
	uint64_t hostPid;

	// ---- control (plugin -> engine)
	std::atomic< uint32_t > controlSeq;
	std::atomic< uint32_t > quit;     // 1 = engine must close
	std::atomic< uint64_t > heartbeat;// incremented by the plugin each rendered frame
	ControlData control;

	// ---- status (engine -> plugin)
	std::atomic< uint32_t > engineState;
	std::atomic< uint32_t > engineAttached;
	std::atomic< uint64_t > enginePid;
	std::atomic< int32_t > lastError;// last net error code from the page load (0 = none)
	std::atomic< uint32_t > loadingProgress;// 0..100

	// ---- frames (engine -> plugin)
	std::atomic< uint32_t > latest; // slot index of the newest complete frame or kNoSlot
	std::atomic< uint32_t > reading;// slot the plugin is copying from or kNoSlot
	std::atomic< uint64_t > frameCounter;
	struct Slot
	{
		uint32_t width, height;
		uint64_t frameId;
	} slots[ kSlots ];
};

static_assert( sizeof( Header ) <= kHeaderBytes, "header too big" );
static_assert( std::atomic< uint32_t >::is_always_lock_free, "need lock-free 32-bit atomics" );
static_assert( std::atomic< uint64_t >::is_always_lock_free, "need lock-free 64-bit atomics" );

constexpr size_t SlotBytes()
{
	return kMaxPixels * 4;
}
constexpr size_t TotalBytes()
{
	return kHeaderBytes + SlotBytes() * kSlots;
}
inline unsigned char* SlotPixels( void* base, uint32_t slot )
{
	return static_cast< unsigned char* >( base ) + kHeaderBytes + SlotBytes() * slot;
}

/// Engine side: picks a slot to write the next frame into.
inline uint32_t PickWriteSlot( const Header* h )
{
	const uint32_t latest  = h->latest.load();
	const uint32_t reading = h->reading.load();
	for( uint32_t i = 1; i <= (uint32_t)kSlots; ++i )
	{
		uint32_t c = ( ( latest == kNoSlot ? 0 : latest ) + i ) % kSlots;
		if( c != latest && c != reading )
			return c;
	}
	return 0;// unreachable with 3 slots
}

/// Plugin side: locks the newest frame for reading. Returns kNoSlot if there is none.
/// Call EndRead() afterwards.
inline uint32_t BeginRead( Header* h )
{
	for( int tries = 0; tries < 8; ++tries )
	{
		uint32_t r = h->latest.load();
		if( r == kNoSlot )
			return kNoSlot;
		h->reading.store( r );
		if( h->latest.load() == r )
			return r;// writer cannot pick r from now on
	}
	h->reading.store( kNoSlot );
	return kNoSlot;
}
inline void EndRead( Header* h )
{
	h->reading.store( kNoSlot );
}

/// Engine side: copies the control block if it changed since `lastSeq`. Returns true when `out` was updated.
inline bool ReadControl( Header* h, ControlData& out, uint32_t& lastSeq )
{
	uint32_t s1 = h->controlSeq.load();
	if( ( s1 & 1 ) || s1 == lastSeq )
		return false;
	std::atomic_thread_fence( std::memory_order_seq_cst );
	std::memcpy( &out, (const void*)&h->control, sizeof( ControlData ) );
	std::atomic_thread_fence( std::memory_order_seq_cst );
	if( h->controlSeq.load() != s1 )
		return false;// written meanwhile; try again next time
	lastSeq = s1;
	return true;
}

/// Engine side: publishes a frame (BGRA premultiplied, top row first, `stride` bytes per row).
inline void WriteFrame( void* base, const void* pixels, uint32_t width, uint32_t height, size_t stride )
{
	Header* h = (Header*)base;
	if( (size_t)width * height > kMaxPixels || width == 0 || height == 0 )
		return;
	uint32_t slot      = PickWriteSlot( h );
	unsigned char* dst = SlotPixels( base, slot );
	const size_t row   = (size_t)width * 4;
	if( stride == row )
		std::memcpy( dst, pixels, row * height );
	else
		for( uint32_t y = 0; y < height; ++y )
			std::memcpy( dst + row * y, (const unsigned char*)pixels + stride * y, row );
	uint64_t id             = h->frameCounter.load() + 1;
	h->slots[ slot ].width  = width;
	h->slots[ slot ].height = height;
	h->slots[ slot ].frameId = id;
	h->latest.store( slot );
	h->frameCounter.store( id );
}

}// namespace ba
