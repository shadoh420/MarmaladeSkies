// MarmaladeSkies: audio-reactive 3D GLSL sky visualizer for Tribes 1.40 (AfterHope 1.41 exe).
//
// Features (v0.3):
//  - Hooks Sky::render via its vtable slot (0x0065f7a0 -> 0x004d8570), preserving full
//    compatibility with stock skies, night maps (StarFix140), and xSky.
//  - Captures Windows audio via WASAPI loopback (excluding Tribes.exe's own SFX on
//    Windows 10 21H2+ / Windows 11, with automatic fallback to system loopback).
//  - Runs a 1024-point FFT + auto-gain + beat detector each frame and uploads a 512x2
//    Shadertoy-compatible audio texture (row 0 = FFT spectrum, row 1 = waveform), plus
//    band levels (uBass/uMid/uTreble/uEnergy/uBeat) and monotonic audio-integrated clocks
//    (uBassTime/uMidTime/uTrebleTime/uBeatTime) that surge forward smoothly on beats.
//  - Reconstructs exact world-space camera rays from TS::Camera (fTCW, fWs, fWc, fNearDist)
//    so 3D sky shaders track yaw, pitch, roll, and sniper zoom seamlessly.
//  - 16-bit half-float HDR ping-pong FBOs (GL_RGBA16F, 1024x1024, fallback GL_RGBA8) for
//    MilkDrop-style feedback shaders (uPrevFrame) with conformal stereographic dome,
//    kaleidoscope cube, or screen-space projection.
//  - Reads Tribes' live fog/haze color (surface + 0x30) into uHazeColor for natural horizon
//    blending, and supports MarmaladeSkies::SetHaze(r, g, b) / ResetHaze().
//  - Smooth preset crossfading (default 2.0s) across 3D and feedback shaders.
//  - Direct Shadertoy compatibility: drop any `void mainImage(out vec4, in vec2)` audio
//    shader into plugins\MarmaladeSkies\ and it compiles under GLSL 330 compatibility.
//
// Console commands:
//  MarmaladeSkies::Enable() / MarmaladeSkies::Disable() / MarmaladeSkies::Toggle()
//  MarmaladeSkies::Next() / MarmaladeSkies::Prev() / MarmaladeSkies::Random() / MarmaladeSkies::AutoCycle(sec)
//  MarmaladeSkies::SetShader(nameOrIndex) / MarmaladeSkies::List() / MarmaladeSkies::Reload()
//  MarmaladeSkies::SetFade(sec) / MarmaladeSkies::SetAlpha(0..1) / MarmaladeSkies::SetBlend(0=normal|1=add)
//  MarmaladeSkies::SetHorizonBlend(0..1) / MarmaladeSkies::SetHaze(r, g, b) / MarmaladeSkies::ResetHaze()
//  MarmaladeSkies::SetGain(float) / MarmaladeSkies::SetSpeed(float)
//  MarmaladeSkies::SetProjection(0=dome|1=cube|2=screen)
//  MarmaladeSkies::ExcludeGameAudio(0|1)
//  MarmaladeSkies::Info()

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <gl/GL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "audio.h"

#pragma comment(lib, "opengl32.lib")

static const char* VERSION = "0.3.1";

// ---------------------------------------------------------------------------------------
// Tribes 1.40 addresses (AfterHope 1.41 exe, image base 0x400000).

static void** const CONSOLE = (void**)0x006e284c;
static void** const ENDFRAME_SLOT = (void**)0x00660c64;   // SimGame::endFrame vtable slot
static void** const SKY_RENDER_SLOT = (void**)0x0065f7a0; // Sky::render vtable slot
static void* const SKY_RENDER_ORIG = (void*)0x004d8570;   // Sky::render
static void* const SET_DEPTH_MODE = (void*)0x00423390;    // OpenGL GFXSurface vtable +0x144
static void* const SET_HAZE_COLOR = (void*)0x004207c0;    // GFXSurface::setHazeColor(float rgb[3])

typedef void(__cdecl* PrintFn)(void* console, int level, const char* format, ...);
typedef void(__stdcall* SetVariableFn)(const char* name, const char* value);
typedef const char*(__cdecl* CommandFn)(void* console, int id, int argc, const char** argv);
typedef void(__thiscall* AddCommandFn)(void* console, int id, const char* name, CommandFn fn, int priv);
typedef void(__thiscall* SkyRenderFn)(void* self, void* rc);
typedef void(__thiscall* SetHazeColorFn)(void* surface, const float* rgb);

static const PrintFn consolePrintf = (PrintFn)0x00403a10;
static const SetVariableFn setVariable = (SetVariableFn)0x00403310;
static const AddCommandFn addCommand = (AddCommandFn)0x00403600;
static const SetHazeColorFn setSurfaceHazeColor = (SetHazeColorFn)SET_HAZE_COLOR;

static void print(const char* fmt, const char* a = "", const char* b = "") {
	if (*CONSOLE)
		consolePrintf(*CONSOLE, 1, fmt, a, b);
}

// ---------------------------------------------------------------------------------------
// Minimal OpenGL 2.0 + FBO + Half-Float extension loader.

#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER                0x8B30
#define GL_VERTEX_SHADER                  0x8B31
#define GL_COMPILE_STATUS                 0x8B81
#define GL_LINK_STATUS                    0x8B82
#define GL_INFO_LOG_LENGTH                0x8B84
#define GL_CURRENT_PROGRAM                0x8B8D
#define GL_TEXTURE0                       0x84C0
#define GL_TEXTURE1                       0x84C1
#define GL_ACTIVE_TEXTURE                 0x84E0
#define GL_CLAMP_TO_EDGE                  0x812F
#define GL_MIRRORED_REPEAT                0x8370
#define GL_FRAMEBUFFER                    0x8D40
#define GL_FRAMEBUFFER_BINDING            0x8CA6
#define GL_COLOR_ATTACHMENT0              0x8CE0
#define GL_FRAMEBUFFER_COMPLETE           0x8CD5
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F                        0x881A
#define GL_HALF_FLOAT                     0x140B
#endif

typedef char GLchar;
typedef GLuint(APIENTRY* PFNGLCREATESHADERPROC)(GLenum);
typedef void(APIENTRY* PFNGLSHADERSOURCEPROC)(GLuint, GLsizei, const GLchar**, const GLint*);
typedef void(APIENTRY* PFNGLCOMPILESHADERPROC)(GLuint);
typedef void(APIENTRY* PFNGLGETSHADERIVPROC)(GLuint, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETSHADERINFOLOGPROC)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void(APIENTRY* PFNGLDELETESHADERPROC)(GLuint);
typedef GLuint(APIENTRY* PFNGLCREATEPROGRAMPROC)(void);
typedef void(APIENTRY* PFNGLATTACHSHADERPROC)(GLuint, GLuint);
typedef void(APIENTRY* PFNGLLINKPROGRAMPROC)(GLuint);
typedef void(APIENTRY* PFNGLGETPROGRAMIVPROC)(GLuint, GLenum, GLint*);
typedef void(APIENTRY* PFNGLGETPROGRAMINFOLOGPROC)(GLuint, GLsizei, GLsizei*, GLchar*);
typedef void(APIENTRY* PFNGLUSEPROGRAMPROC)(GLuint);
typedef void(APIENTRY* PFNGLDELETEPROGRAMPROC)(GLuint);
typedef GLint(APIENTRY* PFNGLGETUNIFORMLOCATIONPROC)(GLuint, const GLchar*);
typedef void(APIENTRY* PFNGLUNIFORM1FPROC)(GLint, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM1IPROC)(GLint, GLint);
typedef void(APIENTRY* PFNGLUNIFORM2FPROC)(GLint, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM3FPROC)(GLint, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM4FPROC)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void(APIENTRY* PFNGLUNIFORM3FVPROC)(GLint, GLsizei, const GLfloat*);
typedef void(APIENTRY* PFNGLACTIVETEXTUREPROC)(GLenum);
typedef void(APIENTRY* PFNGLGENFRAMEBUFFERSPROC)(GLsizei, GLuint*);
typedef void(APIENTRY* PFNGLBINDFRAMEBUFFERPROC)(GLenum, GLuint);
typedef void(APIENTRY* PFNGLFRAMEBUFFERTEXTURE2DPROC)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum(APIENTRY* PFNGLCHECKFRAMEBUFFERSTATUSPROC)(GLenum);
typedef void(APIENTRY* PFNGLDELETEFRAMEBUFFERSPROC)(GLsizei, const GLuint*);

struct GLFuncs {
	PFNGLCREATESHADERPROC glCreateShader;
	PFNGLSHADERSOURCEPROC glShaderSource;
	PFNGLCOMPILESHADERPROC glCompileShader;
	PFNGLGETSHADERIVPROC glGetShaderiv;
	PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog;
	PFNGLDELETESHADERPROC glDeleteShader;
	PFNGLCREATEPROGRAMPROC glCreateProgram;
	PFNGLATTACHSHADERPROC glAttachShader;
	PFNGLLINKPROGRAMPROC glLinkProgram;
	PFNGLGETPROGRAMIVPROC glGetProgramiv;
	PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog;
	PFNGLUSEPROGRAMPROC glUseProgram;
	PFNGLDELETEPROGRAMPROC glDeleteProgram;
	PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation;
	PFNGLUNIFORM1FPROC glUniform1f;
	PFNGLUNIFORM1IPROC glUniform1i;
	PFNGLUNIFORM2FPROC glUniform2f;
	PFNGLUNIFORM3FPROC glUniform3f;
	PFNGLUNIFORM4FPROC glUniform4f;
	PFNGLUNIFORM3FVPROC glUniform3fv;
	PFNGLACTIVETEXTUREPROC glActiveTexture;
	PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers;
	PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer;
	PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D;
	PFNGLCHECKFRAMEBUFFERSTATUSPROC glCheckFramebufferStatus;
	PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers;
	bool hasShaders;
	bool hasFbo;
};

static GLFuncs glfn;

static bool loadGLFuncs() {
	memset(&glfn, 0, sizeof(glfn));
#define LOAD_GL(name, type) glfn.name = (type)wglGetProcAddress(#name)
	LOAD_GL(glCreateShader, PFNGLCREATESHADERPROC);
	LOAD_GL(glShaderSource, PFNGLSHADERSOURCEPROC);
	LOAD_GL(glCompileShader, PFNGLCOMPILESHADERPROC);
	LOAD_GL(glGetShaderiv, PFNGLGETSHADERIVPROC);
	LOAD_GL(glGetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC);
	LOAD_GL(glDeleteShader, PFNGLDELETESHADERPROC);
	LOAD_GL(glCreateProgram, PFNGLCREATEPROGRAMPROC);
	LOAD_GL(glAttachShader, PFNGLATTACHSHADERPROC);
	LOAD_GL(glLinkProgram, PFNGLLINKPROGRAMPROC);
	LOAD_GL(glGetProgramiv, PFNGLGETPROGRAMIVPROC);
	LOAD_GL(glGetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC);
	LOAD_GL(glUseProgram, PFNGLUSEPROGRAMPROC);
	LOAD_GL(glDeleteProgram, PFNGLDELETEPROGRAMPROC);
	LOAD_GL(glGetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC);
	LOAD_GL(glUniform1f, PFNGLUNIFORM1FPROC);
	LOAD_GL(glUniform1i, PFNGLUNIFORM1IPROC);
	LOAD_GL(glUniform2f, PFNGLUNIFORM2FPROC);
	LOAD_GL(glUniform3f, PFNGLUNIFORM3FPROC);
	LOAD_GL(glUniform4f, PFNGLUNIFORM4FPROC);
	LOAD_GL(glUniform3fv, PFNGLUNIFORM3FVPROC);
	LOAD_GL(glActiveTexture, PFNGLACTIVETEXTUREPROC);

	glfn.glGenFramebuffers = (PFNGLGENFRAMEBUFFERSPROC)wglGetProcAddress("glGenFramebuffers");
	if (!glfn.glGenFramebuffers) glfn.glGenFramebuffers = (PFNGLGENFRAMEBUFFERSPROC)wglGetProcAddress("glGenFramebuffersEXT");
	glfn.glBindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)wglGetProcAddress("glBindFramebuffer");
	if (!glfn.glBindFramebuffer) glfn.glBindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)wglGetProcAddress("glBindFramebufferEXT");
	glfn.glFramebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)wglGetProcAddress("glFramebufferTexture2D");
	if (!glfn.glFramebufferTexture2D) glfn.glFramebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)wglGetProcAddress("glFramebufferTexture2DEXT");
	glfn.glCheckFramebufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)wglGetProcAddress("glCheckFramebufferStatus");
	if (!glfn.glCheckFramebufferStatus) glfn.glCheckFramebufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)wglGetProcAddress("glCheckFramebufferStatusEXT");
	glfn.glDeleteFramebuffers = (PFNGLDELETEFRAMEBUFFERSPROC)wglGetProcAddress("glDeleteFramebuffers");
	if (!glfn.glDeleteFramebuffers) glfn.glDeleteFramebuffers = (PFNGLDELETEFRAMEBUFFERSPROC)wglGetProcAddress("glDeleteFramebuffersEXT");
#undef LOAD_GL

	glfn.hasShaders = glfn.glCreateShader && glfn.glShaderSource && glfn.glCompileShader &&
		glfn.glGetShaderiv && glfn.glGetShaderInfoLog && glfn.glDeleteShader &&
		glfn.glCreateProgram && glfn.glAttachShader && glfn.glLinkProgram &&
		glfn.glGetProgramiv && glfn.glGetProgramInfoLog && glfn.glUseProgram &&
		glfn.glDeleteProgram && glfn.glGetUniformLocation && glfn.glUniform1f &&
		glfn.glUniform1i && glfn.glUniform2f && glfn.glUniform3f && glfn.glActiveTexture;

	glfn.hasFbo = glfn.hasShaders && glfn.glGenFramebuffers && glfn.glBindFramebuffer &&
		glfn.glFramebufferTexture2D && glfn.glCheckFramebufferStatus && glfn.glDeleteFramebuffers;

	return glfn.hasShaders;
}

// ---------------------------------------------------------------------------------------
// Built-in shaders (GLSL 120 & GLSL 330 compatibility vertex shaders, projection shader,
// Shadertoy wrapper, and built-in fallback).

static const char* VERTEX_SHADER_120_SRC =
"#version 120\n"
"uniform vec3 uCamForward;\n"
"uniform vec3 uCamRight;\n"
"uniform vec3 uCamUp;\n"
"varying vec2 vUv;\n"
"varying vec2 vNdc;\n"
"varying vec3 vRay;\n"
"void main() {\n"
"    vUv = gl_MultiTexCoord0.xy;\n"
"    vNdc = gl_Vertex.xy;\n"
"    vRay = uCamForward + vNdc.x * uCamRight + vNdc.y * uCamUp;\n"
"    gl_Position = vec4(gl_Vertex.xy, 0.0, 1.0);\n"
"}\n";

static const char* VERTEX_SHADER_330_SRC =
"#version 330 compatibility\n"
"uniform vec3 uCamForward;\n"
"uniform vec3 uCamRight;\n"
"uniform vec3 uCamUp;\n"
"out vec2 vUv;\n"
"out vec2 vNdc;\n"
"out vec3 vRay;\n"
"void main() {\n"
"    vUv = gl_MultiTexCoord0.xy;\n"
"    vNdc = gl_Vertex.xy;\n"
"    vRay = uCamForward + vNdc.x * uCamRight + vNdc.y * uCamUp;\n"
"    gl_Position = vec4(gl_Vertex.xy, 0.0, 1.0);\n"
"}\n";

// Preamble prepended to Shadertoy-format shaders (those containing `void mainImage(`).
static const char* SHADERTOY_HEADER_SRC =
"#version 330 compatibility\n"
"uniform float iTime;\n"
"uniform float iTimeDelta;\n"
"uniform int iFrame;\n"
"uniform vec3 iResolution;\n"
"uniform vec4 iMouse;\n"
"uniform vec3 iChannelResolution[4];\n"
"uniform sampler2D iChannel0;\n"
"uniform float uBass, uMid, uTreble, uEnergy, uBeat;\n"
"uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;\n"
"uniform vec3 uHazeColor;\n"
"uniform float uHorizonBlend;\n"
"uniform float uAlpha;\n"
"uniform vec3 uCamForward, uCamRight, uCamUp;\n"
"in vec2 vUv;\n"
"in vec2 vNdc;\n"
"in vec3 vRay;\n";

static const char* SHADERTOY_FOOTER_SRC =
"\nvoid main() {\n"
"    vec4 _msOut = vec4(0.0, 0.0, 0.0, 1.0);\n"
"    mainImage(_msOut, gl_FragCoord.xy);\n"
"    gl_FragColor = vec4(_msOut.rgb, uAlpha);\n"
"}\n";

// Projects a 2D HDR feedback FBO onto the 3D sky with conformal stereographic dome,
// kaleidoscope cube, or screen-space projection + ACES tonemapping + horizon fog blend.
static const char* PROJECT_SHADER_SRC =
"#version 120\n"
"uniform sampler2D uTex;\n"
"uniform int uProjection;\n"
"uniform float uAlpha;\n"
"uniform vec3 uHazeColor;\n"
"uniform float uHorizonBlend;\n"
"varying vec2 vUv;\n"
"varying vec3 vRay;\n"
"vec2 mirrorUv(vec2 p) {\n"
"    vec2 m = mod(p, 2.0);\n"
"    return mix(m, 2.0 - m, step(1.0, m));\n"
"}\n"
"vec3 aces(vec3 x) {\n"
"    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);\n"
"}\n"
"void main() {\n"
"    vec3 d = normalize(vRay);\n"
"    vec2 uv = vUv;\n"
"    if (uProjection == 0) {\n"
"        // Conformal stereographic zenith dome: angle-preserving, zero polar pinch or horizon squish.\n"
"        vec2 stereo = d.xy / (abs(d.z) + 1.0);\n"
"        uv = mirrorUv(vec2(0.5) + stereo * 0.49);\n"
"    } else if (uProjection == 1) {\n"
"        // 3D kaleidoscope skybox cube.\n"
"        vec3 a = abs(d);\n"
"        if (a.x >= a.y && a.x >= a.z) {\n"
"            uv = vec2(d.y / a.x, d.z / a.x) * 0.5 + 0.5;\n"
"            if (d.x < 0.0) uv.x = 1.0 - uv.x;\n"
"        } else if (a.y >= a.x && a.y >= a.z) {\n"
"            uv = vec2(d.x / a.y, d.z / a.y) * 0.5 + 0.5;\n"
"            if (d.y > 0.0) uv.x = 1.0 - uv.x;\n"
"        } else {\n"
"            uv = vec2(d.x / a.z, d.y / a.z) * 0.5 + 0.5;\n"
"            if (d.z < 0.0) uv.y = 1.0 - uv.y;\n"
"        }\n"
"        uv = clamp(uv, 0.002, 0.998);\n"
"    }\n"
"    vec3 col = aces(texture2D(uTex, uv).rgb);\n"
"    if (uHorizonBlend > 0.001 && uProjection != 2) {\n"
"        float fog = exp(-max(d.z, 0.0) * 6.5) * uHorizonBlend;\n"
"        col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));\n"
"    }\n"
"    gl_FragColor = vec4(col, uAlpha);\n"
"}\n";

// Built-in fallback shader used if plugins\MarmaladeSkies\ has no .frag files.
static const char* FALLBACK_SKY_SRC =
"#version 120\n"
"uniform float iTime, uBassTime;\n"
"uniform sampler2D iChannel0;\n"
"uniform float uBass, uMid, uTreble, uBeat, uAlpha, uHorizonBlend;\n"
"uniform vec3 uHazeColor;\n"
"varying vec3 vRay;\n"
"void main() {\n"
"    vec3 d = normalize(vRay);\n"
"    float az = atan(d.y, d.x);\n"
"    float el = asin(clamp(d.z, -1.0, 1.0));\n"
"    float spec = texture2D(iChannel0, vec2(clamp(abs(az) / 3.14159265, 0.0, 1.0), 0.25)).r;\n"
"    float wave = sin(az * 6.0 + uBassTime * 0.8) * cos(el * 5.0 - iTime * 0.5);\n"
"    float ribbon = exp(-abs(el - 0.35 - 0.25 * wave - 0.2 * spec) * 9.0);\n"
"    vec3 bg = mix(vec3(0.02, 0.03, 0.08), vec3(0.06, 0.02, 0.14), clamp(d.z * 0.5 + 0.5, 0.0, 1.0));\n"
"    vec3 aurora = mix(vec3(0.1, 0.9, 0.7), vec3(0.9, 0.2, 0.8), 0.5 + 0.5 * sin(az * 2.0 + iTime));\n"
"    vec3 col = bg + aurora * ribbon * (0.65 + uBass * 0.9 + uBeat * 0.6);\n"
"    col = mix(col, uHazeColor, clamp(exp(-max(d.z, 0.0) * 6.5) * uHorizonBlend, 0.0, 1.0));\n"
"    gl_FragColor = vec4(col, uAlpha);\n"
"}\n";

// ---------------------------------------------------------------------------------------
// Shader program & renderer state.

struct ShaderEntry {
	std::string name;
	std::string path;
	GLuint program;
	bool usesFeedback;
	bool isShadertoy;
	// Cached uniform locations
	GLint locTime, locTimeDelta, locFrame, locRes, locMouse, locChanRes;
	GLint locAudio, locPrevFrame;
	GLint locBass, locMid, locTreble, locEnergy, locBeat;
	GLint locBassTime, locMidTime, locTrebleTime, locBeatTime;
	GLint locHazeColor, locHorizonBlend, locAlpha;
	GLint locCamFwd, locCamRight, locCamUp;
};

static AudioCapture gAudio;
static AudioSnapshot gSnap;
static std::vector<ShaderEntry> gShaders;
static int gCurrentShader = 0;
static std::string gDesiredShaderName; // preserved across Alt-Tab GL context rebuilds
static bool gEverLoaded = false;

// Smooth crossfade state
static int gPrevShader = -1;
static float gFadeSec = 2.0f;
static float gFadeT = 1.0f;
static bool gPrevFrozenFeedback = false;

static bool gEnabled = true;
static float gAlpha = 1.0f;
static int gBlendMode = 0;         // 0 = normal/opaque, 1 = additive
static float gGain = 1.0f;
static float gSpeed = 1.0f;
static int gProjection = 0;        // 0 = stereographic dome, 1 = cube, 2 = screen
static bool gExcludeGameAudio = true;
static float gHorizonBlend = 0.35f;

// Map haze/fog state
static float gMapHaze[3] = { 0.05f, 0.06f, 0.10f };
static bool gCustomHazeOn = false;
static float gCustomHaze[3] = { 0.04f, 0.03f, 0.08f };

static HGLRC gLastCtx = NULL;
static bool gGlReady = false;
static GLuint gAudioTex = 0;
static GLuint gProjectProg = 0;
static GLint gProjLocTex = -1, gProjLocMode = -1, gProjLocAlpha = -1;
static GLint gProjLocHaze = -1, gProjLocHorizon = -1;
static GLint gProjLocFwd = -1, gProjLocRight = -1, gProjLocUp = -1;

// High-range OpenGL texture IDs ("MS" = 0x4D53xxxx).
// Tribes 1.40 assigns its own low texture IDs without calling glGenTextures(), so using
// glGenTextures() collides with Tribes' HUD and world texture cache!
static const GLuint TEX_ID_AUDIO = 0x4D530001u;
static const GLuint TEX_ID_FBO_BASE = 0x4D530010u;

// 3-slot 1024x1024 HDR FBO pool: 2 slots ping-pong for active feedback shader,
// 1 slot freezes the outgoing feedback shader during smooth crossfades.
static const int FBO_SIZE = 1024;
static GLuint gFbo[3] = { 0, 0, 0 };
static GLuint gFboTex[3] = { 0, 0, 0 };
static int gPingSlot = 0;
static int gPongSlot = 1;
static int gFreezeSlot = 2;
static bool gFboReady = false;
static bool gFboHdr = false;

static LARGE_INTEGER gFreq, gLastTime;
static bool gTimerInit = false;
static float gElapsed = 0.0f;
static int gFrameCounter = 0;
static float gAutoCycleSec = 0.0f;
static float gAutoCycleAccum = 0.0f;
static bool gReloadPending = false;
static char gResultBuf[128];

static GLuint compileStage(GLenum type, const char* src, const char* label) {
	GLuint sh = glfn.glCreateShader(type);
	glfn.glShaderSource(sh, 1, &src, NULL);
	glfn.glCompileShader(sh);
	GLint ok = 0;
	glfn.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		GLsizei len = 0;
		glfn.glGetShaderInfoLog(sh, sizeof(log) - 1, &len, log);
		log[len] = 0;
		print("MarmaladeSkies: compile error in %s: %s", label, log);
		glfn.glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static GLuint linkProgram(const char* vertSrc, const char* fragSrc, const char* label) {
	GLuint vs = compileStage(GL_VERTEX_SHADER, vertSrc, label);
	if (!vs) return 0;
	GLuint fs = compileStage(GL_FRAGMENT_SHADER, fragSrc, label);
	if (!fs) {
		glfn.glDeleteShader(vs);
		return 0;
	}
	GLuint prog = glfn.glCreateProgram();
	glfn.glAttachShader(prog, vs);
	glfn.glAttachShader(prog, fs);
	glfn.glLinkProgram(prog);
	glfn.glDeleteShader(vs);
	glfn.glDeleteShader(fs);

	GLint ok = 0;
	glfn.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512];
		GLsizei len = 0;
		glfn.glGetProgramInfoLog(prog, sizeof(log) - 1, &len, log);
		log[len] = 0;
		print("MarmaladeSkies: link error in %s: %s", label, log);
		glfn.glDeleteProgram(prog);
		return 0;
	}
	return prog;
}

static void populateUniforms(ShaderEntry& e) {
	GLuint p = e.program;
	e.locTime = glfn.glGetUniformLocation(p, "iTime");
	e.locTimeDelta = glfn.glGetUniformLocation(p, "iTimeDelta");
	e.locFrame = glfn.glGetUniformLocation(p, "iFrame");
	e.locRes = glfn.glGetUniformLocation(p, "iResolution");
	e.locMouse = glfn.glGetUniformLocation(p, "iMouse");
	e.locChanRes = glfn.glGetUniformLocation(p, "iChannelResolution");
	e.locAudio = glfn.glGetUniformLocation(p, "iChannel0");
	e.locPrevFrame = glfn.glGetUniformLocation(p, "uPrevFrame");
	e.locBass = glfn.glGetUniformLocation(p, "uBass");
	e.locMid = glfn.glGetUniformLocation(p, "uMid");
	e.locTreble = glfn.glGetUniformLocation(p, "uTreble");
	e.locEnergy = glfn.glGetUniformLocation(p, "uEnergy");
	e.locBeat = glfn.glGetUniformLocation(p, "uBeat");
	e.locBassTime = glfn.glGetUniformLocation(p, "uBassTime");
	e.locMidTime = glfn.glGetUniformLocation(p, "uMidTime");
	e.locTrebleTime = glfn.glGetUniformLocation(p, "uTrebleTime");
	e.locBeatTime = glfn.glGetUniformLocation(p, "uBeatTime");
	e.locHazeColor = glfn.glGetUniformLocation(p, "uHazeColor");
	e.locHorizonBlend = glfn.glGetUniformLocation(p, "uHorizonBlend");
	e.locAlpha = glfn.glGetUniformLocation(p, "uAlpha");
	e.locCamFwd = glfn.glGetUniformLocation(p, "uCamForward");
	e.locCamRight = glfn.glGetUniformLocation(p, "uCamRight");
	e.locCamUp = glfn.glGetUniformLocation(p, "uCamUp");
	e.usesFeedback = (e.locPrevFrame >= 0);
}

static void clearShaders(bool deleteGL) {
	if (deleteGL && glfn.hasShaders) {
		for (auto& s : gShaders) {
			if (s.program) glfn.glDeleteProgram(s.program);
		}
	}
	gShaders.clear();
	gPrevShader = -1;
	gFadeT = 1.0f;
}

static std::string readTextFile(const char* path) {
	FILE* f = NULL;
	if (fopen_s(&f, path, "rb") != 0 || !f) return "";
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 0 || sz > 1024 * 1024) {
		fclose(f);
		return "";
	}
	std::string text((size_t)sz, '\0');
	fread(&text[0], 1, (size_t)sz, f);
	fclose(f);
	return text;
}

static bool usesGLSL330(const std::string& src) {
	size_t pos = src.find("#version");
	if (pos == std::string::npos) return false;
	int ver = atoi(src.c_str() + pos + 8);
	return ver >= 150;
}

static void scanShaderDir(const char* dir, const char* namePrefix) {
	std::vector<std::string> files;
	std::string pattern = std::string(dir) + "\\*.frag";
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				files.push_back(fd.cFileName);
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	std::sort(files.begin(), files.end());

	for (const auto& fn : files) {
		std::string fullPath = std::string(dir) + "\\" + fn;
		std::string src = readTextFile(fullPath.c_str());
		if (src.empty()) continue;

		bool isShadertoy = (src.find("mainImage(") != std::string::npos || src.find("mainImage (") != std::string::npos);
		const char* vertSrc = VERTEX_SHADER_120_SRC;

		if (isShadertoy) {
			// Strip any #version line from a raw Shadertoy snippet so our 330 header stays on line 1.
			size_t vpos = src.find("#version");
			if (vpos != std::string::npos) {
				size_t nl = src.find('\n', vpos);
				if (nl != std::string::npos) src.erase(vpos, nl - vpos + 1);
			}
			src = std::string(SHADERTOY_HEADER_SRC) + src + std::string(SHADERTOY_FOOTER_SRC);
			vertSrc = VERTEX_SHADER_330_SRC;
		} else if (usesGLSL330(src)) {
			vertSrc = VERTEX_SHADER_330_SRC;
		} else if (src.find("#version") == std::string::npos) {
			src = "#version 120\n" + src;
		}

		std::string label = std::string(namePrefix) + fn;
		GLuint prog = linkProgram(vertSrc, src.c_str(), label.c_str());
		if (!prog) continue;

		ShaderEntry entry;
		entry.name = label;
		size_t dot = entry.name.rfind('.');
		if (dot != std::string::npos) entry.name.resize(dot);
		entry.path = fullPath;
		entry.program = prog;
		entry.isShadertoy = isShadertoy;
		populateUniforms(entry);
		gShaders.push_back(entry);
	}
}

static void loadAllShaders(bool announce) {
	if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size())
		gDesiredShaderName = gShaders[gCurrentShader].name;

	clearShaders(true);

	// Load main shaders first, then legacy shaders under plugins\MarmaladeSkies\legacy
	scanShaderDir("plugins\\MarmaladeSkies", "");
	scanShaderDir("plugins\\MarmaladeSkies\\legacy", "legacy/");

	if (gShaders.empty()) {
		GLuint prog = linkProgram(VERTEX_SHADER_120_SRC, FALLBACK_SKY_SRC, "builtin_aurora");
		if (prog) {
			ShaderEntry entry;
			entry.name = "builtin_aurora";
			entry.program = prog;
			entry.isShadertoy = false;
			populateUniforms(entry);
			gShaders.push_back(entry);
		}
		if (announce)
			print("MarmaladeSkies: no .frag files in plugins\\MarmaladeSkies\\, using built-in shader.");
	} else if (announce) {
		char countBuf[32];
		snprintf(countBuf, sizeof(countBuf), "%d", (int)gShaders.size());
		print("MarmaladeSkies: loaded %s shaders from plugins\\MarmaladeSkies\\", countBuf);
	}

	gCurrentShader = 0;
	if (!gDesiredShaderName.empty()) {
		for (int i = 0; i < (int)gShaders.size(); i++) {
			if (_stricmp(gShaders[i].name.c_str(), gDesiredShaderName.c_str()) == 0) {
				gCurrentShader = i;
				break;
			}
		}
	}
	if (!gShaders.empty())
		gDesiredShaderName = gShaders[gCurrentShader].name;
	gEverLoaded = true;
}

static bool createFboPool(GLenum internalFmt, GLenum pixelType) {
	GLint prevFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
	GLint prevTex = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);

	for (int i = 0; i < 3; i++)
		gFboTex[i] = TEX_ID_FBO_BASE + (GLuint)i;
	glfn.glGenFramebuffers(3, gFbo);

	bool ok = true;
	for (int i = 0; i < 3; i++) {
		glBindTexture(GL_TEXTURE_2D, gFboTex[i]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
		glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, FBO_SIZE, FBO_SIZE, 0, GL_RGBA, pixelType, NULL);

		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[i]);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gFboTex[i], 0);
		if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			ok = false;
			break;
		}
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
	}

	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);

	if (!ok) {
		glfn.glDeleteFramebuffers(3, gFbo);
		glDeleteTextures(3, gFboTex);
		gFbo[0] = gFbo[1] = gFbo[2] = 0;
		gFboTex[0] = gFboTex[1] = gFboTex[2] = 0;
	}
	return ok;
}

static void initFeedbackFbos() {
	gFboReady = false;
	gFboHdr = false;
	gPingSlot = 0;
	gPongSlot = 1;
	gFreezeSlot = 2;
	if (!glfn.hasFbo) return;

	// Prefer 16-bit half-float HDR FBOs (eliminates 8-bit dark trail banding).
	if (createFboPool(GL_RGBA16F, GL_HALF_FLOAT)) {
		gFboReady = true;
		gFboHdr = true;
	} else if (createFboPool(GL_RGBA8, GL_UNSIGNED_BYTE)) {
		gFboReady = true;
		gFboHdr = false;
	}
}

static void clearFboSlot(int slot) {
	if (!gFboReady || slot < 0 || slot > 2) return;
	GLint prevFbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[slot]);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
}

static void clearActiveFeedbackFbos() {
	clearFboSlot(gPingSlot);
	clearFboSlot(gPongSlot);
}

static void switchToShader(int newIdx) {
	if (gShaders.empty()) return;
	newIdx = ((newIdx % (int)gShaders.size()) + (int)gShaders.size()) % (int)gShaders.size();
	gAutoCycleAccum = 0.0f;

	if (newIdx == gCurrentShader) return;

	if (gFadeSec > 0.01f && gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size()) {
		gPrevShader = gCurrentShader;
		gFadeT = 0.0f;
		gPrevFrozenFeedback = gShaders[gPrevShader].usesFeedback;
		if (gPrevFrozenFeedback) {
			// Freeze the outgoing feedback shader's latest frame in gFreezeSlot without copying!
			int tmp = gFreezeSlot;
			gFreezeSlot = gPingSlot;
			gPingSlot = tmp;
		}
		clearActiveFeedbackFbos();
	} else {
		gPrevShader = -1;
		gFadeT = 1.0f;
		gPrevFrozenFeedback = false;
		clearActiveFeedbackFbos();
	}
	gCurrentShader = newIdx;
	gDesiredShaderName = gShaders[gCurrentShader].name;
}

static bool ensureGLReady() {
	HGLRC curCtx = wglGetCurrentContext();
	if (!curCtx) return false;

	if (curCtx != gLastCtx) {
		// Preserve the currently selected shader name before wiping the dead context's programs.
		if (gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size())
			gDesiredShaderName = gShaders[gCurrentShader].name;

		clearShaders(false);
		gAudioTex = 0;
		gProjectProg = 0;
		gFbo[0] = gFbo[1] = gFbo[2] = 0;
		gFboTex[0] = gFboTex[1] = gFboTex[2] = 0;
		gFboReady = false;
		gFboHdr = false;
		gGlReady = false;
		gLastCtx = curCtx;

		if (!loadGLFuncs()) {
			const char* ver = (const char*)glGetString(GL_VERSION);
			print("MarmaladeSkies: OpenGL shaders unavailable (GL %s).", ver ? ver : "?");
			return false;
		}

		// Create 512x2 audio texture using our reserved high-range texture ID
		// (avoids colliding with Tribes 1.40's low texture IDs).
		GLint prevTex = 0;
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
		gAudioTex = TEX_ID_AUDIO;
		glBindTexture(GL_TEXTURE_2D, gAudioTex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		unsigned char zero[2 * 512];
		memset(zero, 0, sizeof(zero));
		memset(zero + 512, 128, 512);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 512, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, zero);
		glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);

		gProjectProg = linkProgram(VERTEX_SHADER_120_SRC, PROJECT_SHADER_SRC, "project_fbo");
		if (gProjectProg) {
			gProjLocTex = glfn.glGetUniformLocation(gProjectProg, "uTex");
			gProjLocMode = glfn.glGetUniformLocation(gProjectProg, "uProjection");
			gProjLocAlpha = glfn.glGetUniformLocation(gProjectProg, "uAlpha");
			gProjLocHaze = glfn.glGetUniformLocation(gProjectProg, "uHazeColor");
			gProjLocHorizon = glfn.glGetUniformLocation(gProjectProg, "uHorizonBlend");
			gProjLocFwd = glfn.glGetUniformLocation(gProjectProg, "uCamForward");
			gProjLocRight = glfn.glGetUniformLocation(gProjectProg, "uCamRight");
			gProjLocUp = glfn.glGetUniformLocation(gProjectProg, "uCamUp");
		}

		initFeedbackFbos();
		loadAllShaders(!gEverLoaded);
		gAudio.start(gExcludeGameAudio);
		gGlReady = true;
	}

	if (gReloadPending) {
		gReloadPending = false;
		loadAllShaders(true);
		clearActiveFeedbackFbos();
	}

	return gGlReady && !gShaders.empty();
}

static void drawFullscreenQuad() {
	glBegin(GL_QUADS);
	glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f, -1.0f);
	glTexCoord2f(1.0f, 0.0f); glVertex2f( 1.0f, -1.0f);
	glTexCoord2f(1.0f, 1.0f); glVertex2f( 1.0f,  1.0f);
	glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f,  1.0f);
	glEnd();
}

static void mulRowMat3(const float* m, float x, float y, float z, float out[3]) {
	out[0] = x * m[0] + y * m[3] + z * m[6];
	out[1] = x * m[1] + y * m[4] + z * m[7];
	out[2] = x * m[2] + y * m[5] + z * m[8];
}

static void setBlendState(float alphaVal, bool forceAlphaBlend) {
	if (gBlendMode == 1) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE);
	} else if (forceAlphaBlend || alphaVal < 0.999f) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}
}

static void bindShaderUniforms(const ShaderEntry& sh, float dt, float resW, float resH,
	float alphaVal, const float camFwd[3], const float camRight[3], const float camUp[3],
	const float haze[3]) {
	if (sh.locTime >= 0) glfn.glUniform1f(sh.locTime, gElapsed);
	if (sh.locTimeDelta >= 0) glfn.glUniform1f(sh.locTimeDelta, dt);
	if (sh.locFrame >= 0) glfn.glUniform1i(sh.locFrame, gFrameCounter);
	if (sh.locRes >= 0) {
		if (sh.isShadertoy)
			glfn.glUniform3f(sh.locRes, resW, resH, 1.0f);
		else
			glfn.glUniform2f(sh.locRes, resW, resH);
	}
	if (sh.locMouse >= 0 && glfn.glUniform4f) glfn.glUniform4f(sh.locMouse, 0.0f, 0.0f, 0.0f, 0.0f);
	if (sh.locChanRes >= 0 && glfn.glUniform3fv) {
		static const float cres[12] = {
			512.0f, 2.0f, 1.0f,
			(float)FBO_SIZE, (float)FBO_SIZE, 1.0f,
			1.0f, 1.0f, 1.0f,
			1.0f, 1.0f, 1.0f
		};
		glfn.glUniform3fv(sh.locChanRes, 4, cres);
	}
	if (sh.locAudio >= 0) glfn.glUniform1i(sh.locAudio, 0);
	if (sh.locBass >= 0) glfn.glUniform1f(sh.locBass, gSnap.bass);
	if (sh.locMid >= 0) glfn.glUniform1f(sh.locMid, gSnap.mid);
	if (sh.locTreble >= 0) glfn.glUniform1f(sh.locTreble, gSnap.treble);
	if (sh.locEnergy >= 0) glfn.glUniform1f(sh.locEnergy, gSnap.energy);
	if (sh.locBeat >= 0) glfn.glUniform1f(sh.locBeat, gSnap.beat);
	if (sh.locBassTime >= 0) glfn.glUniform1f(sh.locBassTime, gSnap.bassTime * gSpeed);
	if (sh.locMidTime >= 0) glfn.glUniform1f(sh.locMidTime, gSnap.midTime * gSpeed);
	if (sh.locTrebleTime >= 0) glfn.glUniform1f(sh.locTrebleTime, gSnap.trebleTime * gSpeed);
	if (sh.locBeatTime >= 0) glfn.glUniform1f(sh.locBeatTime, gSnap.beatTime * gSpeed);
	if (sh.locHazeColor >= 0) glfn.glUniform3f(sh.locHazeColor, haze[0], haze[1], haze[2]);
	if (sh.locHorizonBlend >= 0) glfn.glUniform1f(sh.locHorizonBlend, gHorizonBlend);
	if (sh.locAlpha >= 0) glfn.glUniform1f(sh.locAlpha, alphaVal);
	if (sh.locCamFwd >= 0) glfn.glUniform3f(sh.locCamFwd, camFwd[0], camFwd[1], camFwd[2]);
	if (sh.locCamRight >= 0) glfn.glUniform3f(sh.locCamRight, camRight[0], camRight[1], camRight[2]);
	if (sh.locCamUp >= 0) glfn.glUniform3f(sh.locCamUp, camUp[0], camUp[1], camUp[2]);
}

static void drawProjectedTexture(GLuint texId, float alphaVal, bool forceBlend,
	const float camFwd[3], const float camRight[3], const float camUp[3], const float haze[3]) {
	if (!gProjectProg) return;
	setBlendState(alphaVal, forceBlend);
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texId);
	glfn.glUseProgram(gProjectProg);
	if (gProjLocTex >= 0) glfn.glUniform1i(gProjLocTex, 0);
	if (gProjLocMode >= 0) glfn.glUniform1i(gProjLocMode, gProjection);
	if (gProjLocAlpha >= 0) glfn.glUniform1f(gProjLocAlpha, alphaVal);
	if (gProjLocHaze >= 0) glfn.glUniform3f(gProjLocHaze, haze[0], haze[1], haze[2]);
	if (gProjLocHorizon >= 0) glfn.glUniform1f(gProjLocHorizon, gHorizonBlend);
	if (gProjLocFwd >= 0) glfn.glUniform3f(gProjLocFwd, camFwd[0], camFwd[1], camFwd[2]);
	if (gProjLocRight >= 0) glfn.glUniform3f(gProjLocRight, camRight[0], camRight[1], camRight[2]);
	if (gProjLocUp >= 0) glfn.glUniform3f(gProjLocUp, camUp[0], camUp[1], camUp[2]);
	drawFullscreenQuad();
}

static void renderShaderPass(const ShaderEntry& sh, float dt, const GLint vp[4], GLint prevFbo,
	float alphaVal, bool forceBlend, const float camFwd[3], const float camRight[3],
	const float camUp[3], const float haze[3]) {
	if (!sh.program) return;

	if (sh.usesFeedback && gFboReady && gProjectProg) {
		// Pass 1: update HDR ping-pong FBO
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[gPongSlot]);
		glViewport(0, 0, FBO_SIZE, FBO_SIZE);
		glDisable(GL_BLEND);

		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, gAudioTex);
		glfn.glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, gFboTex[gPingSlot]);

		glfn.glUseProgram(sh.program);
		bindShaderUniforms(sh, dt, (float)FBO_SIZE, (float)FBO_SIZE, 1.0f, camFwd, camRight, camUp, haze);
		glfn.glUniform1i(sh.locPrevFrame, 1);
		drawFullscreenQuad();

		int tmp = gPingSlot;
		gPingSlot = gPongSlot;
		gPongSlot = tmp;

		// Pass 2: project HDR FBO onto 3D sky
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		glViewport(vp[0], vp[1], vp[2], vp[3]);
		drawProjectedTexture(gFboTex[gPingSlot], alphaVal, forceBlend, camFwd, camRight, camUp, haze);
	} else {
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, gAudioTex);
		setBlendState(alphaVal, forceBlend);
		glfn.glUseProgram(sh.program);
		bindShaderUniforms(sh, dt, (float)vp[2], (float)vp[3], alphaVal, camFwd, camRight, camUp, haze);
		drawFullscreenQuad();
	}
}

static void renderMarmaladeSkies(char* surface, char* camera) {
	if (!ensureGLReady()) return;

	// Perspective camera only (type == 0 at +0x04; 1 is ortho commander map)
	if (!camera || *(int*)(camera + 0x04) != 0) return;

	// Read live map haze color stored by GFXSurface::setHazeColor at surface + 0x30..0x38
	if (surface) {
		gMapHaze[0] = *(const float*)(surface + 0x30);
		gMapHaze[1] = *(const float*)(surface + 0x34);
		gMapHaze[2] = *(const float*)(surface + 0x38);
	}
	const float* activeHaze = gCustomHazeOn ? gCustomHaze : gMapHaze;

	// Read TS::Camera fields (verified against Tribes 1.40 buildProjectionMatrix & screenToWorldRay)
	const float* m = (const float*)(camera + 0x74);
	float fWsX = *(const float*)(camera + 0x158);
	float fWsY = *(const float*)(camera + 0x15c);
	float fWcX = *(const float*)(camera + 0x160);
	float fWcY = *(const float*)(camera + 0x164);
	float fNear = *(const float*)(camera + 0x1a8);
	if (fabsf(fWsX) < 1e-6f || fabsf(fWsY) < 1e-6f || fabsf(fNear) < 1e-6f) return;

	float camFwd[3], camRight[3], camUp[3];
	mulRowMat3(m, fWcX, fNear, fWcY, camFwd);
	mulRowMat3(m, fWsX, 0.0f,  0.0f, camRight);
	mulRowMat3(m, 0.0f, 0.0f,  fWsY, camUp);

	// Step timers
	if (!gTimerInit) {
		QueryPerformanceFrequency(&gFreq);
		QueryPerformanceCounter(&gLastTime);
		gTimerInit = true;
	}
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	float dt = (float)((double)(now.QuadPart - gLastTime.QuadPart) / (double)gFreq.QuadPart);
	gLastTime = now;
	if (dt < 0.0f) dt = 0.0f;
	if (dt > 0.1f) dt = 0.1f;
	gElapsed += dt * gSpeed;
	gFrameCounter++;

	if (gAutoCycleSec > 0.0f && gShaders.size() > 1) {
		gAutoCycleAccum += dt;
		if (gAutoCycleAccum >= gAutoCycleSec) {
			switchToShader(gCurrentShader + 1);
		}
	}

	if (gFadeT < 1.0f) {
		if (gFadeSec > 0.01f)
			gFadeT += dt / gFadeSec;
		else
			gFadeT = 1.0f;
		if (gFadeT >= 1.0f) {
			gFadeT = 1.0f;
			gPrevShader = -1;
			gPrevFrozenFeedback = false;
		}
	}

	gAudio.updateSnapshot(dt, gGain, gSnap);

	if (gCurrentShader < 0 || gCurrentShader >= (int)gShaders.size())
		gCurrentShader = 0;

	// Explicitly save only the OpenGL state we touch (faster and avoids AMD driver quirks
	// with glPushAttrib(GL_ALL_ATTRIB_BITS) + FBOs/shaders).
	GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
	GLboolean prevDepthMask = GL_TRUE;
	glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);
	GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
	GLboolean prevLighting = glIsEnabled(GL_LIGHTING);
	GLboolean prevFog = glIsEnabled(GL_FOG);
	GLboolean prevAlphaTest = glIsEnabled(GL_ALPHA_TEST);
	GLboolean prevBlend = glIsEnabled(GL_BLEND);
	GLint prevBlendSrc = GL_SRC_ALPHA, prevBlendDst = GL_ONE_MINUS_SRC_ALPHA;
	glGetIntegerv(GL_BLEND_SRC, &prevBlendSrc);
	glGetIntegerv(GL_BLEND_DST, &prevBlendDst);
	GLint prevMatrixMode = GL_MODELVIEW;
	glGetIntegerv(GL_MATRIX_MODE, &prevMatrixMode);
	GLint prevUnpackAlign = 4;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpackAlign);

	GLint prevProgram = 0;
	glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
	GLint prevActiveTex = GL_TEXTURE0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);

	glfn.glActiveTexture(GL_TEXTURE0);
	GLint prevTex0 = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex0);

	glfn.glActiveTexture(GL_TEXTURE1);
	GLint prevTex1 = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex1);

	GLint prevFbo = 0;
	if (glfn.hasFbo) glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

	GLint vp[4] = { 0, 0, 1, 1 };
	glGetIntegerv(GL_VIEWPORT, vp);

	glMatrixMode(GL_PROJECTION);
	glPushMatrix();
	glLoadIdentity();
	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();

	// Upload audio texture on unit 0
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, gAudioTex);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE, gSnap.tex);
	glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpackAlign);

	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDisable(GL_CULL_FACE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_ALPHA_TEST);

	bool crossfading = (gFadeT < 1.0f && gPrevShader >= 0 && gPrevShader < (int)gShaders.size());
	if (crossfading) {
		float w = gFadeT * gFadeT * (3.0f - 2.0f * gFadeT); // smoothstep crossfade
		bool opaqueNormal = (gBlendMode == 0 && gAlpha >= 0.999f);
		float outAlpha = opaqueNormal ? 1.0f : gAlpha * (1.0f - w);
		float inAlpha = opaqueNormal ? w : gAlpha * w;

		// Render outgoing shader
		if (gPrevFrozenFeedback && gFboReady) {
			drawProjectedTexture(gFboTex[gFreezeSlot], outAlpha, !opaqueNormal, camFwd, camRight, camUp, activeHaze);
		} else {
			renderShaderPass(gShaders[gPrevShader], dt, vp, prevFbo, outAlpha, !opaqueNormal,
				camFwd, camRight, camUp, activeHaze);
		}

		// Blend incoming shader smoothly on top
		renderShaderPass(gShaders[gCurrentShader], dt, vp, prevFbo, inAlpha, true,
			camFwd, camRight, camUp, activeHaze);
	} else {
		renderShaderPass(gShaders[gCurrentShader], dt, vp, prevFbo, gAlpha, false,
			camFwd, camRight, camUp, activeHaze);
	}

	// Restore OpenGL state cleanly
	glfn.glUseProgram((GLuint)prevProgram);
	if (glfn.hasFbo) glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glViewport(vp[0], vp[1], vp[2], vp[3]);

	glfn.glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex1);
	glfn.glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex0);
	glfn.glActiveTexture((GLenum)prevActiveTex);

	glMatrixMode(GL_MODELVIEW);
	glPopMatrix();
	glMatrixMode(GL_PROJECTION);
	glPopMatrix();
	glMatrixMode((GLenum)prevMatrixMode);

	if (prevDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
	glDepthMask(prevDepthMask);
	if (prevCull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
	if (prevLighting) glEnable(GL_LIGHTING); else glDisable(GL_LIGHTING);
	if (prevFog) glEnable(GL_FOG); else glDisable(GL_FOG);
	if (prevAlphaTest) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
	if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
	glBlendFunc((GLenum)prevBlendSrc, (GLenum)prevBlendDst);
}

// ---------------------------------------------------------------------------------------
// Sky::render vtable hook.

static SkyRenderFn gOrigSkyRender = NULL;

static void __fastcall hookSkyRender(void* self, void* /*edx*/, void* rc) {
	gOrigSkyRender(self, rc);

	if (!gEnabled || !rc) return;

	// Verify this is the OpenGL GFXSurface (same check as StarFix140).
	char* surface = *(char**)rc;
	void* setter = surface ? (*(void***)surface)[0x144 / 4] : NULL;
	if (setter != SET_DEPTH_MODE) return;

	// Apply optional custom fog/haze color via GFXSurface::setHazeColor (zero inline patches!)
	if (gCustomHazeOn) {
		setSurfaceHazeColor(surface, gCustomHaze);
	}

	char* camera = *((char**)rc + 1);
	renderMarmaladeSkies(surface, camera);
}

// ---------------------------------------------------------------------------------------
// Console commands.

static void announceCurrentShader() {
	if (gShaders.empty()) {
		print("MarmaladeSkies: no shaders loaded.");
		return;
	}
	const ShaderEntry& s = gShaders[gCurrentShader];
	const char* tag = s.usesFeedback ? " (feedback)" : (s.isShadertoy ? " (shadertoy)" : " (3D)");
	char idx[48];
	snprintf(idx, sizeof(idx), "[%d/%d]%s", gCurrentShader + 1, (int)gShaders.size(), tag);
	print("MarmaladeSkies: %s %s", s.name.c_str(), idx);
}

static const char* __cdecl cmdEnable(void*, int, int, const char**) {
	gEnabled = true;
	setVariable("MarmaladeSkies::Enabled", "True");
	print("MarmaladeSkies: enabled");
	return "True";
}

static const char* __cdecl cmdDisable(void*, int, int, const char**) {
	gEnabled = false;
	setVariable("MarmaladeSkies::Enabled", "False");
	print("MarmaladeSkies: disabled");
	return "True";
}

static const char* __cdecl cmdToggle(void*, int, int, const char**) {
	gEnabled = !gEnabled;
	setVariable("MarmaladeSkies::Enabled", gEnabled ? "True" : "False");
	print("MarmaladeSkies: %s", gEnabled ? "enabled" : "disabled");
	return gEnabled ? "True" : "False";
}

static const char* __cdecl cmdNext(void*, int, int, const char**) {
	if (gShaders.empty()) return "False";
	switchToShader(gCurrentShader + 1);
	announceCurrentShader();
	return gShaders[gCurrentShader].name.c_str();
}

static const char* __cdecl cmdPrev(void*, int, int, const char**) {
	if (gShaders.empty()) return "False";
	switchToShader(gCurrentShader - 1);
	announceCurrentShader();
	return gShaders[gCurrentShader].name.c_str();
}

static const char* __cdecl cmdRandom(void*, int, int, const char**) {
	if (gShaders.size() <= 1) return "False";
	unsigned int seed = GetTickCount() ^ (unsigned int)(gFrameCounter * 2654435761u);
	int next = (int)(seed % (unsigned int)gShaders.size());
	if (next == gCurrentShader) next = (next + 1) % (int)gShaders.size();
	switchToShader(next);
	announceCurrentShader();
	return gShaders[gCurrentShader].name.c_str();
}

static const char* __cdecl cmdAutoCycle(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::AutoCycle(seconds)  (0 = off)");
		return "False";
	}
	float sec = (float)atof(argv[1]);
	if (sec < 0.0f) sec = 0.0f;
	gAutoCycleSec = sec;
	gAutoCycleAccum = 0.0f;
	if (sec > 0.0f) {
		snprintf(gResultBuf, sizeof(gResultBuf), "%.1fs", sec);
		print("MarmaladeSkies: auto-cycling every %s", gResultBuf);
	} else {
		print("MarmaladeSkies: auto-cycle off");
	}
	return "True";
}

static const char* __cdecl cmdSetFade(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetFade(seconds)  (default 2.0, 0 = instant)");
		return "False";
	}
	float s = (float)atof(argv[1]);
	if (s < 0.0f) s = 0.0f;
	if (s > 10.0f) s = 10.0f;
	gFadeSec = s;
	snprintf(gResultBuf, sizeof(gResultBuf), "%.2fs", s);
	print("MarmaladeSkies: crossfade duration = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdSetShader(void*, int, int argc, const char** argv) {
	if (argc != 2 || gShaders.empty()) {
		print("MarmaladeSkies::SetShader(nameOrIndex)");
		return "False";
	}
	char* endp = NULL;
	long num = strtol(argv[1], &endp, 10);
	if (endp && *endp == 0 && num >= 0 && num < (long)gShaders.size()) {
		switchToShader((int)num);
		announceCurrentShader();
		return "True";
	}
	for (int i = 0; i < (int)gShaders.size(); i++) {
		if (_stricmp(gShaders[i].name.c_str(), argv[1]) == 0 ||
			strstr(gShaders[i].name.c_str(), argv[1]) != NULL) {
			switchToShader(i);
			announceCurrentShader();
			return "True";
		}
	}
	print("MarmaladeSkies: shader '%s' not found.", argv[1]);
	return "False";
}

static const char* __cdecl cmdList(void*, int, int, const char**) {
	if (gShaders.empty()) {
		print("MarmaladeSkies: no shaders loaded.");
		return "0";
	}
	for (int i = 0; i < (int)gShaders.size(); i++) {
		char prefix[48];
		snprintf(prefix, sizeof(prefix), "  %s%d: ", (i == gCurrentShader) ? "* " : "  ", i);
		print("%s%s", prefix, gShaders[i].name.c_str());
	}
	snprintf(gResultBuf, sizeof(gResultBuf), "%d", (int)gShaders.size());
	return gResultBuf;
}

static const char* __cdecl cmdReload(void*, int, int, const char**) {
	gReloadPending = true;
	print("MarmaladeSkies: reloading shaders on next frame...");
	return "True";
}

static const char* __cdecl cmdSetAlpha(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetAlpha(0.0..1.0)");
		return "False";
	}
	float a = (float)atof(argv[1]);
	if (a < 0.0f) a = 0.0f;
	if (a > 1.0f) a = 1.0f;
	gAlpha = a;
	return "True";
}

static const char* __cdecl cmdSetBlend(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetBlend(0=normal | 1=additive)");
		return "False";
	}
	gBlendMode = atoi(argv[1]) ? 1 : 0;
	print("MarmaladeSkies: blend mode = %s", gBlendMode ? "additive" : "normal");
	return "True";
}

static const char* __cdecl cmdSetHorizonBlend(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetHorizonBlend(0.0..1.0)  (default 0.35)");
		return "False";
	}
	float v = (float)atof(argv[1]);
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	gHorizonBlend = v;
	snprintf(gResultBuf, sizeof(gResultBuf), "%.2f", v);
	print("MarmaladeSkies: horizon fog blend = %s", gResultBuf);
	return "True";
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static const char* __cdecl cmdSetHaze(void*, int, int argc, const char** argv) {
	if (argc != 4) {
		print("MarmaladeSkies::SetHaze(r, g, b)  (0..255)");
		return "False";
	}
	gCustomHaze[0] = (float)clamp255(atoi(argv[1])) / 255.0f;
	gCustomHaze[1] = (float)clamp255(atoi(argv[2])) / 255.0f;
	gCustomHaze[2] = (float)clamp255(atoi(argv[3])) / 255.0f;
	gCustomHazeOn = true;
	snprintf(gResultBuf, sizeof(gResultBuf), "%d %d %d",
		clamp255(atoi(argv[1])), clamp255(atoi(argv[2])), clamp255(atoi(argv[3])));
	print("MarmaladeSkies: custom fog/haze = %s", gResultBuf);
	return "True";
}

static const char* __cdecl cmdResetHaze(void*, int, int, const char**) {
	gCustomHazeOn = false;
	print("MarmaladeSkies: map fog/haze restored");
	return "True";
}

static const char* __cdecl cmdSetGain(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetGain(float)");
		return "False";
	}
	float g = (float)atof(argv[1]);
	if (g < 0.05f) g = 0.05f;
	if (g > 10.0f) g = 10.0f;
	gGain = g;
	return "True";
}

static const char* __cdecl cmdSetSpeed(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetSpeed(float)");
		return "False";
	}
	gSpeed = (float)atof(argv[1]);
	return "True";
}

static const char* __cdecl cmdSetProjection(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::SetProjection(0=dome | 1=cube | 2=screen)");
		return "False";
	}
	int m = atoi(argv[1]);
	if (m < 0) m = 0;
	if (m > 2) m = 2;
	gProjection = m;
	static const char* names[3] = { "conformal 3D dome", "3D kaleidoscope cube", "screen-space" };
	print("MarmaladeSkies: feedback projection = %s", names[m]);
	return "True";
}

static const char* __cdecl cmdExcludeGameAudio(void*, int, int argc, const char** argv) {
	if (argc != 2) {
		print("MarmaladeSkies::ExcludeGameAudio(0|1)");
		return "False";
	}
	gExcludeGameAudio = atoi(argv[1]) != 0;
	gAudio.setExcludeGameAudio(gExcludeGameAudio);
	print("MarmaladeSkies: exclude Tribes audio = %s", gExcludeGameAudio ? "on" : "off");
	return "True";
}

static const char* __cdecl cmdInfo(void*, int, int, const char**) {
	const char* ver = gLastCtx ? (const char*)glGetString(GL_VERSION) : "not yet rendered";
	const char* ren = gLastCtx ? (const char*)glGetString(GL_RENDERER) : "";
	print("MarmaladeSkies %s | GL: %s", VERSION, ver ? ver : "?");
	if (ren && *ren) print("  Renderer: %s", ren);
	print("  Audio: %s", gAudio.statusText());
	char stats[160];
	snprintf(stats, sizeof(stats), "bass=%.2f mid=%.2f treble=%.2f beat=%.2f | FBO=%s | fade=%.1fs horizon=%.2f",
		gSnap.bass, gSnap.mid, gSnap.treble, gSnap.beat,
		gFboReady ? (gFboHdr ? "1024 RGBA16F HDR" : "1024 RGBA8") : "off",
		gFadeSec, gHorizonBlend);
	print("  State: %s", stats);
	announceCurrentShader();
	return "True";
}

static bool gCommandsAdded = false;

static void addCommands() {
	void* console = *CONSOLE;
	if (!console || gCommandsAdded) return;
	addCommand(console, 0, "MarmaladeSkies::Enable", cmdEnable, 0);
	addCommand(console, 0, "MarmaladeSkies::Disable", cmdDisable, 0);
	addCommand(console, 0, "MarmaladeSkies::Toggle", cmdToggle, 0);
	addCommand(console, 0, "MarmaladeSkies::Next", cmdNext, 0);
	addCommand(console, 0, "MarmaladeSkies::Prev", cmdPrev, 0);
	addCommand(console, 0, "MarmaladeSkies::Random", cmdRandom, 0);
	addCommand(console, 0, "MarmaladeSkies::AutoCycle", cmdAutoCycle, 0);
	addCommand(console, 0, "MarmaladeSkies::SetFade", cmdSetFade, 0);
	addCommand(console, 0, "MarmaladeSkies::SetShader", cmdSetShader, 0);
	addCommand(console, 0, "MarmaladeSkies::List", cmdList, 0);
	addCommand(console, 0, "MarmaladeSkies::Reload", cmdReload, 0);
	addCommand(console, 0, "MarmaladeSkies::SetAlpha", cmdSetAlpha, 0);
	addCommand(console, 0, "MarmaladeSkies::SetBlend", cmdSetBlend, 0);
	addCommand(console, 0, "MarmaladeSkies::SetHorizonBlend", cmdSetHorizonBlend, 0);
	addCommand(console, 0, "MarmaladeSkies::SetHaze", cmdSetHaze, 0);
	addCommand(console, 0, "MarmaladeSkies::ResetHaze", cmdResetHaze, 0);
	addCommand(console, 0, "MarmaladeSkies::SetGain", cmdSetGain, 0);
	addCommand(console, 0, "MarmaladeSkies::SetSpeed", cmdSetSpeed, 0);
	addCommand(console, 0, "MarmaladeSkies::SetProjection", cmdSetProjection, 0);
	addCommand(console, 0, "MarmaladeSkies::ExcludeGameAudio", cmdExcludeGameAudio, 0);
	addCommand(console, 0, "MarmaladeSkies::Info", cmdInfo, 0);
	setVariable("MarmaladeSkies::Version", VERSION);
	setVariable("MarmaladeSkies::Enabled", gEnabled ? "True" : "False");
	gCommandsAdded = true;
}

// ---------------------------------------------------------------------------------------
// Startup (installed safely on the game thread on frame 1, matching xSky).

static void* gOldEndFrame = NULL;
static bool gStarted = false;

static void setup() {
	static const BYTE expectedSky[10] = { 0x83, 0xec, 0x1c, 0x56, 0x8b, 0xf1, 0x80, 0x7e, 0x40, 0x00 };
	if ((DWORD)GetModuleHandleA(NULL) != 0x400000 ||
		*SKY_RENDER_SLOT != SKY_RENDER_ORIG ||
		memcmp(SKY_RENDER_ORIG, expectedSky, sizeof(expectedSky)) != 0) {
		setVariable("MarmaladeSkies::Loaded", "False");
		print("MarmaladeSkies: unsupported Tribes.exe or Sky::render already hooked.");
		return;
	}

	gOrigSkyRender = (SkyRenderFn)(*SKY_RENDER_SLOT);
	DWORD protect = 0;
	VirtualProtect(SKY_RENDER_SLOT, 4, PAGE_READWRITE, &protect);
	*SKY_RENDER_SLOT = (void*)hookSkyRender;
	VirtualProtect(SKY_RENDER_SLOT, 4, protect, &protect);

	setVariable("MarmaladeSkies::Loaded", "True");
	if (*CONSOLE)
		consolePrintf(*CONSOLE, 6, "MarmaladeSkies %s loaded (WASAPI audio + HDR GLSL/Shadertoy 3D sky)", VERSION);
}

static void __stdcall onFrame() {
	if (!gStarted) {
		gStarted = true;
		addCommands();
		setup();
	}
}

__declspec(naked) static void frameHook() {
	__asm {
		pushfd
		pushad
		call onFrame
		popad
		popfd
		jmp dword ptr [gOldEndFrame]
	}
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID reserved) {
	if (reason == DLL_PROCESS_ATTACH) {
		if ((DWORD)GetModuleHandleA(NULL) != 0x400000) return TRUE;
		if (*CONSOLE) addCommands();
		DWORD protect = 0;
		VirtualProtect(ENDFRAME_SLOT, 4, PAGE_READWRITE, &protect);
		gOldEndFrame = *ENDFRAME_SLOT;
		*ENDFRAME_SLOT = (void*)frameHook;
		VirtualProtect(ENDFRAME_SLOT, 4, protect, &protect);
	} else if (reason == DLL_PROCESS_DETACH && reserved == NULL) {
		gAudio.stop();
	}
	return TRUE;
}
