// BrowserArenaEngine entry point (macOS). Chromium's helper processes run from the
// "BrowserArenaEngine Helper*.app" bundles (process_helper_mac.cpp).
#import <Cocoa/Cocoa.h>

#include "Engine.h"
#include "include/cef_app.h"
#include "include/cef_application_mac.h"
#include "include/wrapper/cef_library_loader.h"

// CEF requires the NSApplication to implement CefAppProtocol.
@interface EngineApplication : NSApplication <CefAppProtocol>
{
@private
	BOOL handlingSendEvent_;
}
@end

@implementation EngineApplication
- (BOOL)isHandlingSendEvent
{
	return handlingSendEvent_;
}
- (void)setHandlingSendEvent:(BOOL)handlingSendEvent
{
	handlingSendEvent_ = handlingSendEvent;
}
- (void)sendEvent:(NSEvent*)event
{
	CefScopedSendingEvent sendingEventScoper;
	[super sendEvent:event];
}
@end

int main( int argc, char* argv[] )
{
	CefScopedLibraryLoader libraryLoader;
	if( !libraryLoader.LoadInMain() )
		return 1;

	CefMainArgs mainArgs( argc, argv );
	ba::EngineOptions options;
	if( !ba::ParseEngineOptions( argc, argv, options ) )
	{
		fprintf( stderr, "BrowserArenaEngine is started by the Browser Arena plugin.\n" );
		return 1;
	}
	int result = 0;
	@autoreleasepool
	{
		[EngineApplication sharedApplication];
		// No Dock icon, no menu bar: the engine is invisible.
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];

		if( !ba::EngineAttach( options ) )
			return 2;
		CefRefPtr< ba::EngineApp > app = new ba::EngineApp( options );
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
	}
	return result;
}
