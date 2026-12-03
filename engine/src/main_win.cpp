// BrowserArenaEngine entry point (Windows). The same executable also runs Chromium's helper processes.
#include <windows.h>
#include <shellapi.h>

#include "Engine.h"
#include "include/cef_app.h"

#include <string>
#include <vector>

int APIENTRY wWinMain( HINSTANCE hInstance, HINSTANCE, LPWSTR, int )
{
	CefMainArgs mainArgs( hInstance );

	int argc     = 0;
	LPWSTR* wargv = CommandLineToArgvW( GetCommandLineW(), &argc );
	std::vector< std::string > args;
	for( int i = 0; i < argc; ++i )
		args.push_back( ba::Narrow( wargv[ i ] ) );
	LocalFree( wargv );
	std::vector< const char* > argv;
	for( const auto& a : args )
		argv.push_back( a.c_str() );

	ba::EngineOptions options;
	bool isEngine = ba::ParseEngineOptions( (int)argv.size(), argv.data(), options );

	CefRefPtr< ba::EngineApp > app = new ba::EngineApp( options );
	int code                       = CefExecuteProcess( mainArgs, app.get(), nullptr );
	if( code >= 0 )
		return code;// a Chromium helper process finished
	if( !isEngine )
	{
		MessageBoxW( nullptr, L"BrowserArenaEngine is started automatically by the Browser Arena plugin in Resolume.",
		             L"Browser Arena", MB_OK | MB_ICONINFORMATION );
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
