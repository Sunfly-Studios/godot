/**************************************************************************/
/*  mobile_fixed_functions.h                                              */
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

#ifndef MOBILE_FIXED_FUNCTIONS_H
#define MOBILE_FIXED_FUNCTIONS_H

#ifdef GLES1_ENABLED

#include "drivers/gles_common/common_math.h"

#ifdef ANDROID_ENABLED
#include <dlfcn.h>

// TODO (MBCX): To unify this loader once this is done
static void *_gles1_resolve_symbol(const char *p_name) {
	void *ptr = nullptr;
	static void *gles_cm_dll = dlopen("libGLESv1_CM.so", RTLD_LOCAL | RTLD_LAZY);
	if (gles_cm_dll) {
		ptr = dlsym(gles_cm_dll, p_name);
	}
	if (!ptr) {
		static void *gles_cl_dll = dlopen("libGLESv1_CL.so", RTLD_LOCAL | RTLD_LAZY);
		if (gles_cl_dll) {
			ptr = dlsym(gles_cl_dll, p_name);
		}
	}
	if (!ptr) {
		ptr = (void *)eglGetProcAddress(p_name);
	}
	return ptr;
}
#endif // ANDROID_ENABLED

#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
static void GL_APIENTRY mobile_glMultiTexCoord4f(GLenum target, GLfloat s, GLfloat t, GLfloat r, GLfloat q) {
	if (GLES1::Polyfill::multiTexCoord4x) {
		GLES1::Polyfill::multiTexCoord4x(target, _gl_float_to_fixed16(s), _gl_float_to_fixed16(t), _gl_float_to_fixed16(r), _gl_float_to_fixed16(q));
	}
}
#endif

#endif // GLES1_ENABLED

#endif // MOBILE_FIXED_FUNCTIONS_H
