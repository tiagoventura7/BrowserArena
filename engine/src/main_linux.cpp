// BrowserArenaEngine entry point (Linux: used only for automated tests; Resolume does not run on Linux).
#include "Engine.h"
#include "include/cef_app.h"

#include <cstdio>

int main( int argc, char* argv[] )
{
	CefMainArgs mainArgs( argc, argv );
	ba::EngineOptions options;
	bool isEngine = ba::ParseEngineOptions( argc, argv, options );

	CefRefPtr< ba::EngineApp > app = new ba::EngineApp( options );
	int code                       = CefExecuteProcess( mainArgs, app.get(), nullptr );
	if( code >= 0 )
		return code;
	if( !isEngine )
	{
		std::fprintf( stderr, "BrowserArenaEngine is started by the Browser Arena plugin.\n" );
		return 1;
	}
	if( !ba::EngineAttach( options ) )
		return 2;

	CefSettings settings;
	ba::EngineFillSettings( settings );
	if( !CefInitialize( mainArgs, settings, app.get(), nullptr ) )
	{
		ba::Log( "CefInitialize failed (exit code %d)", CefGetExitCode() );
		ba::EngineDetach();
		return 3;
	}
	CefRunMessageLoop();
	ba::EngineDetach();
	CefShutdown();
	return 0;
}
