#include "EngineLink.h"
#include <algorithm>
#include <cstring>
#include <sstream>

#if defined( __APPLE__ )
#	include <fts.h>
#	include <sys/xattr.h>
#endif

namespace ba
{
#if defined( __APPLE__ )
// Files unzipped from a browser download carry com.apple.quarantine; Gatekeeper then refuses to start the
// (ad-hoc signed) engine. The plugin already runs inside Resolume, so clearing the flag on its own engine is safe.
static void RemoveQuarantine( const std::string& root )
{
	char* paths[] = { const_cast< char* >( root.c_str() ), nullptr };
	FTS* fts      = fts_open( paths, FTS_PHYSICAL | FTS_NOCHDIR, nullptr );
	if( !fts )
		return;
	int removed = 0;
	while( FTSENT* e = fts_read( fts ) )
	{
		if( e->fts_info == FTS_DP )
			continue;
		if( removexattr( e->fts_path, "com.apple.quarantine", XATTR_NOFOLLOW ) == 0 )
			++removed;
	}
	fts_close( fts );
	if( removed )
		Log( "removed quarantine flag from %d engine files", removed );
}
#endif

std::string EngineLink::FindEngine( std::string* searched )
{
	std::vector< std::string > candidates;
	std::string env = GetEnv( "BROWSER_ARENA_ENGINE" );
	if( !env.empty() )
		candidates.push_back( env );

	std::string module = ThisModulePath();
	std::string dir    = DirName( module );
#if defined( _WIN32 )
	candidates.push_back( JoinPath( UserDataDirectory(), "Engine\\BrowserArenaEngine.exe" ) );
	candidates.push_back( JoinPath( dir, "BrowserArenaEngine\\BrowserArenaEngine.exe" ) );
	std::string pf = GetEnv( "ProgramFiles" );
	if( !pf.empty() )
		candidates.push_back( JoinPath( pf, "BrowserArena\\Engine\\BrowserArenaEngine.exe" ) );
#elif defined( __APPLE__ )
	// .../BrowserArena.bundle/Contents/MacOS/BrowserArena -> .../Contents/Resources/BrowserArenaEngine.app
	std::string contents = DirName( dir );
	candidates.push_back( contents + "/Resources/BrowserArenaEngine.app/Contents/MacOS/BrowserArenaEngine" );
	candidates.push_back( UserDataDirectory() + "/BrowserArenaEngine.app/Contents/MacOS/BrowserArenaEngine" );
	candidates.push_back( "/Applications/BrowserArenaEngine.app/Contents/MacOS/BrowserArenaEngine" );
#else
	candidates.push_back( dir + "/engine/BrowserArenaEngine" );
	candidates.push_back( dir + "/BrowserArenaEngine" );
#endif
	std::string list;
	for( const auto& c : candidates )
	{
		list += "\n  " + c;
		if( FileExists( c ) )
		{
			if( searched )
				*searched = list;
			return c;
		}
	}
	if( searched )
		*searched = list;
	return std::string();
}

EngineLink::EngineLink() = default;

EngineLink::~EngineLink()
{
	Stop();
}

void EngineLink::Stop()
{
	if( reading && shm.Data() )
		EndRead( H() );
	reading = false;
	if( shm.Data() )
		H()->quit.store( 1 );
	if( proc.Started() )
	{
		if( !proc.Wait( 3000 ) )
		{
			Log( "engine did not exit in time, killing it" );
			proc.Kill();
		}
		else
			Log( "engine exited" );
	}
	proc.Reset();
	shm.Close();
	lastFrameId = 0;
}

void EngineLink::SetControl( const ControlData& c )
{
	bool changed = !haveControl || std::memcmp( &c, &control, sizeof( ControlData ) ) != 0;
	control      = c;
	haveControl  = true;
	if( !changed || !shm.Data() )
		return;
	Header* h  = H();
	uint32_t s = h->controlSeq.load();
	h->controlSeq.store( s + 1 );// odd: writing
	std::atomic_thread_fence( std::memory_order_seq_cst );
	std::memcpy( &h->control, &control, sizeof( ControlData ) );
	std::atomic_thread_fence( std::memory_order_seq_cst );
	h->controlSeq.store( s + 2 );
}

bool EngineLink::StartEngine()
{
	std::string searched;
	enginePath = FindEngine( &searched );
	if( enginePath.empty() )
	{
		if( !missingLogged )
			Log( "BrowserArenaEngine not found. Looked in:%s", searched.c_str() );
		missingLogged = true;
		return false;
	}
	missingLogged = false;

	std::string name = MakeSharedMemoryName();
	if( !shm.Create( name, TotalBytes() ) )
		return false;
	Header* h = H();
	std::memset( (void*)h, 0, sizeof( Header ) );
	h->magic      = kMagic;
	h->version    = kProtocolVersion;
	h->totalBytes = TotalBytes();
	h->hostPid    = CurrentPid();
	h->latest.store( kNoSlot );
	h->reading.store( kNoSlot );
	std::memcpy( &h->control, &control, sizeof( ControlData ) );
	h->controlSeq.store( 2 );

#if defined( __APPLE__ )
	static bool cleared = false;
	if( !cleared )
	{
		cleared = true;
		size_t p = enginePath.find( ".app/Contents/MacOS/" );
		RemoveQuarantine( p != std::string::npos ? enginePath.substr( 0, p + 4 ) : enginePath );
	}
#endif

	std::vector< std::string > args = { "--ba-shm=" + name, "--ba-host-pid=" + std::to_string( CurrentPid() ) };
	std::istringstream extra( GetEnv( "BA_ENGINE_ARGS" ) );
	for( std::string a; extra >> a; )
		args.push_back( a );

	if( !proc.Start( enginePath, args ) )
	{
		shm.Close();
		return false;
	}
	Log( "started engine pid %llu: %s (shm %s)", (unsigned long long)proc.Pid(), enginePath.c_str(), name.c_str() );
	startedAt    = NowSeconds();
	reachedReady = false;
	lastFrameId  = 0;
	return true;
}

void EngineLink::Tick()
{
	double now = NowSeconds();
	if( !proc.Started() || !proc.Running() )
	{
		if( proc.Started() )
		{
			// Crashed or quit on its own.
			++failures;
			Log( "engine stopped unexpectedly (failure %d)", failures );
			if( reading && shm.Data() )
				EndRead( H() );
			reading = false;
			proc.Reset();
			shm.Close();
			nextStartTime = now + std::min( 30.0, 1.0 * ( 1 << std::min( failures, 5 ) ) );
		}
		if( now < nextStartTime || !haveControl )
			return;
		if( !StartEngine() )
		{
			++failures;
			nextStartTime = now + std::min( 30.0, 2.0 * failures );
			return;
		}
	}

	Header* h = H();
	h->heartbeat.fetch_add( 1 );
	if( h->engineAttached.load() )
		shm.Unlink();// the name is no longer needed (POSIX); avoids leftovers if Resolume crashes
	else if( now - startedAt > 30.0 )
	{
		Log( "engine did not attach within 30 s, restarting it" );
		proc.Kill();
	}
	uint32_t st = h->engineState.load();
	if( st == STATE_READY && !reachedReady )
	{
		reachedReady = true;
		failures     = 0;
	}
}

uint32_t EngineLink::State() const
{
	return shm.Data() ? H()->engineState.load() : (uint32_t)STATE_EXITED;
}

bool EngineLink::AcquireNewFrame( Frame& out )
{
	if( !shm.Data() || reading )
		return false;
	Header* h = H();
	uint32_t slot = BeginRead( h );
	if( slot == kNoSlot )
		return false;
	const Header::Slot& s = h->slots[ slot ];
	if( s.frameId == lastFrameId || s.width == 0 || s.height == 0 || (size_t)s.width * s.height > kMaxPixels )
	{
		EndRead( h );
		return false;
	}
	out.pixels  = SlotPixels( shm.Data(), slot );
	out.width   = s.width;
	out.height  = s.height;
	out.id      = s.frameId;
	lastFrameId = s.frameId;
	reading     = true;
	return true;
}

void EngineLink::ReleaseFrame()
{
	if( reading && shm.Data() )
		EndRead( H() );
	reading = false;
}

}// namespace ba
