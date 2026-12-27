/**************************************************************************/
/*  gl_manager_windows_pixelflinger.h                                     */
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

#ifndef GL_MANAGER_WINDOWS_PIXELFLINGER_H
#define GL_MANAGER_WINDOWS_PIXELFLINGER_H

#if defined(WINDOWS_ENABLED) && defined(GLES1_ENABLED)

#include "core/error/error_list.h"
#include "core/templates/rb_map.h"
#include "servers/display_server.h"

#include <windows.h>

class GLManagerPixelFlinger_Windows {
private:
	struct GLWindow {
		HWND hwnd = nullptr;
		HDC hdc = nullptr;
		void *display = nullptr;
		void *config = nullptr;
		void *surface = nullptr;
		int width = 0;
		int height = 0;
		bool use_vsync = false;
	};

	static HMODULE pixelflinger_dll;
	RBMap<DisplayServer::WindowID, GLWindow> _windows;
	GLWindow *_current_window = nullptr;
	void *_shared_context = nullptr;

public:
	static void *resolve_symbol(const char *p_name);

	Error initialize();
	Error window_create(DisplayServer::WindowID p_window_id, HWND p_hwnd, int p_width, int p_height);
	void window_destroy(DisplayServer::WindowID p_window_id);
	void window_resize(DisplayServer::WindowID p_window_id, int p_width, int p_height);
	void window_make_current(DisplayServer::WindowID p_window_id);
	void release_current();
	void swap_buffers();

	void set_use_vsync(DisplayServer::WindowID p_window_id, bool p_use);
	bool is_using_vsync(DisplayServer::WindowID p_window_id) const;

	GLManagerPixelFlinger_Windows() = default;
	~GLManagerPixelFlinger_Windows();
};

#endif // WINDOWS_ENABLED && GLES1_ENABLED
#endif // GL_MANAGER_WINDOWS_PIXELFLINGER_H
