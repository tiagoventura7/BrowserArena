#pragma once
#include <FFGLSDK.h>
#include <mutex>
#include <string>

#include "EngineLink.h"

enum Param : unsigned int
{
	// Page
	P_URL = 0,
	P_FILE,
	P_RELOAD,
	P_AUTO_RELOAD,
	// Display
	P_RESOLUTION,
	P_FIT,
	P_ZOOM,
	P_SCROLL,
	P_FPS,
	P_TRANSPARENT,
	P_SOUND,
	P_HIDE_SCROLLBARS,
	// Advanced
	P_CSS,
	P_JS,
	P_RESTART,
	P_COUNT
};

class BrowserArena : public CFFGLPlugin
{
public:
	BrowserArena();
	~BrowserArena() override;

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	FFResult SetTextParameter( unsigned int index, const char* value ) override;
	char* GetTextParameter( unsigned int index ) override;
	char* GetParameterDisplay( unsigned int index ) override;

	/// Page size requested from the engine for a viewport of w x h (also used by the tests).
	static void PageSize( int resolutionOption, int viewportW, int viewportH, uint32_t& outW, uint32_t& outH );

private:
	ba::ControlData BuildControl( int viewportW, int viewportH );
	void UploadFrame( const ba::EngineLink::Frame& f );

	float values[ P_COUNT ] = {};
	std::string texts[ P_COUNT ];
	std::mutex paramMutex;
	uint32_t reloadCounter = 0;
	uint32_t scrollCounter = 0;
	bool restartRequested  = false;
	std::string displayBuf;

	ba::EngineLink engine;

	GLuint program = 0, vao = 0, texture = 0;
	GLint uRect = -1, uTex = -1;
	uint32_t texW = 0, texH = 0;
};
