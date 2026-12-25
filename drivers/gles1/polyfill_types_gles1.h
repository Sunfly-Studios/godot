/**************************************************************************/
/*  polyfill_types_gles1.h                                                */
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

#ifndef POLYFILL_TYPES_GLES1_H
#define POLYFILL_TYPES_GLES1_H

// Single place for both Fixed (CL) and Float (CM)
// function pointer type definitions

#include <stdint.h>

// We define our own to not conflict with GLAD or
// mobile headers
#if defined(GL_APIENTRY)
#define GLES1_APIENTRY GL_APIENTRY
#elif defined(APIENTRY)
#define GLES1_APIENTRY APIENTRY
#elif defined(GLAD_API_PTR)
#define GLES1_APIENTRY GLAD_API_PTR
#elif defined(_WIN32)
#define GLES1_APIENTRY __stdcall
#else
#define GLES1_APIENTRY
#endif

#if defined(GL_APIENTRYP)
#define GLES1_APIENTRYP GL_APIENTRYP
#elif defined(APIENTRYP)
#define GLES1_APIENTRYP APIENTRYP
#elif defined(GLAD_API_PTR)
#define GLES1_APIENTRYP GLAD_API_PTR *
#elif defined(_WIN32)
#define GLES1_APIENTRYP __stdcall *
#else
#define GLES1_APIENTRYP *
#endif

namespace GLES1 {

using GLfixed_t = int32_t;

typedef void *(*GLProcAddressFunc)(const char *p_name);
typedef void(GLES1_APIENTRYP PFNGLDEPTHRANGEPROC)(double nearVal, double farVal);
typedef void(GLES1_APIENTRYP PFNGLDEPTHRANGEFPROC)(GLfloat n, GLfloat f);
typedef void(GLES1_APIENTRYP PFNGLDEPTHRANGEXPROC)(GLfixed_t n, GLfixed_t f);
typedef void(GLES1_APIENTRYP PFNGLCLEARDEPTHXPROC)(GLfixed_t depth);
typedef void(GLES1_APIENTRYP PFNGLCLEARCOLORXPROC)(GLfixed_t red, GLfixed_t green, GLfixed_t blue, GLfixed_t alpha);
typedef void(GLES1_APIENTRYP PFNGLCOLOR4XPROC)(GLfixed_t red, GLfixed_t green, GLfixed_t blue, GLfixed_t alpha);
typedef void(GLES1_APIENTRYP PFNGLNORMAL3XPROC)(GLfixed_t nx, GLfixed_t ny, GLfixed_t nz);
typedef void(GLES1_APIENTRYP PFNGLMULTITEXCOORD4FPROC)(GLenum target, GLfloat s, GLfloat t, GLfloat r, GLfloat q);
typedef void(GLES1_APIENTRYP PFNGLMULTITEXCOORD4XPROC)(GLenum texture, GLfixed_t s, GLfixed_t t, GLfixed_t r, GLfixed_t q);
typedef void(GLES1_APIENTRYP PFNGLLOADMATRIXXPROC)(const GLfixed_t *m);
typedef void(GLES1_APIENTRYP PFNGLMULTMATRIXXPROC)(const GLfixed_t *m);
typedef void(GLES1_APIENTRYP PFNGLTRANSLATEXPROC)(GLfixed_t x, GLfixed_t y, GLfixed_t z);
typedef void(GLES1_APIENTRYP PFNGLSCALEXPROC)(GLfixed_t x, GLfixed_t y, GLfixed_t z);
typedef void(GLES1_APIENTRYP PFNGLROTATEXPROC)(GLfixed_t angle, GLfixed_t x, GLfixed_t y, GLfixed_t z);
typedef void(GLES1_APIENTRYP PFNGLALPHAFUNCXPROC)(GLenum func, GLfixed_t ref);
typedef void(GLES1_APIENTRYP PFNGLCLIPPLANEXPROC)(GLenum plane, const GLfixed_t *equation);
typedef void(GLES1_APIENTRYP PFNGLLIGHTXPROC)(GLenum light, GLenum pname, GLfixed_t param);
typedef void(GLES1_APIENTRYP PFNGLLIGHTXVPROC)(GLenum light, GLenum pname, const GLfixed_t *params);
typedef void(GLES1_APIENTRYP PFNGLLIGHTMODELXPROC)(GLenum pname, GLfixed_t param);
typedef void(GLES1_APIENTRYP PFNGLLIGHTMODELXVPROC)(GLenum pname, const GLfixed_t *param);
typedef void(GLES1_APIENTRYP PFNGLMATERIALXPROC)(GLenum face, GLenum pname, GLfixed_t param);
typedef void(GLES1_APIENTRYP PFNGLMATERIALXVPROC)(GLenum face, GLenum pname, const GLfixed_t *param);
typedef void(GLES1_APIENTRYP PFNGLFOGXPROC)(GLenum pname, GLfixed_t param);
typedef void(GLES1_APIENTRYP PFNGLFOGXVPROC)(GLenum pname, const GLfixed_t *param);
typedef void(GLES1_APIENTRYP PFNGLTEXPARAMETERXPROC)(GLenum target, GLenum pname, GLfixed_t param);
typedef void(GLES1_APIENTRYP PFNGLTEXENVXPROC)(GLenum target, GLenum pname, GLfixed_t param);
typedef void(GLES1_APIENTRYP PFNGLTEXENVXVPROC)(GLenum target, GLenum pname, const GLfixed_t *params);
typedef void(GLES1_APIENTRYP PFNGLPOLYGONOFFSETXPROC)(GLfixed_t factor, GLfixed_t units);
typedef void(GLES1_APIENTRYP PFNGLLINEWIDTHXPROC)(GLfixed_t width);
typedef void(GLES1_APIENTRYP PFNGLPOINTSIZEXPROC)(GLfixed_t size);
typedef void(GLES1_APIENTRYP PFNGLGETFIXEDVPROC)(GLenum pname, GLfixed_t *params);
typedef void(GLES1_APIENTRYP PFNGLGETTEXENVXVPROC)(GLenum target, GLenum pname, GLfixed_t *params);
typedef void(GLES1_APIENTRYP PFNGLDRAWBUFFERPROC)(GLenum mode);
typedef void(GLES1_APIENTRYP PFNGLREADBUFFERPROC)(GLenum mode);

} // namespace GLES1

#endif // POLYFILL_TYPES_GLES1_H
