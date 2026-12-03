#include "BrowserArena.h"
#include "../common/Url.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace ba;

static CFFGLPluginInfo PluginInfo(
	PluginFactory< BrowserArena >,                          // Create method
	"BRAR",                                                 // Plugin unique ID (4 chars)
	"Browser Arena",                                        // Plugin name
	2,                                                      // API major version number
	1,                                                      // API minor version number
	1,                                                      // Plugin major version number
	0,                                                      // Plugin minor version number
	FF_SOURCE,                                              // Plugin type
	"Shows a live web page (URL or local HTML file) as a source",// Plugin description
	"Browser Arena by Tiago Ventura - uses Chromium Embedded Framework"// About
);

struct Resolution
{
	const char* name;
	int w, h;// 0 = composition size, -1 = half composition
};
static const Resolution kResolutions[] = {
	{ "Composition", 0, 0 },          { "Half composition", -1, -1 }, { "1280 x 720", 1280, 720 },
	{ "1920 x 1080", 1920, 1080 },    { "2560 x 1440", 2560, 1440 },  { "3840 x 2160", 3840, 2160 },
	{ "1080 x 1920 (vertical)", 1080, 1920 }, { "720 x 1280 (vertical)", 720, 1280 }, { "1024 x 768", 1024, 768 },
	{ "1080 x 1080 (square)", 1080, 1080 },
};
static const int kResolutionCount = (int)( sizeof( kResolutions ) / sizeof( kResolutions[ 0 ] ) );

enum Fit
{
	FIT_STRETCH = 0,
	FIT_FIT,
	FIT_FILL,
	FIT_ORIGINAL,
	FIT_COUNT
};
static const char* kFitNames[ FIT_COUNT ] = { "Stretch", "Fit (letterbox)", "Fill (crop)", "Original size" };

static const char* kVS = R"(#version 410 core
uniform vec4 uRect; // x0, y0, x1, y1 in clip space
out vec2 vUV;
void main()
{
	vec2 c = vec2( ( gl_VertexID & 1 ) != 0 ? 1.0 : 0.0, ( gl_VertexID & 2 ) != 0 ? 1.0 : 0.0 );
	vUV = vec2( c.x, 1.0 - c.y ); // the page buffer is top row first
	gl_Position = vec4( mix( uRect.xy, uRect.zw, c ), 0.0, 1.0 );
}
)";

static const char* kFS = R"(#version 410 core
uniform sampler2D uTex;
in vec2 vUV;
out vec4 fragColor;
void main()
{
	fragColor = texture( uTex, vUV ); // premultiplied alpha, as Chromium renders it
}
)";

static GLuint Compile( GLenum type, const char* src )
{
	GLuint s = glCreateShader( type );
	glShaderSource( s, 1, &src, nullptr );
	glCompileShader( s );
	GLint ok = 0;
	glGetShaderiv( s, GL_COMPILE_STATUS, &ok );
	if( !ok )
	{
		char log[ 2048 ] = {};
		glGetShaderInfoLog( s, sizeof( log ) - 1, nullptr, log );
		Log( "shader compile failed: %s", log );
		glDeleteShader( s );
		return 0;
	}
	return s;
}

// ---------------------------------------------------------------------------

BrowserArena::BrowserArena()
{
	SetLogName( "BrowserArena.log" );
	SetMinInputs( 0 );
	SetMaxInputs( 0 );

	auto evt = [ & ]( Param p, const char* name, const char* group ) {
		SetParamInfo( p, name, FF_TYPE_EVENT, false );
		SetParamGroup( p, group );
	};
	auto boolean = [ & ]( Param p, const char* name, bool def, const char* group ) {
		SetParamInfo( p, name, FF_TYPE_BOOLEAN, def );
		SetParamGroup( p, group );
		values[ p ] = def ? 1.0f : 0.0f;
	};
	auto range = [ & ]( Param p, const char* name, float def, float lo, float hi, const char* group, bool integer = false ) {
		SetParamInfo( p, name, integer ? FF_TYPE_INTEGER : FF_TYPE_STANDARD, def );
		SetParamRange( p, lo, hi );
		SetParamGroup( p, group );
		values[ p ] = def;
	};
	auto text = [ & ]( Param p, const char* name, const char* def, const char* group ) {
		SetParamInfo( p, name, FF_TYPE_TEXT, def );
		SetParamGroup( p, group );
		texts[ p ] = def;
	};
	auto option = [ & ]( Param p, const char* name, const std::vector< std::string >& items, int def, const char* group ) {
		SetOptionParamInfo( p, name, (unsigned int)items.size(), (float)def );
		for( size_t i = 0; i < items.size(); ++i )
			SetParamElementInfo( p, (unsigned int)i, items[ i ].c_str(), (float)i );
		SetParamGroup( p, group );
		values[ p ] = (float)def;
	};

	const char* gPage = "Page";
	const char* gDisp = "Display";
	const char* gAdv  = "Advanced";

	text( P_URL, "URL", "https://resolume.com", gPage );
	SetFileParamInfo( P_FILE, "Local File", { "html", "htm", "svg", "png", "jpg", "jpeg", "gif", "webp", "webm", "pdf" }, "" );
	SetParamGroup( P_FILE, gPage );
	texts[ P_FILE ] = "";
	evt( P_RELOAD, "Reload", gPage );
	range( P_AUTO_RELOAD, "Auto Reload", 0, 0, 3600, gPage, true );

	{
		std::vector< std::string > res;
		for( const auto& r : kResolutions )
			res.push_back( r.name );
		option( P_RESOLUTION, "Resolution", res, 0, gDisp );
		option( P_FIT, "Fit", std::vector< std::string >( kFitNames, kFitNames + FIT_COUNT ), FIT_FIT, gDisp );
	}
	range( P_ZOOM, "Zoom", 1.0f, 0.25f, 4.0f, gDisp );
	range( P_SCROLL, "Scroll", 0.0f, 0.0f, 1.0f, gDisp );
	range( P_FPS, "FPS", 30, 1, 60, gDisp, true );
	boolean( P_TRANSPARENT, "Transparent", false, gDisp );
	boolean( P_SOUND, "Sound", false, gDisp );
	boolean( P_HIDE_SCROLLBARS, "Hide Scrollbars", true, gDisp );

	text( P_CSS, "Custom CSS", "", gAdv );
	text( P_JS, "JavaScript", "", gAdv );
	evt( P_RESTART, "Restart Browser", gAdv );

	Log( "Browser Arena %s instance created", BA_VERSION );
}

BrowserArena::~BrowserArena()
{
	engine.Stop();
}

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------

FFResult BrowserArena::SetFloatParameter( unsigned int index, float value )
{
	if( index >= P_COUNT )
		return FF_FAIL;
	std::lock_guard< std::mutex > lock( paramMutex );
	float old       = values[ index ];
	values[ index ] = value;
	bool rising     = value > 0.5f && old <= 0.5f;
	if( index == P_RELOAD && rising )
		++reloadCounter;
	else if( index == P_RESTART && rising )
		restartRequested = true;
	else if( index == P_SCROLL && value != old )
		++scrollCounter;
	return FF_SUCCESS;
}

float BrowserArena::GetFloatParameter( unsigned int index )
{
	return index < P_COUNT ? values[ index ] : 0.0f;
}

FFResult BrowserArena::SetTextParameter( unsigned int index, const char* value )
{
	if( index >= P_COUNT )
		return FF_FAIL;
	std::lock_guard< std::mutex > lock( paramMutex );
	texts[ index ] = value ? value : "";
	return FF_SUCCESS;
}

char* BrowserArena::GetTextParameter( unsigned int index )
{
	if( index >= P_COUNT )
		return (char*)"";
	return const_cast< char* >( texts[ index ].c_str() );
}

char* BrowserArena::GetParameterDisplay( unsigned int index )
{
	char buf[ 64 ];
	switch( index )
	{
	case P_AUTO_RELOAD:
	{
		int s = (int)std::lround( values[ index ] );
		if( s <= 0 )
			std::snprintf( buf, sizeof( buf ), "Off" );
		else if( s < 60 )
			std::snprintf( buf, sizeof( buf ), "%d s", s );
		else
			std::snprintf( buf, sizeof( buf ), "%d:%02d min", s / 60, s % 60 );
		break;
	}
	case P_ZOOM:
	case P_SCROLL: std::snprintf( buf, sizeof( buf ), "%d%%", (int)std::lround( values[ index ] * 100.0f ) ); break;
	case P_FPS: std::snprintf( buf, sizeof( buf ), "%d fps", (int)std::lround( values[ index ] ) ); break;
	case P_RESOLUTION:
		std::snprintf( buf, sizeof( buf ), "%s", kResolutions[ std::clamp( (int)std::lround( values[ index ] ), 0, kResolutionCount - 1 ) ].name );
		break;
	case P_FIT: std::snprintf( buf, sizeof( buf ), "%s", kFitNames[ std::clamp( (int)std::lround( values[ index ] ), 0, FIT_COUNT - 1 ) ] ); break;
	default: return CFFGLPlugin::GetParameterDisplay( index );
	}
	displayBuf = buf;
	return const_cast< char* >( displayBuf.c_str() );
}

void BrowserArena::PageSize( int option, int vw, int vh, uint32_t& outW, uint32_t& outH )
{
	const Resolution& r = kResolutions[ std::clamp( option, 0, kResolutionCount - 1 ) ];
	double w = r.w, h = r.h;
	if( r.w == 0 )
		w = vw, h = vh;
	else if( r.w < 0 )
		w = vw * 0.5, h = vh * 0.5;
	w = std::max( 16.0, w ), h = std::max( 16.0, h );
	// Keep within the shared-memory frame size.
	double scale = 1.0;
	if( w * h > (double)kMaxPixels )
		scale = std::sqrt( (double)kMaxPixels / ( w * h ) );
	scale = std::min( { scale, kMaxWidth / w, kMaxHeight / h } );
	outW  = (uint32_t)std::max( 16.0, std::floor( w * scale ) );
	outH  = (uint32_t)std::max( 16.0, std::floor( h * scale ) );
}

ControlData BrowserArena::BuildControl( int vw, int vh )
{
	std::lock_guard< std::mutex > lock( paramMutex );
	ControlData c{};
	PageSize( (int)std::lround( values[ P_RESOLUTION ] ), vw, vh, c.width, c.height );
	c.fps               = std::clamp( std::round( values[ P_FPS ] ), 1.0f, 60.0f );
	c.zoom              = std::clamp( values[ P_ZOOM ], 0.25f, 5.0f );
	c.transparent       = values[ P_TRANSPARENT ] > 0.5f;
	c.muted             = values[ P_SOUND ] <= 0.5f;
	c.hideScrollbars    = values[ P_HIDE_SCROLLBARS ] > 0.5f;
	c.reloadCounter     = reloadCounter;
	c.scrollCounter     = scrollCounter;
	c.scroll            = std::clamp( values[ P_SCROLL ], 0.0f, 1.0f );
	c.autoReloadSeconds = std::max( 0.0f, std::round( values[ P_AUTO_RELOAD ] ) );

	std::string home = GetEnv( "HOME" );
	if( home.empty() )
		home = GetEnv( "USERPROFILE" );
	const std::string& file = texts[ P_FILE ];
	std::string url         = Trim( file ).empty() ? NormalizeUrl( texts[ P_URL ], home ) : PathToFileUrl( Trim( file ), home );
	if( url.size() >= kUrlMax )
		Log( "URL is longer than %u bytes and was cut", (unsigned)( kUrlMax - 1 ) );
	CopyText( c.url, url );
	CopyText( c.css, texts[ P_CSS ] );
	CopyText( c.script, texts[ P_JS ] );
	return c;
}

// ---------------------------------------------------------------------------
// GL
// ---------------------------------------------------------------------------

FFResult BrowserArena::InitGL( const FFGLViewportStruct* vp )
{
	GLuint v = Compile( GL_VERTEX_SHADER, kVS );
	GLuint f = Compile( GL_FRAGMENT_SHADER, kFS );
	if( !v || !f )
	{
		if( v )
			glDeleteShader( v );
		if( f )
			glDeleteShader( f );
		return FF_FAIL;
	}
	program = glCreateProgram();
	glAttachShader( program, v );
	glAttachShader( program, f );
	glLinkProgram( program );
	glDeleteShader( v );
	glDeleteShader( f );
	GLint ok = 0;
	glGetProgramiv( program, GL_LINK_STATUS, &ok );
	if( !ok )
	{
		Log( "shader link failed" );
		glDeleteProgram( program );
		program = 0;
		return FF_FAIL;
	}
	uRect = glGetUniformLocation( program, "uRect" );
	uTex  = glGetUniformLocation( program, "uTex" );
	glGenVertexArrays( 1, &vao );
	texW = texH = 0;
	return CFFGLPlugin::InitGL( vp );
}

FFResult BrowserArena::DeInitGL()
{
	if( program )
		glDeleteProgram( program ), program = 0;
	if( vao )
		glDeleteVertexArrays( 1, &vao ), vao = 0;
	if( texture )
		glDeleteTextures( 1, &texture ), texture = 0;
	texW = texH = 0;
	return FF_SUCCESS;
}

void BrowserArena::UploadFrame( const EngineLink::Frame& f )
{
	if( !texture )
		glGenTextures( 1, &texture );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, texture );
	glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
	if( f.width != texW || f.height != texH )
	{
		glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)f.width, (GLsizei)f.height, 0, GL_BGRA, GL_UNSIGNED_BYTE, f.pixels );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
		texW = f.width, texH = f.height;
	}
	else
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, (GLsizei)f.width, (GLsizei)f.height, GL_BGRA, GL_UNSIGNED_BYTE, f.pixels );
	glBindTexture( GL_TEXTURE_2D, 0 );
}

FFResult BrowserArena::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	const int W = (int)currentViewport.width;
	const int H = (int)currentViewport.height;

	bool restart = false;
	{
		std::lock_guard< std::mutex > lock( paramMutex );
		std::swap( restart, restartRequested );
	}
	if( restart )
	{
		Log( "restart requested" );
		engine.Stop();
	}

	engine.SetControl( BuildControl( W, H ) );
	engine.Tick();

	EngineLink::Frame frame;
	if( engine.AcquireNewFrame( frame ) )
	{
		UploadFrame( frame );
		engine.ReleaseFrame();
	}

	glBindFramebuffer( GL_FRAMEBUFFER, pGL ? pGL->HostFBO : 0 );
	glViewport( currentViewport.x, currentViewport.y, W, H );
	glClearColor( 0, 0, 0, 0 );
	glClear( GL_COLOR_BUFFER_BIT );
	if( !texture || !texW || !texH || !program || W <= 0 || H <= 0 )
		return FF_SUCCESS;

	// Quad in clip space according to the fit mode.
	int fit   = std::clamp( (int)std::lround( values[ P_FIT ] ), 0, FIT_COUNT - 1 );
	float sx  = 1.0f, sy = 1.0f;
	float ta  = (float)texW / (float)texH;
	float va  = (float)W / (float)H;
	switch( fit )
	{
	case FIT_FIT:
		if( ta > va )
			sy = va / ta;
		else
			sx = ta / va;
		break;
	case FIT_FILL:
		if( ta > va )
			sx = ta / va;
		else
			sy = va / ta;
		break;
	case FIT_ORIGINAL:
		sx = (float)texW / (float)W;
		sy = (float)texH / (float)H;
		break;
	default: break;
	}

	glUseProgram( program );
	glUniform4f( uRect, -sx, -sy, sx, sy );
	glUniform1i( uTex, 0 );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, texture );
	glBindVertexArray( vao );
	glDrawArrays( GL_TRIANGLE_STRIP, 0, 4 );
	glBindVertexArray( 0 );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glUseProgram( 0 );
	return FF_SUCCESS;
}
