// BrowserArenaEngine: renders one web page off-screen with CEF and publishes the frames through the shared
// memory created by the Browser Arena plugin. Everything here runs on the CEF UI thread.
#pragma once
#include "include/cef_app.h"
#include "include/cef_client.h"

#include "common/Platform.h"
#include "common/Protocol.h"

#include <string>

namespace ba
{
/// Command-line options passed by the plugin.
struct EngineOptions
{
	std::string shmName;
	uint64_t hostPid = 0;
};
/// Parses --ba-shm=NAME and --ba-host-pid=PID. Returns false if --ba-shm is missing.
bool ParseEngineOptions( int argc, const char* const* argv, EngineOptions& out );

class EngineApp : public CefApp, public CefBrowserProcessHandler
{
public:
	explicit EngineApp( const EngineOptions& o );

	CefRefPtr< CefBrowserProcessHandler > GetBrowserProcessHandler() override
	{
		return this;
	}
	void OnBeforeCommandLineProcessing( const CefString& process_type, CefRefPtr< CefCommandLine > command_line ) override;
	void OnContextInitialized() override;

private:
	EngineOptions options;
	IMPLEMENT_REFCOUNTING( EngineApp );
};

/// Opens the shared memory and checks it. Must be called before CefInitialize (the profile folder and the
/// log file depend on it). Returns false when the engine should exit.
bool EngineAttach( const EngineOptions& o );
/// Fills CEF settings shared by all platforms (cache/profile folder, logging, off-screen rendering).
void EngineFillSettings( CefSettings& settings );
/// Marks the engine as gone in the shared memory and releases it.
void EngineDetach();

}// namespace ba
