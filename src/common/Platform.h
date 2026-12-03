// Small platform layer shared by the plugin and the engine: logging, shared memory, paths, processes.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ba
{
// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

/// Sets the log file name ("BrowserArena.log" / "BrowserArenaEngine.log"). The file lives in
/// %TEMP% (Windows), ~/Library/Logs (macOS) or /tmp (Linux).
void SetLogName( const char* fileName );
void Log( const char* fmt, ... )
#if defined( __GNUC__ )
	__attribute__( ( format( printf, 1, 2 ) ) )
#endif
	;
std::string LogDirectory();

// ---------------------------------------------------------------------------
// Shared memory
// ---------------------------------------------------------------------------
class SharedMemory
{
public:
	SharedMemory() = default;
	~SharedMemory();
	SharedMemory( const SharedMemory& ) = delete;
	SharedMemory& operator=( const SharedMemory& ) = delete;

	bool Create( const std::string& name, size_t size );
	bool Open( const std::string& name, size_t size );
	/// Removes the name from the system (POSIX). The mapping stays valid. No-op on Windows.
	void Unlink();
	void Close();

	void* Data() const
	{
		return data;
	}
	size_t Size() const
	{
		return size;
	}
	const std::string& Name() const
	{
		return name;
	}

private:
	void* data  = nullptr;
	size_t size = 0;
	std::string name;
	bool owner    = false;
	bool unlinked = false;
#if defined( _WIN32 )
	void* handle = nullptr;
#else
	int fd = -1;
#endif
};

/// A name that is unique on this machine, valid for SharedMemory (short enough for macOS).
std::string MakeSharedMemoryName();

// ---------------------------------------------------------------------------
// Processes
// ---------------------------------------------------------------------------
uint64_t CurrentPid();
bool ProcessAlive( uint64_t pid );

class ChildProcess
{
public:
	ChildProcess() = default;
	~ChildProcess();
	ChildProcess( const ChildProcess& ) = delete;
	ChildProcess& operator=( const ChildProcess& ) = delete;

	/// Starts `exe` with `args` (not including argv[0]). UTF-8.
	bool Start( const std::string& exe, const std::vector< std::string >& args );
	bool Running();
	/// Waits up to `ms` for the process to exit. Returns true if it has exited.
	bool Wait( int ms );
	void Kill();
	/// Kills the process if still running and forgets it.
	void Reset();
	uint64_t Pid() const
	{
		return pid;
	}
	bool Started() const
	{
		return started;
	}

private:
	bool started = false;
	uint64_t pid = 0;
#if defined( _WIN32 )
	void* process = nullptr;
	void* job     = nullptr;
#endif
	bool exited = false;
};

// ---------------------------------------------------------------------------
// Files & paths
// ---------------------------------------------------------------------------
bool FileExists( const std::string& path );
bool MakeDirs( const std::string& path );
std::string GetEnv( const char* name );
/// Directory for persistent per-user data: %LOCALAPPDATA%\BrowserArena,
/// ~/Library/Application Support/BrowserArena, ~/.local/share/BrowserArena.
std::string UserDataDirectory();
/// Full path of the binary (DLL / bundle executable / .so) containing this code.
std::string ThisModulePath();
std::string DirName( const std::string& path );
std::string JoinPath( const std::string& a, const std::string& b );

/// Holds an exclusive lock file for the lifetime of the object (used for browser profile slots).
class LockFile
{
public:
	~LockFile();
	bool TryLock( const std::string& path );

private:
#if defined( _WIN32 )
	void* handle = nullptr;
#else
	int fd = -1;
#endif
};

double NowSeconds();// monotonic
void SleepMs( int ms );

#if defined( _WIN32 )
std::wstring Widen( const std::string& s );
std::string Narrow( const std::wstring& s );
#endif

}// namespace ba
