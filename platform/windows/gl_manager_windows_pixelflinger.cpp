/**************************************************************************/
/*  gl_manager_windows_pixelflinger.cpp                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "gl_manager_windows_pixelflinger.h"

#if defined(WINDOWS_ENABLED) && defined(GLES1_ENABLED)

#include "core/os/os.h"

typedef int EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLSurface;
typedef void *EGLContext;

#define PF_EGL_NONE 0x3038
#define PF_EGL_RED_SIZE 0x3024
#define PF_EGL_GREEN_SIZE 0x3023
#define PF_EGL_BLUE_SIZE 0x3022
#define PF_EGL_ALPHA_SIZE 0x3021
#define PF_EGL_DEPTH_SIZE 0x3025
#define PF_EGL_SURFACE_TYPE 0x3033
#define PF_EGL_WINDOW_BIT 0x0004
#define PF_EGL_OPENGL_ES_API 0x30A0

typedef EGLDisplay(APIENTRY *PFN_eglGetDisplay)(HDC);
typedef EGLBoolean(APIENTRY *PFN_eglInitialize)(EGLDisplay, EGLint *, EGLint *);
typedef EGLBoolean(APIENTRY *PFN_eglTerminate)(EGLDisplay);
typedef EGLBoolean(APIENTRY *PFN_eglBindAPI)(EGLenum);
typedef EGLBoolean(APIENTRY *PFN_eglChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
typedef EGLSurface(APIENTRY *PFN_eglCreateWindowSurface)(EGLDisplay, EGLConfig, HWND, const EGLint *);
typedef EGLBoolean(APIENTRY *PFN_eglDestroySurface)(EGLDisplay, EGLSurface);
typedef EGLContext(APIENTRY *PFN_eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
typedef EGLBoolean(APIENTRY *PFN_eglDestroyContext)(EGLDisplay, EGLContext);
typedef EGLBoolean(APIENTRY *PFN_eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
typedef EGLBoolean(APIENTRY *PFN_eglSwapBuffers)(EGLDisplay, EGLSurface);
typedef EGLBoolean(APIENTRY *PFN_eglSwapInterval)(EGLDisplay, EGLint);
typedef EGLint(APIENTRY *PFN_eglGetError)(void);
typedef void *(APIENTRY *PFN_eglGetProcAddress)(const char *);

static PFN_eglGetDisplay pf_eglGetDisplay = nullptr;
static PFN_eglInitialize pf_eglInitialize = nullptr;
static PFN_eglTerminate pf_eglTerminate = nullptr;
static PFN_eglBindAPI pf_eglBindAPI = nullptr;
static PFN_eglChooseConfig pf_eglChooseConfig = nullptr;
static PFN_eglCreateWindowSurface pf_eglCreateWindowSurface = nullptr;
static PFN_eglDestroySurface pf_eglDestroySurface = nullptr;
static PFN_eglCreateContext pf_eglCreateContext = nullptr;
static PFN_eglDestroyContext pf_eglDestroyContext = nullptr;
static PFN_eglMakeCurrent pf_eglMakeCurrent = nullptr;
static PFN_eglSwapBuffers pf_eglSwapBuffers = nullptr;
static PFN_eglSwapInterval pf_eglSwapInterval = nullptr;
static PFN_eglGetError pf_eglGetError = nullptr;
static PFN_eglGetProcAddress pf_eglGetProcAddress = nullptr;

HMODULE GLManagerPixelFlinger_Windows::pixelflinger_dll = nullptr;

void *GLManagerPixelFlinger_Windows::resolve_symbol(const char *p_name) {
	if (!pixelflinger_dll || !p_name) {
		return nullptr;
	}
	void *ptr = (void *)GetProcAddress(pixelflinger_dll, p_name);
	if (!ptr && pf_eglGetProcAddress) {
		ptr = pf_eglGetProcAddress(p_name);
	}
	return ptr;
}

Error GLManagerPixelFlinger_Windows::initialize() {
	if (!pixelflinger_dll) {
		pixelflinger_dll = LoadLibraryW(L"libGLES_pixelflinger.dll");
		if (!pixelflinger_dll) {
			ERR_PRINT("PixelFlinger: Could not load libGLES_pixelflinger.dll.");
			return ERR_CANT_CREATE;
		}
	}

#define LOAD_PFEGL(fn) \
	pf_##fn = (PFN_##fn)(void *)GetProcAddress(pixelflinger_dll, #fn); \
	if (!pf_##fn) { \
		ERR_PRINT("PixelFlinger: Missing EGL symbol " #fn); \
		return ERR_CANT_CREATE; \
	}

	LOAD_PFEGL(eglGetDisplay);
	LOAD_PFEGL(eglInitialize);
	LOAD_PFEGL(eglTerminate);
	LOAD_PFEGL(eglBindAPI);
	LOAD_PFEGL(eglChooseConfig);
	LOAD_PFEGL(eglCreateWindowSurface);
	LOAD_PFEGL(eglDestroySurface);
	LOAD_PFEGL(eglCreateContext);
	LOAD_PFEGL(eglDestroyContext);
	LOAD_PFEGL(eglMakeCurrent);
	LOAD_PFEGL(eglSwapBuffers);
	LOAD_PFEGL(eglSwapInterval);
	LOAD_PFEGL(eglGetError);
	LOAD_PFEGL(eglGetProcAddress);
#undef LOAD_PFEGL

	return OK;
}

Error GLManagerPixelFlinger_Windows::window_create(DisplayServer::WindowID p_window_id, HWND p_hwnd, int p_width, int p_height) {
	HDC hdc = GetDC(p_hwnd);
	if (!hdc) {
		return ERR_CANT_CREATE;
	}

	EGLDisplay dpy = pf_eglGetDisplay(hdc);
	if (!dpy) {
		dpy = pf_eglGetDisplay(nullptr);
	}
	if (!dpy) {
		ERR_PRINT(vformat("PixelFlinger: eglGetDisplay failed (0x%x).", pf_eglGetError()));
		ReleaseDC(p_hwnd, hdc);
		return ERR_CANT_CREATE;
	}

	EGLint major = 0, minor = 0;
	if (!pf_eglInitialize(dpy, &major, &minor)) {
		ERR_PRINT(vformat("PixelFlinger: eglInitialize failed (0x%x).", pf_eglGetError()));
		ReleaseDC(p_hwnd, hdc);
		return ERR_CANT_CREATE;
	}

	pf_eglBindAPI(PF_EGL_OPENGL_ES_API);

	const EGLint attribs_rgba8[] = {
		PF_EGL_RED_SIZE, 8,
		PF_EGL_GREEN_SIZE, 8,
		PF_EGL_BLUE_SIZE, 8,
		PF_EGL_ALPHA_SIZE, 8,
		PF_EGL_DEPTH_SIZE, 16,
		PF_EGL_SURFACE_TYPE, PF_EGL_WINDOW_BIT,
		PF_EGL_NONE
	};

	const EGLint attribs_rgb565[] = {
		PF_EGL_RED_SIZE, 5,
		PF_EGL_GREEN_SIZE, 6,
		PF_EGL_BLUE_SIZE, 5,
		PF_EGL_DEPTH_SIZE, 16,
		PF_EGL_SURFACE_TYPE, PF_EGL_WINDOW_BIT,
		PF_EGL_NONE
	};

	EGLConfig config = nullptr;
	EGLint num_configs = 0;
	if (!pf_eglChooseConfig(dpy, attribs_rgba8, &config, 1, &num_configs) || num_configs == 0) {
		if (!pf_eglChooseConfig(dpy, attribs_rgb565, &config, 1, &num_configs) || num_configs == 0) {
			ERR_PRINT(vformat("PixelFlinger: eglChooseConfig failed (0x%x).", pf_eglGetError()));
			pf_eglTerminate(dpy);
			ReleaseDC(p_hwnd, hdc);
			return ERR_CANT_CREATE;
		}
	}

	EGLSurface surface = pf_eglCreateWindowSurface(dpy, config, p_hwnd, nullptr);
	if (!surface) {
		ERR_PRINT(vformat("PixelFlinger: eglCreateWindowSurface failed (0x%x).", pf_eglGetError()));
		pf_eglTerminate(dpy);
		ReleaseDC(p_hwnd, hdc);
		return ERR_CANT_CREATE;
	}

	if (!_shared_context) {
		_shared_context = pf_eglCreateContext(dpy, config, nullptr, nullptr);
		if (!_shared_context) {
			ERR_PRINT(vformat("PixelFlinger: eglCreateContext failed (0x%x).", pf_eglGetError()));
			pf_eglDestroySurface(dpy, surface);
			pf_eglTerminate(dpy);
			ReleaseDC(p_hwnd, hdc);
			return ERR_CANT_CREATE;
		}
	}

	RECT rect = {};
	GetClientRect(p_hwnd, &rect);

	GLWindow win;
	win.hwnd = p_hwnd;
	win.hdc = hdc;
	win.display = dpy;
	win.config = config;
	win.surface = surface;
	win.width = rect.right - rect.left;
	win.height = rect.bottom - rect.top;
	_windows[p_window_id] = win;

	window_make_current(p_window_id);
	return OK;
}

void GLManagerPixelFlinger_Windows::window_destroy(DisplayServer::WindowID p_window_id) {
	if (!_windows.has(p_window_id)) {
		return;
	}
	GLWindow &win = _windows[p_window_id];
	if (_current_window == &win) {
		release_current();
	}
	if (win.surface) {
		pf_eglDestroySurface(win.display, win.surface);
		win.surface = nullptr;
	}
	if (_windows.size() == 1 && _shared_context) {
		pf_eglDestroyContext(win.display, _shared_context);
		_shared_context = nullptr;
	}
	if (win.display) {
		pf_eglTerminate(win.display);
	}
	if (win.hdc && win.hwnd) {
		ReleaseDC(win.hwnd, win.hdc);
	}
	_windows.erase(p_window_id);
}

void GLManagerPixelFlinger_Windows::window_resize(DisplayServer::WindowID p_window_id, int p_width, int p_height) {
	if (!_windows.has(p_window_id) || p_width <= 0 || p_height <= 0) {
		return;
	}

	GLWindow &win = _windows[p_window_id];
	const bool was_current = (_current_window == &win);

	if (was_current) {
		pf_eglMakeCurrent(win.display, nullptr, nullptr, nullptr);
	}

	if (win.surface) {
		pf_eglDestroySurface(win.display, win.surface);
		win.surface = nullptr;
	}

	RECT rect = {};
	GetClientRect(win.hwnd, &rect);
	win.width = rect.right - rect.left;
	win.height = rect.bottom - rect.top;

	win.surface = pf_eglCreateWindowSurface(win.display, win.config, win.hwnd, nullptr);
	if (was_current) {
		if (win.surface) {
			pf_eglMakeCurrent(win.display, win.surface, win.surface, _shared_context);
		} else {
			_current_window = nullptr;
		}
	}
}

void GLManagerPixelFlinger_Windows::window_make_current(DisplayServer::WindowID p_window_id) {
	if (!_windows.has(p_window_id)) {
		return;
	}
	GLWindow &win = _windows[p_window_id];

	RECT rect = {};
	if (GetClientRect(win.hwnd, &rect)) {
		const int client_w = rect.right - rect.left;
		const int client_h = rect.bottom - rect.top;
		if (client_w > 0 && client_h > 0 && (client_w != win.width || client_h != win.height)) {
			window_resize(p_window_id, client_w, client_h);
		}
	}

	if (_current_window == &win) {
		return;
	}
	pf_eglMakeCurrent(win.display, win.surface, win.surface, _shared_context);
	_current_window = &win;
}

void GLManagerPixelFlinger_Windows::release_current() {
	if (!_current_window) {
		return;
	}
	pf_eglMakeCurrent(_current_window->display, nullptr, nullptr, nullptr);
	_current_window = nullptr;
}

void GLManagerPixelFlinger_Windows::swap_buffers() {
	if (!_current_window) {
		return;
	}
	pf_eglSwapBuffers(_current_window->display, _current_window->surface);
}

void GLManagerPixelFlinger_Windows::set_use_vsync(DisplayServer::WindowID p_window_id, bool p_use) {
	if (!_windows.has(p_window_id)) {
		return;
	}
	GLWindow &win = _windows[p_window_id];
	if (_current_window != &win) {
		window_make_current(p_window_id);
	}
	win.use_vsync = p_use;
	pf_eglSwapInterval(win.display, p_use ? 1 : 0);
}

bool GLManagerPixelFlinger_Windows::is_using_vsync(DisplayServer::WindowID p_window_id) const {
	if (!_windows.has(p_window_id)) {
		return false;
	}
	return _windows[p_window_id].use_vsync;
}

GLManagerPixelFlinger_Windows::~GLManagerPixelFlinger_Windows() {
	while (!_windows.is_empty()) {
		window_destroy(_windows.front()->key());
	}
}

#endif // WINDOWS_ENABLED && GLES1_ENABLED
