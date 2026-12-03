#include "Engine.h"
#include "common/Url.h"

#include "include/cef_browser.h"
#include "include/cef_task.h"
#include "include/cef_version.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ba
{
// ---------------------------------------------------------------------------
// State (UI thread only)
// ---------------------------------------------------------------------------
namespace
{
SharedMemory gShm;
EngineOptions gOptions;
LockFile gProfileLock;
std::string gProfileDir;

Header* H()
{
	return (Header*)gShm.Data();
}

std::string Base64( const std::string& in )
{
	static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	size_t i = 0;
	for( ; i + 2 < in.size(); i += 3 )
	{
		uint32_t v = ( (uint8_t)in[ i ] << 16 ) | ( (uint8_t)in[ i + 1 ] << 8 ) | (uint8_t)in[ i + 2 ];
		out += t[ v >> 18 ], out += t[ ( v >> 12 ) & 63 ], out += t[ ( v >> 6 ) & 63 ], out += t[ v & 63 ];
	}
	if( i + 1 == in.size() )
	{
		uint32_t v = (uint8_t)in[ i ] << 16;
		out += t[ v >> 18 ], out += t[ ( v >> 12 ) & 63 ], out += "==";
	}
	else if( i + 2 == in.size() )
	{
		uint32_t v = ( (uint8_t)in[ i ] << 16 ) | ( (uint8_t)in[ i + 1 ] << 8 );
		out += t[ v >> 18 ], out += t[ ( v >> 12 ) & 63 ], out += t[ ( v >> 6 ) & 63 ], out += '=';
	}
	return out;
}

std::string HtmlEscape( const std::string& s )
{
	std::string r;
	for( char c : s )
	{
		switch( c )
		{
		case '<': r += "&lt;"; break;
		case '>': r += "&gt;"; break;
		case '&': r += "&amp;"; break;
		case '"': r += "&quot;"; break;
		default: r += c;
		}
	}
	return r;
}

class Engine;
Engine* gEngine = nullptr;

class TickTask : public CefTask
{
public:
	void Execute() override;
	IMPLEMENT_REFCOUNTING( TickTask );
};

class EngineClient : public CefClient,
                     public CefRenderHandler,
                     public CefLifeSpanHandler,
                     public CefLoadHandler,
                     public CefDisplayHandler,
                     public CefJSDialogHandler
{
public:
	CefRefPtr< CefRenderHandler > GetRenderHandler() override
	{
		return this;
	}
	CefRefPtr< CefLifeSpanHandler > GetLifeSpanHandler() override
	{
		return this;
	}
	CefRefPtr< CefLoadHandler > GetLoadHandler() override
	{
		return this;
	}
	CefRefPtr< CefDisplayHandler > GetDisplayHandler() override
	{
		return this;
	}
	CefRefPtr< CefJSDialogHandler > GetJSDialogHandler() override
	{
		return this;
	}

	// CefRenderHandler
	void GetViewRect( CefRefPtr< CefBrowser > browser, CefRect& rect ) override;
	void OnPaint( CefRefPtr< CefBrowser > browser, PaintElementType type, const RectList& dirtyRects, const void* buffer, int width,
	              int height ) override;

	// CefLifeSpanHandler
#if CEF_VERSION_MAJOR >= 133
	bool OnBeforePopup( CefRefPtr< CefBrowser > browser, CefRefPtr< CefFrame > frame, int popup_id, const CefString& target_url,
	                    const CefString& target_frame_name, WindowOpenDisposition target_disposition, bool user_gesture,
	                    const CefPopupFeatures& popupFeatures, CefWindowInfo& windowInfo, CefRefPtr< CefClient >& client,
	                    CefBrowserSettings& settings, CefRefPtr< CefDictionaryValue >& extra_info, bool* no_javascript_access ) override
#else
	bool OnBeforePopup( CefRefPtr< CefBrowser > browser, CefRefPtr< CefFrame > frame, const CefString& target_url,
	                    const CefString& target_frame_name, WindowOpenDisposition target_disposition, bool user_gesture,
	                    const CefPopupFeatures& popupFeatures, CefWindowInfo& windowInfo, CefRefPtr< CefClient >& client,
	                    CefBrowserSettings& settings, CefRefPtr< CefDictionaryValue >& extra_info, bool* no_javascript_access ) override
#endif
	{
		// Never open new windows on a show machine: follow the link in the same page instead.
		std::string url = target_url.ToString();
		Log( "popup blocked, opening in the page: %s", url.c_str() );
		if( frame && !url.empty() )
			frame->LoadURL( url );
		return true;
	}
	void OnAfterCreated( CefRefPtr< CefBrowser > browser ) override;
	void OnBeforeClose( CefRefPtr< CefBrowser > browser ) override;

	// CefLoadHandler
	void OnLoadingStateChange( CefRefPtr< CefBrowser > browser, bool isLoading, bool canGoBack, bool canGoForward ) override;
	void OnLoadStart( CefRefPtr< CefBrowser > browser, CefRefPtr< CefFrame > frame, TransitionType transition_type ) override;
	void OnLoadEnd( CefRefPtr< CefBrowser > browser, CefRefPtr< CefFrame > frame, int httpStatusCode ) override;
	void OnLoadError( CefRefPtr< CefBrowser > browser, CefRefPtr< CefFrame > frame, ErrorCode errorCode, const CefString& errorText,
	                  const CefString& failedUrl ) override;

	// CefDisplayHandler
	bool OnConsoleMessage( CefRefPtr< CefBrowser > browser, cef_log_severity_t level, const CefString& message, const CefString& source,
	                       int line ) override
	{
		if( level >= LOGSEVERITY_ERROR )
			Log( "console: %s (%s:%d)", message.ToString().c_str(), source.ToString().c_str(), line );
		return true;
	}
	void OnLoadingProgressChange( CefRefPtr< CefBrowser > browser, double progress ) override
	{
		if( H() )
			H()->loadingProgress.store( (uint32_t)std::lround( progress * 100.0 ) );
	}

	// CefJSDialogHandler: alert()/confirm()/prompt() would block the page forever.
	bool OnJSDialog( CefRefPtr< CefBrowser > browser, const CefString& origin_url, JSDialogType dialog_type, const CefString& message_text,
	                 const CefString& default_prompt_text, CefRefPtr< CefJSDialogCallback > callback, bool& suppress_message ) override
	{
		Log( "JavaScript dialog suppressed: %s", message_text.ToString().c_str() );
		suppress_message = true;
		return false;
	}
	bool OnBeforeUnloadDialog( CefRefPtr< CefBrowser > browser, const CefString& message_text, bool is_reload,
	                           CefRefPtr< CefJSDialogCallback > callback ) override
	{
		callback->Continue( true, CefString() );
		return true;
	}

	IMPLEMENT_REFCOUNTING( EngineClient );
};

class Engine
{
public:
	void Start()
	{
		ReadControl( H(), control, controlSeq );
		applied = control;
		client  = new EngineClient();
		CreateBrowser();
		CefPostDelayedTask( TID_UI, new TickTask(), 10 );
	}

	void CreateBrowser()
	{
		CefWindowInfo wi;
		wi.SetAsWindowless( kNullWindowHandle );
		CefBrowserSettings bs;
		bs.windowless_frame_rate = FrameRate();
		bs.background_color      = control.transparent ? CefColorSetARGB( 0, 0, 0, 0 ) : CefColorSetARGB( 255, 255, 255, 255 );
		createdTransparent       = control.transparent != 0;
		std::string url          = control.url[ 0 ] ? control.url : "about:blank";
		Log( "creating browser %ux%u @ %d fps, transparent=%d: %s", control.width, control.height, FrameRate(), (int)createdTransparent,
		     url.c_str() );
		H()->engineState.store( STATE_LOADING );
		if( !CefBrowserHost::CreateBrowser( wi, client, url, bs, nullptr, nullptr ) )
		{
			Log( "CreateBrowser failed" );
			H()->engineState.store( STATE_ERROR );
		}
		lastLoadTime = NowSeconds();
	}

	int FrameRate() const
	{
		int f = (int)std::lround( control.fps );
		return f < 1 ? 1 : f > 60 ? 60 : f;
	}

	void GetViewRect( CefRect& rect ) const
	{
		int w = (int)control.width, h = (int)control.height;
		if( w < 16 || h < 16 || (size_t)w * (size_t)h > kMaxPixels )
			w = 1280, h = 720;
		rect = CefRect( 0, 0, w, h );
	}

	void OnPaint( const void* buffer, int width, int height )
	{
		if( !H() || width <= 0 || height <= 0 )
			return;
		WriteFrame( gShm.Data(), buffer, (uint32_t)width, (uint32_t)height, (size_t)width * 4 );
		if( H()->engineState.load() != STATE_ERROR )
			H()->engineState.store( STATE_READY );
	}

	void OnAfterCreated( CefRefPtr< CefBrowser > b )
	{
		browser = b;
		ApplyHostSettings( true );
	}

	void OnBeforeClose( CefRefPtr< CefBrowser > b )
	{
		if( browser && browser->IsSame( b ) )
			browser = nullptr;
		if( quitting )
		{
			Log( "browser closed, quitting" );
			CefQuitMessageLoop();
		}
		else if( recreate )
		{
			recreate = false;
			CreateBrowser();
		}
	}

	void OnLoadStart( CefRefPtr< CefFrame > frame )
	{
		if( frame->IsMain() )
			InjectCss( frame );
	}

	void OnLoadEnd( CefRefPtr< CefFrame > frame, int status )
	{
		if( !frame->IsMain() )
			return;
		std::string url = frame->GetURL().ToString();
		if( url.rfind( "data:text/html;charset=utf-8;base64,", 0 ) != 0 )
		{
			Log( "loaded (%d): %s", status, url.c_str() );
			errorShown = false;
			H()->lastError.store( 0 );
		}
		if( browser )
			browser->GetHost()->SetZoomLevel( ZoomLevel() );// zoom is per host name in Chromium: re-apply
		InjectCss( frame );
		if( control.scrollCounter > 0 )
			ApplyScroll( frame );
		if( control.script[ 0 ] )
			frame->ExecuteJavaScript( control.script, frame->GetURL(), 0 );
	}

	void OnLoadError( CefRefPtr< CefFrame > frame, int code, const std::string& text, const std::string& failedUrl )
	{
		if( !frame->IsMain() || code == ERR_ABORTED )
			return;
		Log( "load error %d (%s): %s", code, text.c_str(), failedUrl.c_str() );
		H()->lastError.store( code );
		errorShown     = true;
		errorRetryTime = NowSeconds() + 10.0;
		std::string html =
			"<!DOCTYPE html><html><head><meta charset='utf-8'><style>html,body{margin:0;height:100%;background:#111;color:#ddd;"
			"font:24px -apple-system,Segoe UI,Helvetica,Arial,sans-serif;display:flex;align-items:center;justify-content:center;"
			"text-align:center}small{display:block;margin-top:12px;color:#888;font-size:16px}</style></head><body><div>"
			"Browser Arena: n&atilde;o foi poss&iacute;vel abrir a p&aacute;gina<small>" +
			HtmlEscape( failedUrl ) + "<br>" + HtmlEscape( text ) + " (" + std::to_string( code ) +
			")<br>Nova tentativa a cada 10 s</small></div></body></html>";
		frame->LoadURL( "data:text/html;charset=utf-8;base64," + Base64( html ) );
	}

	void Tick()
	{
		Header* h  = H();
		double now = NowSeconds();

		if( !quitting && ( h->quit.load() || ( now - lastHostCheck > 0.5 && !HostAlive( now ) ) ) )
		{
			Quit( h->quit.load() ? "plugin asked to quit" : "Resolume is gone" );
		}
		if( quitting )
		{
			if( now - quitStarted > 5.0 )
			{
				Log( "browser did not close in time, forcing quit" );
				CefQuitMessageLoop();
				return;
			}
			CefPostDelayedTask( TID_UI, new TickTask(), 20 );
			return;
		}

		if( ReadControl( h, control, controlSeq ) && browser && !recreate )
			Apply();

		// Hide the page while the plugin is not drawing (clip not playing): saves CPU/GPU, keeps the page loaded.
		uint64_t hb = h->heartbeat.load();
		if( hb != lastHeartbeat )
		{
			lastHeartbeat     = hb;
			lastHeartbeatTime = now;
			if( hidden && browser )
			{
				hidden = false;
				browser->GetHost()->WasHidden( false );
				browser->GetHost()->Invalidate( PET_VIEW );
			}
		}
		else if( !hidden && browser && now - lastHeartbeatTime > 2.0 )
		{
			hidden = true;
			browser->GetHost()->WasHidden( true );
		}

		if( browser && !recreate )
		{
			if( errorShown && now >= errorRetryTime )
			{
				errorRetryTime = now + 10.0;
				LoadCurrentUrl();
			}
			else if( control.autoReloadSeconds > 0.5f && now - lastLoadTime >= control.autoReloadSeconds )
			{
				Log( "auto reload" );
				ReloadPage();
			}
		}
		CefPostDelayedTask( TID_UI, new TickTask(), hidden ? 50 : 10 );
	}

	void Quit( const char* why )
	{
		Log( "quitting: %s", why );
		quitting    = true;
		quitStarted = NowSeconds();
		if( browser )
			browser->GetHost()->CloseBrowser( true );
		else
			CefQuitMessageLoop();
	}

private:
	bool HostAlive( double now )
	{
		lastHostCheck = now;
		return gOptions.hostPid == 0 || ProcessAlive( gOptions.hostPid );
	}

	double ZoomLevel() const
	{
		double z = control.zoom > 0.05f ? control.zoom : 1.0;
		return std::log( z ) / std::log( 1.2 );// Chromium: zoom factor = 1.2 ^ level
	}

	void ApplyHostSettings( bool all )
	{
		if( !browser )
			return;
		CefRefPtr< CefBrowserHost > host = browser->GetHost();
		if( all || control.muted != applied.muted )
			host->SetAudioMuted( control.muted != 0 );
		if( all || control.fps != applied.fps )
			host->SetWindowlessFrameRate( FrameRate() );
		if( all || control.zoom != applied.zoom )
			host->SetZoomLevel( ZoomLevel() );
		if( all || control.width != applied.width || control.height != applied.height )
			host->WasResized();
	}

	void Apply()
	{
		if( ( control.transparent != 0 ) != createdTransparent )
		{
			// The background colour is fixed when the browser is created.
			Log( "transparency changed, recreating the browser" );
			applied  = control;
			recreate = true;
			browser->GetHost()->CloseBrowser( true );
			return;
		}
		ApplyHostSettings( false );
		CefRefPtr< CefFrame > frame = browser->GetMainFrame();
		if( std::strcmp( control.url, applied.url ) != 0 )
		{
			Log( "navigate: %s", control.url );
			LoadCurrentUrl();
		}
		else if( control.reloadCounter != applied.reloadCounter )
		{
			Log( "reload" );
			ReloadPage();
		}
		else if( frame )
		{
			if( std::strcmp( control.css, applied.css ) != 0 || control.hideScrollbars != applied.hideScrollbars )
				InjectCss( frame );
			if( control.scrollCounter != applied.scrollCounter )
				ApplyScroll( frame );
			if( std::strcmp( control.script, applied.script ) != 0 && control.script[ 0 ] )
				frame->ExecuteJavaScript( control.script, frame->GetURL(), 0 );
		}
		applied = control;
	}

	void LoadCurrentUrl()
	{
		CefRefPtr< CefFrame > frame = browser->GetMainFrame();
		if( frame )
			frame->LoadURL( control.url[ 0 ] ? control.url : "about:blank" );
		lastLoadTime = NowSeconds();
		H()->engineState.store( STATE_LOADING );
	}

	void ReloadPage()
	{
		CefRefPtr< CefFrame > frame = browser->GetMainFrame();
		if( errorShown || !frame || frame->GetURL().ToString() != control.url )
			LoadCurrentUrl();
		else
		{
			browser->ReloadIgnoreCache();
			lastLoadTime = NowSeconds();
		}
	}

	void InjectCss( CefRefPtr< CefFrame > frame )
	{
		std::string css;
		if( control.hideScrollbars )
			css += "::-webkit-scrollbar{display:none!important;width:0!important;height:0!important}"
			       "html{scrollbar-width:none!important}";
		if( control.transparent )
			css += "html,body{background:transparent!important;background-color:transparent!important}";
		css += control.css;
		std::string js = "(function(){var id='__browser_arena_css';var s=document.getElementById(id);"
		                 "if(!s){s=document.createElement('style');s.id=id;"
		                 "(document.head||document.documentElement).appendChild(s);}s.textContent=" +
		                 JsString( css ) + ";})();";
		frame->ExecuteJavaScript( js, frame->GetURL(), 0 );
	}

	void ApplyScroll( CefRefPtr< CefFrame > frame )
	{
		char js[ 256 ];
		std::snprintf( js, sizeof( js ),
		               "(function(){var e=document.scrollingElement||document.documentElement;"
		               "e.scrollTop=%.5f*Math.max(0,e.scrollHeight-window.innerHeight);})();",
		               (double)control.scroll );
		frame->ExecuteJavaScript( js, frame->GetURL(), 0 );
	}

	CefRefPtr< EngineClient > client;
	CefRefPtr< CefBrowser > browser;
	ControlData control{};
	ControlData applied{};
	uint32_t controlSeq      = 0;
	bool createdTransparent  = false;
	bool recreate            = false;
	bool quitting            = false;
	double quitStarted       = 0;
	bool hidden              = false;
	uint64_t lastHeartbeat   = 0;
	double lastHeartbeatTime = 0;
	double lastHostCheck     = 0;
	double lastLoadTime      = 0;
	bool errorShown          = false;
	double errorRetryTime    = 0;
};

void TickTask::Execute()
{
	if( gEngine )
		gEngine->Tick();
}

void EngineClient::GetViewRect( CefRefPtr< CefBrowser >, CefRect& rect )
{
	if( gEngine )
		gEngine->GetViewRect( rect );
	else
		rect = CefRect( 0, 0, 1280, 720 );
}
void EngineClient::OnPaint( CefRefPtr< CefBrowser >, PaintElementType type, const RectList&, const void* buffer, int width, int height )
{
	if( gEngine && type == PET_VIEW )
		gEngine->OnPaint( buffer, width, height );
}
void EngineClient::OnAfterCreated( CefRefPtr< CefBrowser > browser )
{
	if( gEngine )
		gEngine->OnAfterCreated( browser );
}
void EngineClient::OnBeforeClose( CefRefPtr< CefBrowser > browser )
{
	if( gEngine )
		gEngine->OnBeforeClose( browser );
}
void EngineClient::OnLoadingStateChange( CefRefPtr< CefBrowser >, bool isLoading, bool, bool )
{
	if( H() && isLoading )
		H()->engineState.store( STATE_LOADING );
}
void EngineClient::OnLoadStart( CefRefPtr< CefBrowser >, CefRefPtr< CefFrame > frame, TransitionType )
{
	if( gEngine )
		gEngine->OnLoadStart( frame );
}
void EngineClient::OnLoadEnd( CefRefPtr< CefBrowser >, CefRefPtr< CefFrame > frame, int httpStatusCode )
{
	if( gEngine )
		gEngine->OnLoadEnd( frame, httpStatusCode );
}
void EngineClient::OnLoadError( CefRefPtr< CefBrowser >, CefRefPtr< CefFrame > frame, ErrorCode errorCode, const CefString& errorText,
                                const CefString& failedUrl )
{
	if( gEngine )
		gEngine->OnLoadError( frame, (int)errorCode, errorText.ToString(), failedUrl.ToString() );
}

}// namespace

// ---------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------
bool ParseEngineOptions( int argc, const char* const* argv, EngineOptions& out )
{
	for( int i = 1; i < argc; ++i )
	{
		std::string a = argv[ i ] ? argv[ i ] : "";
		if( a.rfind( "--ba-shm=", 0 ) == 0 )
			out.shmName = a.substr( 9 );
		else if( a.rfind( "--ba-host-pid=", 0 ) == 0 )
			out.hostPid = std::strtoull( a.c_str() + 14, nullptr, 10 );
	}
	return !out.shmName.empty();
}

bool EngineAttach( const EngineOptions& o )
{
	SetLogName( "BrowserArenaEngine.log" );
	gOptions = o;
	if( !gShm.Open( o.shmName, TotalBytes() ) )
		return false;
	Header* h = H();
	if( h->magic != kMagic || h->version != kProtocolVersion || h->totalBytes != TotalBytes() )
	{
		Log( "shared memory %s has the wrong format (plugin and engine versions differ?)", o.shmName.c_str() );
		gShm.Close();
		return false;
	}

	// One browser profile folder per running engine (Chromium refuses to share one between processes).
	// Slots are reused, so cookies and logins survive restarts.
	std::string base = JoinPath( UserDataDirectory(), "Profiles" );
	for( int i = 1; i <= 64 && gProfileDir.empty(); ++i )
	{
		std::string dir = JoinPath( base, std::to_string( i ) );
		MakeDirs( dir );
		if( gProfileLock.TryLock( JoinPath( dir, "browserarena.lock" ) ) )
			gProfileDir = dir;
	}
	if( gProfileDir.empty() )
		Log( "no free profile folder, using an in-memory profile" );

	h->enginePid.store( CurrentPid() );
	h->engineState.store( STATE_STARTING );
	h->engineAttached.store( 1 );
	Log( "BrowserArenaEngine %s (CEF %s) attached to %s, host pid %llu, profile %s", BA_VERSION, CEF_VERSION, o.shmName.c_str(),
	     (unsigned long long)o.hostPid, gProfileDir.c_str() );
	return true;
}

void EngineFillSettings( CefSettings& s )
{
	s.no_sandbox                   = true;
	s.windowless_rendering_enabled = true;
	s.multi_threaded_message_loop  = false;
	s.log_severity                 = LOGSEVERITY_WARNING;
	CefString( &s.log_file )       = JoinPath( LogDirectory(), "BrowserArenaEngine-cef.log" );
	if( !gProfileDir.empty() )
	{
		CefString( &s.root_cache_path ) = gProfileDir;
		CefString( &s.cache_path )      = gProfileDir;
	}
}

void EngineDetach()
{
	delete gEngine;
	gEngine = nullptr;
	if( H() )
		H()->engineState.store( STATE_EXITED );
	gShm.Close();
	Log( "engine stopped" );
}

EngineApp::EngineApp( const EngineOptions& o ) : options( o )
{
}

void EngineApp::OnBeforeCommandLineProcessing( const CefString& process_type, CefRefPtr< CefCommandLine > cl )
{
	if( !process_type.empty() )
		return;
	cl->AppendSwitchWithValue( "autoplay-policy", "no-user-gesture-required" );
	cl->AppendSwitch( "disable-background-timer-throttling" );
	cl->AppendSwitch( "disable-renderer-backgrounding" );
	cl->AppendSwitch( "disable-backgrounding-occluded-windows" );
	cl->AppendSwitch( "allow-file-access-from-files" );
	cl->AppendSwitch( "no-first-run" );
	cl->AppendSwitch( "disable-component-update" );
#if defined( __APPLE__ )
	cl->AppendSwitch( "use-mock-keychain" );// no keychain password prompts
#endif
}

void EngineApp::OnContextInitialized()
{
	gEngine = new Engine();
	gEngine->Start();
}

}// namespace ba
