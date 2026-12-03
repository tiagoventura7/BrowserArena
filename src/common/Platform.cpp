#include "Platform.h"
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>

#if defined( _WIN32 )
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <windows.h>
#	include <shlobj.h>
#else
#	include <cerrno>
#	include <dlfcn.h>
#	include <fcntl.h>
#	include <signal.h>
#	include <spawn.h>
#	include <sys/file.h>
#	include <sys/mman.h>
#	include <sys/stat.h>
#	include <sys/types.h>
#	include <sys/wait.h>
#	include <unistd.h>
extern char** environ;
#endif

namespace ba
{
// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------
static std::mutex gLogMutex;
static std::string gLogName = "BrowserArena.log";

void SetLogName( const char* fileName )
{
	std::lock_guard< std::mutex > lock( gLogMutex );
	gLogName = fileName;
}

std::string LogDirectory()
{
#if defined( _WIN32 )
	wchar_t buf[ MAX_PATH + 1 ];
	DWORD n = GetTempPathW( MAX_PATH, buf );
	if( n == 0 )
		return ".";
	std::string s = Narrow( std::wstring( buf, n ) );
	while( !s.empty() && ( s.back() == '\\' || s.back() == '/' ) )
		s.pop_back();
	return s;
#elif defined( __APPLE__ )
	std::string home = GetEnv( "HOME" );
	return home.empty() ? "/tmp" : home + "/Library/Logs";
#else
	return "/tmp";
#endif
}

void Log( const char* fmt, ... )
{
	char msg[ 2048 ];
	va_list ap;
	va_start( ap, fmt );
	std::vsnprintf( msg, sizeof( msg ), fmt, ap );
	va_end( ap );

	std::time_t t = std::time( nullptr );
	std::tm tmv{};
#if defined( _WIN32 )
	localtime_s( &tmv, &t );
#else
	localtime_r( &t, &tmv );
#endif
	char ts[ 32 ];
	std::strftime( ts, sizeof( ts ), "%Y-%m-%d %H:%M:%S", &tmv );

	std::lock_guard< std::mutex > lock( gLogMutex );
	std::string path = JoinPath( LogDirectory(), gLogName );
#if defined( _WIN32 )
	FILE* f = _wfopen( Widen( path ).c_str(), L"a" );
#else
	FILE* f = std::fopen( path.c_str(), "a" );
#endif
	if( f )
	{
		std::fprintf( f, "%s [%llu] %s\n", ts, (unsigned long long)CurrentPid(), msg );
		std::fclose( f );
	}
	if( !GetEnv( "BA_LOG_STDERR" ).empty() )
		std::fprintf( stderr, "%s %s\n", gLogName.c_str(), msg );
}

// ---------------------------------------------------------------------------
// Strings
// ---------------------------------------------------------------------------
#if defined( _WIN32 )
std::wstring Widen( const std::string& s )
{
	if( s.empty() )
		return std::wstring();
	int n = MultiByteToWideChar( CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0 );
	std::wstring w( (size_t)n, L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, s.data(), (int)s.size(), &w[ 0 ], n );
	return w;
}
std::string Narrow( const std::wstring& w )
{
	if( w.empty() )
		return std::string();
	int n = WideCharToMultiByte( CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr );
	std::string s( (size_t)n, '\0' );
	WideCharToMultiByte( CP_UTF8, 0, w.data(), (int)w.size(), &s[ 0 ], n, nullptr, nullptr );
	return s;
}
#endif

std::string GetEnv( const char* name )
{
#if defined( _WIN32 )
	std::wstring wn = Widen( name );
	DWORD n         = GetEnvironmentVariableW( wn.c_str(), nullptr, 0 );
	if( n == 0 )
		return std::string();
	std::wstring v( n, L'\0' );
	n = GetEnvironmentVariableW( wn.c_str(), &v[ 0 ], n );
	v.resize( n );
	return Narrow( v );
#else
	const char* v = std::getenv( name );
	return v ? std::string( v ) : std::string();
#endif
}

// ---------------------------------------------------------------------------
// Shared memory
// ---------------------------------------------------------------------------
SharedMemory::~SharedMemory()
{
	Close();
}

#if defined( _WIN32 )
bool SharedMemory::Create( const std::string& n, size_t s )
{
	Close();
	ULARGE_INTEGER sz;
	sz.QuadPart = s;
	HANDLE h    = CreateFileMappingW( INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, sz.HighPart, sz.LowPart, Widen( n ).c_str() );
	if( !h )
	{
		Log( "CreateFileMapping(%s) failed: %lu", n.c_str(), GetLastError() );
		return false;
	}
	if( GetLastError() == ERROR_ALREADY_EXISTS )
	{
		CloseHandle( h );
		Log( "shared memory %s already exists", n.c_str() );
		return false;
	}
	void* p = MapViewOfFile( h, FILE_MAP_ALL_ACCESS, 0, 0, s );
	if( !p )
	{
		Log( "MapViewOfFile failed: %lu", GetLastError() );
		CloseHandle( h );
		return false;
	}
	handle = h, data = p, size = s, name = n, owner = true;
	return true;
}

bool SharedMemory::Open( const std::string& n, size_t s )
{
	Close();
	HANDLE h = OpenFileMappingW( FILE_MAP_ALL_ACCESS, FALSE, Widen( n ).c_str() );
	if( !h )
	{
		Log( "OpenFileMapping(%s) failed: %lu", n.c_str(), GetLastError() );
		return false;
	}
	void* p = MapViewOfFile( h, FILE_MAP_ALL_ACCESS, 0, 0, s );
	if( !p )
	{
		Log( "MapViewOfFile failed: %lu", GetLastError() );
		CloseHandle( h );
		return false;
	}
	handle = h, data = p, size = s, name = n, owner = false;
	return true;
}

void SharedMemory::Unlink()
{
}

void SharedMemory::Close()
{
	if( data )
		UnmapViewOfFile( data );
	if( handle )
		CloseHandle( (HANDLE)handle );
	data = nullptr, handle = nullptr, size = 0;
}
#else
bool SharedMemory::Create( const std::string& n, size_t s )
{
	Close();
	int f = shm_open( n.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600 );
	if( f < 0 )
	{
		Log( "shm_open(%s) create failed: %s", n.c_str(), std::strerror( errno ) );
		return false;
	}
	if( ftruncate( f, (off_t)s ) != 0 )
	{
		Log( "ftruncate(%zu) failed: %s", s, std::strerror( errno ) );
		::close( f );
		shm_unlink( n.c_str() );
		return false;
	}
	void* p = mmap( nullptr, s, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0 );
	if( p == MAP_FAILED )
	{
		Log( "mmap failed: %s", std::strerror( errno ) );
		::close( f );
		shm_unlink( n.c_str() );
		return false;
	}
	fd = f, data = p, size = s, name = n, owner = true, unlinked = false;
	return true;
}

bool SharedMemory::Open( const std::string& n, size_t s )
{
	Close();
	int f = shm_open( n.c_str(), O_RDWR, 0600 );
	if( f < 0 )
	{
		Log( "shm_open(%s) failed: %s", n.c_str(), std::strerror( errno ) );
		return false;
	}
	void* p = mmap( nullptr, s, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0 );
	if( p == MAP_FAILED )
	{
		Log( "mmap failed: %s", std::strerror( errno ) );
		::close( f );
		return false;
	}
	fd = f, data = p, size = s, name = n, owner = false;
	return true;
}

void SharedMemory::Unlink()
{
	if( owner && !unlinked && !name.empty() )
	{
		shm_unlink( name.c_str() );
		unlinked = true;
	}
}

void SharedMemory::Close()
{
	if( data )
		munmap( data, size );
	if( fd >= 0 )
		::close( fd );
	Unlink();
	data = nullptr, fd = -1, size = 0;
}
#endif

std::string MakeSharedMemoryName()
{
	static std::atomic< unsigned > counter{ 0 };
	unsigned c   = ++counter;
	unsigned rnd = (unsigned)( std::chrono::steady_clock::now().time_since_epoch().count() & 0xFFFFFF );
	char buf[ 64 ];
#if defined( _WIN32 )
	std::snprintf( buf, sizeof( buf ), "Local\\BrowserArena_%llu_%u_%06x", (unsigned long long)CurrentPid(), c, rnd );
#else
	// macOS limits POSIX shm names to 31 characters.
	std::snprintf( buf, sizeof( buf ), "/ba%llx_%x_%x", (unsigned long long)CurrentPid(), c, rnd );
#endif
	return buf;
}

// ---------------------------------------------------------------------------
// Processes
// ---------------------------------------------------------------------------
uint64_t CurrentPid()
{
#if defined( _WIN32 )
	return GetCurrentProcessId();
#else
	return (uint64_t)getpid();
#endif
}

bool ProcessAlive( uint64_t pid )
{
	if( pid == 0 )
		return false;
#if defined( _WIN32 )
	HANDLE h = OpenProcess( SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid );
	if( !h )
		return GetLastError() == ERROR_ACCESS_DENIED;
	DWORD r = WaitForSingleObject( h, 0 );
	CloseHandle( h );
	return r == WAIT_TIMEOUT;
#else
	if( kill( (pid_t)pid, 0 ) == 0 )
		return true;
	return errno == EPERM;
#endif
}

ChildProcess::~ChildProcess()
{
	Reset();
}

void ChildProcess::Reset()
{
	if( started && !exited )
		Kill();
#if defined( _WIN32 )
	if( process )
		CloseHandle( (HANDLE)process );
	if( job )
		CloseHandle( (HANDLE)job );
	process = nullptr;
	job     = nullptr;
#endif
	started = false;
	exited  = false;
	pid     = 0;
}

#if defined( _WIN32 )
static std::wstring QuoteArg( const std::wstring& a )
{
	if( !a.empty() && a.find_first_of( L" \t\"" ) == std::wstring::npos )
		return a;
	std::wstring r = L"\"";
	size_t bs      = 0;
	for( wchar_t c : a )
	{
		if( c == L'\\' )
		{
			++bs;
			continue;
		}
		if( c == L'"' )
			r.append( bs * 2 + 1, L'\\' );
		else
			r.append( bs, L'\\' );
		bs = 0;
		r += c;
	}
	r.append( bs * 2, L'\\' );
	r += L'"';
	return r;
}

bool ChildProcess::Start( const std::string& exe, const std::vector< std::string >& args )
{
	std::wstring wexe = Widen( exe );
	std::wstring cmd  = QuoteArg( wexe );
	for( const auto& a : args )
		cmd += L" " + QuoteArg( Widen( a ) );

	// A job object kills the engine (and Chromium's helper processes) if Resolume dies.
	HANDLE j = CreateJobObjectW( nullptr, nullptr );
	if( j )
	{
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
		info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject( j, JobObjectExtendedLimitInformation, &info, sizeof( info ) );
	}

	std::wstring dir = Widen( DirName( exe ) );
	STARTUPINFOW si{};
	si.cb = sizeof( si );
	PROCESS_INFORMATION pi{};
	std::vector< wchar_t > buf( cmd.begin(), cmd.end() );
	buf.push_back( 0 );
	BOOL ok = CreateProcessW( wexe.c_str(), buf.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr,
	                          dir.c_str(), &si, &pi );
	if( !ok )
	{
		Log( "CreateProcess(%s) failed: %lu", exe.c_str(), GetLastError() );
		if( j )
			CloseHandle( j );
		return false;
	}
	if( j && !AssignProcessToJobObject( j, pi.hProcess ) )
	{
		Log( "AssignProcessToJobObject failed: %lu (engine will not be killed automatically if Resolume crashes)", GetLastError() );
		CloseHandle( j );
		j = nullptr;
	}
	ResumeThread( pi.hThread );
	CloseHandle( pi.hThread );
	process = pi.hProcess;
	job     = j;
	pid     = pi.dwProcessId;
	started = true;
	exited  = false;
	return true;
}

bool ChildProcess::Running()
{
	if( !started || exited )
		return false;
	if( WaitForSingleObject( (HANDLE)process, 0 ) == WAIT_OBJECT_0 )
		exited = true;
	return !exited;
}

bool ChildProcess::Wait( int ms )
{
	if( !started || exited )
		return true;
	if( WaitForSingleObject( (HANDLE)process, (DWORD)ms ) == WAIT_OBJECT_0 )
		exited = true;
	return exited;
}

void ChildProcess::Kill()
{
	if( !started || exited )
		return;
	if( job )
		TerminateJobObject( (HANDLE)job, 1 );
	else
		TerminateProcess( (HANDLE)process, 1 );
	WaitForSingleObject( (HANDLE)process, 2000 );
	exited = true;
}
#else
bool ChildProcess::Start( const std::string& exe, const std::vector< std::string >& args )
{
	std::vector< char* > argv;
	argv.push_back( const_cast< char* >( exe.c_str() ) );
	for( const auto& a : args )
		argv.push_back( const_cast< char* >( a.c_str() ) );
	argv.push_back( nullptr );

	posix_spawnattr_t attr;
	posix_spawnattr_init( &attr );
	short flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#	if defined( __APPLE__ )
	flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;// do not leak Resolume's file descriptors into the engine
#	endif
	posix_spawnattr_setflags( &attr, flags );
	sigset_t none, all;
	sigemptyset( &none );
	sigfillset( &all );
	posix_spawnattr_setsigmask( &attr, &none );
	posix_spawnattr_setsigdefault( &attr, &all );

	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init( &fa );
	// stdin from /dev/null; stdout/stderr inherited (useful in tests, invisible inside Resolume).
	posix_spawn_file_actions_addopen( &fa, 0, "/dev/null", O_RDONLY, 0 );
#	if defined( __APPLE__ )
	posix_spawn_file_actions_addinherit_np( &fa, 1 );
	posix_spawn_file_actions_addinherit_np( &fa, 2 );
#	endif

	pid_t p = 0;
	int r   = posix_spawn( &p, exe.c_str(), &fa, &attr, argv.data(), environ );
	posix_spawn_file_actions_destroy( &fa );
	posix_spawnattr_destroy( &attr );
	if( r != 0 )
	{
		Log( "posix_spawn(%s) failed: %s", exe.c_str(), std::strerror( r ) );
		return false;
	}
	pid     = (uint64_t)p;
	started = true;
	exited  = false;
	return true;
}

bool ChildProcess::Running()
{
	if( !started || exited )
		return false;
	int status = 0;
	pid_t r    = waitpid( (pid_t)pid, &status, WNOHANG );
	if( r == (pid_t)pid || ( r < 0 && errno == ECHILD ) )
		exited = true;
	return !exited;
}

bool ChildProcess::Wait( int ms )
{
	double end = NowSeconds() + ms / 1000.0;
	while( Running() )
	{
		if( NowSeconds() >= end )
			return false;
		SleepMs( 10 );
	}
	return true;
}

void ChildProcess::Kill()
{
	if( !started || exited )
		return;
	kill( (pid_t)pid, SIGTERM );
	if( !Wait( 1500 ) )
	{
		kill( (pid_t)pid, SIGKILL );
		Wait( 1000 );
	}
	exited = true;
}
#endif

// ---------------------------------------------------------------------------
// Files & paths
// ---------------------------------------------------------------------------
bool FileExists( const std::string& path )
{
#if defined( _WIN32 )
	return GetFileAttributesW( Widen( path ).c_str() ) != INVALID_FILE_ATTRIBUTES;
#else
	struct stat st;
	return stat( path.c_str(), &st ) == 0;
#endif
}

bool MakeDirs( const std::string& path )
{
	if( path.empty() || FileExists( path ) )
		return true;
	std::string parent = DirName( path );
	if( !parent.empty() && parent != path )
		MakeDirs( parent );
#if defined( _WIN32 )
	return CreateDirectoryW( Widen( path ).c_str(), nullptr ) || GetLastError() == ERROR_ALREADY_EXISTS;
#else
	return mkdir( path.c_str(), 0755 ) == 0 || errno == EEXIST;
#endif
}

std::string UserDataDirectory()
{
#if defined( _WIN32 )
	PWSTR p = nullptr;
	std::string base;
	if( SUCCEEDED( SHGetKnownFolderPath( FOLDERID_LocalAppData, 0, nullptr, &p ) ) )
		base = Narrow( p );
	CoTaskMemFree( p );
	if( base.empty() )
		base = LogDirectory();
	return JoinPath( base, "BrowserArena" );
#elif defined( __APPLE__ )
	return GetEnv( "HOME" ) + "/Library/Application Support/BrowserArena";
#else
	std::string x = GetEnv( "XDG_DATA_HOME" );
	if( x.empty() )
		x = GetEnv( "HOME" ) + "/.local/share";
	return x + "/BrowserArena";
#endif
}

std::string ThisModulePath()
{
#if defined( _WIN32 )
	HMODULE mod = nullptr;
	GetModuleHandleExW( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                    (LPCWSTR)(void*)&ThisModulePath, &mod );
	wchar_t buf[ 32768 ];
	DWORD n = GetModuleFileNameW( mod, buf, 32768 );
	return Narrow( std::wstring( buf, n ) );
#else
	Dl_info info{};
	if( dladdr( (void*)&ThisModulePath, &info ) && info.dli_fname )
		return info.dli_fname;
	return std::string();
#endif
}

std::string DirName( const std::string& path )
{
	size_t p = path.find_last_of( "/\\" );
	if( p == std::string::npos )
		return std::string();
	if( p == 0 )
		return path.substr( 0, 1 );
	return path.substr( 0, p );
}

std::string JoinPath( const std::string& a, const std::string& b )
{
	if( a.empty() )
		return b;
	char last = a.back();
	if( last == '/' || last == '\\' )
		return a + b;
#if defined( _WIN32 )
	return a + "\\" + b;
#else
	return a + "/" + b;
#endif
}

LockFile::~LockFile()
{
#if defined( _WIN32 )
	if( handle )
		CloseHandle( (HANDLE)handle );
#else
	if( fd >= 0 )
		::close( fd );
#endif
}

bool LockFile::TryLock( const std::string& path )
{
#if defined( _WIN32 )
	HANDLE h = CreateFileW( Widen( path ).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr );
	if( h == INVALID_HANDLE_VALUE )
		return false;
	handle = h;
	return true;
#else
	int f = ::open( path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644 );
	if( f < 0 )
		return false;
	if( flock( f, LOCK_EX | LOCK_NB ) != 0 )
	{
		::close( f );
		return false;
	}
	fd = f;
	return true;
#endif
}

double NowSeconds()
{
	return std::chrono::duration< double >( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

void SleepMs( int ms )
{
	std::this_thread::sleep_for( std::chrono::milliseconds( ms ) );
}

}// namespace ba
