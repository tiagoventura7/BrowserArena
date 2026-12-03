// Plugin side of the connection to BrowserArenaEngine: starts / restarts the engine process, owns the shared
// memory, publishes control values and hands out the newest frame.
#pragma once
#include "../common/Platform.h"
#include "../common/Protocol.h"
#include <string>

namespace ba
{
class EngineLink
{
public:
	EngineLink();
	~EngineLink();

	/// Publishes new control values (only touches shared memory when something changed).
	void SetControl( const ControlData& c );

	/// Call once per rendered frame: keeps the engine alive, restarts it after a crash, sends the heartbeat.
	void Tick();

	struct Frame
	{
		const unsigned char* pixels = nullptr;// BGRA, premultiplied, top row first
		uint32_t width = 0, height = 0;
		uint64_t id = 0;
	};
	/// If a frame newer than the last acquired one exists, locks it and returns true. Call ReleaseFrame() after use.
	bool AcquireNewFrame( Frame& out );
	void ReleaseFrame();

	/// Stops the engine (and forgets the frames). The next Tick() starts it again.
	void Stop();

	uint32_t State() const;
	const std::string& EnginePath() const
	{
		return enginePath;
	}
	/// Where the plugin looks for the engine (used for the "not found" log message).
	static std::string FindEngine( std::string* searched = nullptr );

private:
	bool StartEngine();
	Header* H() const
	{
		return (Header*)shm.Data();
	}

	SharedMemory shm;
	ChildProcess proc;
	ControlData control{};
	bool haveControl     = false;
	std::string enginePath;
	double startedAt     = 0;
	double nextStartTime = 0;
	int failures         = 0;
	bool reachedReady    = false;
	bool reading         = false;
	uint64_t lastFrameId = 0;
	bool missingLogged   = false;
};

}// namespace ba
