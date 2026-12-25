/**************************************************************************/
/*  gl_manager_windows_vincent.cpp                                        */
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

#include "gl_manager_windows_vincent.h"

#if defined(WINDOWS_ENABLED) && defined(GLES1_ENABLED)

#include "core/os/os.h"

typedef int EGLint;
typedef unsigned int EGLBoolean;
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLSurface;
typedef void *EGLContext;

#define VINCENT_EGL_NONE 0x3038
#define VINCENT_EGL_RED_SIZE 0x3024
#define VINCENT_EGL_GREEN_SIZE 0x3023
#define VINCENT_EGL_BLUE_SIZE 0x3022
#define VINCENT_EGL_ALPHA_SIZE 0x3021
#define VINCENT_EGL_DEPTH_SIZE 0x3025
#define VINCENT_EGL_SURFACE_TYPE 0x3033
#define VINCENT_EGL_WINDOW_BIT 0x0004

typedef EGLDisplay(APIENTRY *PFN_eglGetDisplay)(HDC);
typedef EGLBoolean(APIENTRY *PFN_eglInitialize)(EGLDisplay, EGLint *, EGLint *);
typedef EGLBoolean(APIENTRY *PFN_eglTerminate)(EGLDisplay);
typedef EGLBoolean(APIENTRY *PFN_eglChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
typedef EGLSurface(APIENTRY *PFN_eglCreateWindowSurface)(EGLDisplay, EGLConfig, HWND, const EGLint *);
typedef EGLBoolean(APIENTRY *PFN_eglDestroySurface)(EGLDisplay, EGLSurface);
typedef EGLContext(APIENTRY *PFN_eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
typedef EGLBoolean(APIENTRY *PFN_eglDestroyContext)(EGLDisplay, EGLContext);
typedef EGLBoolean(APIENTRY *PFN_eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
typedef EGLBoolean(APIENTRY *PFN_eglSwapBuffers)(EGLDisplay, EGLSurface);
typedef void *(APIENTRY *PFN_eglGetProcAddress)(const char *);

static PFN_eglGetDisplay v_eglGetDisplay = nullptr;
static PFN_eglInitialize v_eglInitialize = nullptr;
static PFN_eglTerminate v_eglTerminate = nullptr;
static PFN_eglChooseConfig v_eglChooseConfig = nullptr;
static PFN_eglCreateWindowSurface v_eglCreateWindowSurface = nullptr;
static PFN_eglDestroySurface v_eglDestroySurface = nullptr;
static PFN_eglCreateContext v_eglCreateContext = nullptr;
static PFN_eglDestroyContext v_eglDestroyContext = nullptr;
static PFN_eglMakeCurrent v_eglMakeCurrent = nullptr;
static PFN_eglSwapBuffers v_eglSwapBuffers = nullptr;
static PFN_eglGetProcAddress v_eglGetProcAddress = nullptr;

HMODULE GLManagerVincent_Windows::vincent_dll = nullptr;

void *GLManagerVincent_Windows::resolve_symbol(const char *p_name) {
	if (!vincent_dll || !p_name) {
		return nullptr;
	}
	void *ptr = (void *)GetProcAddress(vincent_dll, p_name);
	if (!ptr && v_eglGetProcAddress) {
		ptr = v_eglGetProcAddress(p_name);
	}
	return ptr;
}

Error GLManagerVincent_Windows::initialize() {
	if (!vincent_dll) {
		vincent_dll = LoadLibraryW(L"libGLES_CL.dll");
		if (!vincent_dll) {
			vincent_dll = LoadLibraryW(L"libGLES_CM.dll");
		}
		if (!vincent_dll) {
			ERR_PRINT("Vincent ES: Could not load libGLES_CL.dll or libGLES_CM.dll.");
			return ERR_CANT_CREATE;
		}
	}

#define LOAD_VEGL(fn) \
	v_##fn = (PFN_##fn)(void *)GetProcAddress(vincent_dll, #fn); \
	if (!v_##fn) { \
		ERR_PRINT("Vincent ES: Missing EGL symbol " #fn); \
		return ERR_CANT_CREATE; \
	}

	LOAD_VEGL(eglGetDisplay);
	LOAD_VEGL(eglInitialize);
	LOAD_VEGL(eglTerminate);
	LOAD_VEGL(eglChooseConfig);
	LOAD_VEGL(eglCreateWindowSurface);
	LOAD_VEGL(eglDestroySurface);
	LOAD_VEGL(eglCreateContext);
	LOAD_VEGL(eglDestroyContext);
	LOAD_VEGL(eglMakeCurrent);
	LOAD_VEGL(eglSwapBuffers);
	LOAD_VEGL(eglGetProcAddress);
#undef LOAD_VEGL

	return OK;
}

Error GLManagerVincent_Windows::window_create(DisplayServer::WindowID p_window_id, HWND p_hwnd, int p_width, int p_height) {
	HDC hdc = GetDC(p_hwnd);
	if (!hdc) {
		return ERR_CANT_CREATE;
	}

	EGLDisplay dpy = v_eglGetDisplay(hdc);
	EGLint major = 0, minor = 0;
	if (!v_eglInitialize(dpy, &major, &minor)) {
		ReleaseDC(p_hwnd, hdc);
		return ERR_CANT_CREATE;
	}

	const EGLint attribs_rgba8[] = {
		VINCENT_EGL_RED_SIZE, 8,
		VINCENT_EGL_GREEN_SIZE, 8,
		VINCENT_EGL_BLUE_SIZE, 8,
		VINCENT_EGL_ALPHA_SIZE, 8,
		VINCENT_EGL_DEPTH_SIZE, 16,
		VINCENT_EGL_SURFACE_TYPE, VINCENT_EGL_WINDOW_BIT,
		VINCENT_EGL_NONE
	};

	const EGLint attribs_rgb565[] = {
		VINCENT_EGL_RED_SIZE, 5,
		VINCENT_EGL_GREEN_SIZE, 6,
		VINCENT_EGL_BLUE_SIZE, 5,
		VINCENT_EGL_DEPTH_SIZE, 16,
		VINCENT_EGL_SURFACE_TYPE, VINCENT_EGL_WINDOW_BIT,
		VINCENT_EGL_NONE
	};

	EGLConfig config = nullptr;
	EGLint num_configs = 0;
	if (!v_eglChooseConfig(dpy, attribs_rgba8, &config, 1, &num_configs) || num_configs == 0) {
		if (!v_eglChooseConfig(dpy, attribs_rgb565, &config, 1, &num_configs) || num_configs == 0) {
			v_eglTerminate(dpy);
			ReleaseDC(p_hwnd, hdc);
			return ERR_CANT_CREATE;
		}
	}

	EGLSurface surface = v_eglCreateWindowSurface(dpy, config, p_hwnd, nullptr);
	if (!surface) {
		v_eglTerminate(dpy);
		ReleaseDC(p_hwnd, hdc);
		return ERR_CANT_CREATE;
	}

	if (!_shared_context) {
		_shared_context = v_eglCreateContext(dpy, config, nullptr, nullptr);
		if (!_shared_context) {
			v_eglDestroySurface(dpy, surface);
			v_eglTerminate(dpy);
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

void GLManagerVincent_Windows::window_destroy(DisplayServer::WindowID p_window_id) {
	if (!_windows.has(p_window_id)) {
		return;
	}
	GLWindow &win = _windows[p_window_id];
	if (_current_window == &win) {
		release_current();
	}
	if (win.surface) {
		v_eglDestroySurface(win.display, win.surface);
		win.surface = nullptr;
	}
	if (_windows.size() == 1 && _shared_context) {
		v_eglDestroyContext(win.display, _shared_context);
		_shared_context = nullptr;
	}
	if (win.display) {
		v_eglTerminate(win.display);
	}
	if (win.hdc && win.hwnd) {
		ReleaseDC(win.hwnd, win.hdc);
	}
	_windows.erase(p_window_id);
}

void GLManagerVincent_Windows::window_resize(DisplayServer::WindowID p_window_id, int p_width, int p_height) {
	if (!_windows.has(p_window_id) || p_width <= 0 || p_height <= 0) {
		return;
	}

	GLWindow &win = _windows[p_window_id];
	const bool was_current = (_current_window == &win);

	if (was_current) {
		v_eglMakeCurrent(win.display, nullptr, nullptr, nullptr);
	}

	if (win.surface) {
		v_eglDestroySurface(win.display, win.surface);
		win.surface = nullptr;
	}

	RECT rect = {};
	GetClientRect(win.hwnd, &rect);
	win.width = rect.right - rect.left;
	win.height = rect.bottom - rect.top;

	win.surface = v_eglCreateWindowSurface(win.display, win.config, win.hwnd, nullptr);
	if (was_current) {
		if (win.surface) {
			v_eglMakeCurrent(win.display, win.surface, win.surface, _shared_context);
		} else {
			_current_window = nullptr;
		}
	}
}

void GLManagerVincent_Windows::window_make_current(DisplayServer::WindowID p_window_id) {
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
	v_eglMakeCurrent(win.display, win.surface, win.surface, _shared_context);
	_current_window = &win;
}

void GLManagerVincent_Windows::release_current() {
	if (!_current_window) {
		return;
	}
	v_eglMakeCurrent(_current_window->display, nullptr, nullptr, nullptr);
	_current_window = nullptr;
}

void GLManagerVincent_Windows::swap_buffers() {
	if (!_current_window) {
		return;
	}
	v_eglSwapBuffers(_current_window->display, _current_window->surface);
}

GLManagerVincent_Windows::~GLManagerVincent_Windows() {
	while (!_windows.is_empty()) {
		window_destroy(_windows.front()->key());
	}
}

#endif // WINDOWS_ENABLED && GLES1_ENABLED
