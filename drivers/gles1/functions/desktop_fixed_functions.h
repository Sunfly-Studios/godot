/**************************************************************************/
/*  desktop_fixed_functions.h                                             */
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

#ifndef DESKTOP_FIXED_FUNCTIONS_H
#define DESKTOP_FIXED_FUNCTIONS_H

#ifdef GLES1_ENABLED

#include "drivers/gles1/polyfill_types_gles1.h"
#include "drivers/gles_common/common_math.h"

static void GLES1_APIENTRY desktop_glClearDepthx(GLES1::GLfixed_t depth) {
	glClearDepth(static_cast<GLdouble>(_gl_fixed16_to_float(depth)));
}

static void GLES1_APIENTRY desktop_glClearColorx(GLES1::GLfixed_t r, GLES1::GLfixed_t g, GLES1::GLfixed_t b, GLES1::GLfixed_t a) {
	glClearColor(_gl_fixed16_to_float(r), _gl_fixed16_to_float(g), _gl_fixed16_to_float(b), _gl_fixed16_to_float(a));
}

static void GLES1_APIENTRY desktop_glDepthRangex(GLES1::GLfixed_t n, GLES1::GLfixed_t f) {
	glDepthRange(static_cast<GLdouble>(_gl_fixed16_to_float(n)), static_cast<GLdouble>(_gl_fixed16_to_float(f)));
}

static void GLES1_APIENTRY desktop_glColor4x(GLES1::GLfixed_t r, GLES1::GLfixed_t g, GLES1::GLfixed_t b, GLES1::GLfixed_t a) {
	glColor4f(_gl_fixed16_to_float(r), _gl_fixed16_to_float(g), _gl_fixed16_to_float(b), _gl_fixed16_to_float(a));
}

static void GLES1_APIENTRY desktop_glNormal3x(GLES1::GLfixed_t nx, GLES1::GLfixed_t ny, GLES1::GLfixed_t nz) {
	glNormal3f(_gl_fixed16_to_float(nx), _gl_fixed16_to_float(ny), _gl_fixed16_to_float(nz));
}

static void GLES1_APIENTRY desktop_glMultiTexCoord4x(GLenum texture, GLES1::GLfixed_t s, GLES1::GLfixed_t t, GLES1::GLfixed_t r, GLES1::GLfixed_t q) {
	if (GLES1::Polyfill::multiTexCoord4f) {
		GLES1::Polyfill::multiTexCoord4f(texture, _gl_fixed16_to_float(s), _gl_fixed16_to_float(t), _gl_fixed16_to_float(r), _gl_fixed16_to_float(q));
	}
}

static void GLES1_APIENTRY desktop_glLoadMatrixx(const GLES1::GLfixed_t *m) {
	GLfloat mf[16];
	for (int i = 0; i < 16; i++) {
		mf[i] = _gl_fixed16_to_float(m[i]);
	}
	glLoadMatrixf(mf);
}

static void GLES1_APIENTRY desktop_glMultMatrixx(const GLES1::GLfixed_t *m) {
	GLfloat mf[16];
	for (int i = 0; i < 16; i++) {
		mf[i] = _gl_fixed16_to_float(m[i]);
	}
	glMultMatrixf(mf);
}

static void GLES1_APIENTRY desktop_glTranslatex(GLES1::GLfixed_t x, GLES1::GLfixed_t y, GLES1::GLfixed_t z) {
	glTranslatef(_gl_fixed16_to_float(x), _gl_fixed16_to_float(y), _gl_fixed16_to_float(z));
}

static void GLES1_APIENTRY desktop_glScalex(GLES1::GLfixed_t x, GLES1::GLfixed_t y, GLES1::GLfixed_t z) {
	glScalef(_gl_fixed16_to_float(x), _gl_fixed16_to_float(y), _gl_fixed16_to_float(z));
}

static void GLES1_APIENTRY desktop_glRotatex(GLES1::GLfixed_t angle, GLES1::GLfixed_t x, GLES1::GLfixed_t y, GLES1::GLfixed_t z) {
	glRotatef(_gl_fixed16_to_float(angle), _gl_fixed16_to_float(x), _gl_fixed16_to_float(y), _gl_fixed16_to_float(z));
}

static void GLES1_APIENTRY desktop_glAlphaFuncx(GLenum func, GLES1::GLfixed_t ref) {
	glAlphaFunc(func, _gl_fixed16_to_float(ref));
}

static void GLES1_APIENTRY desktop_glClipPlanex(GLenum plane, const GLES1::GLfixed_t *equation) {
	GLdouble eq[4] = {
		static_cast<GLdouble>(_gl_fixed16_to_float(equation[0])),
		static_cast<GLdouble>(_gl_fixed16_to_float(equation[1])),
		static_cast<GLdouble>(_gl_fixed16_to_float(equation[2])),
		static_cast<GLdouble>(_gl_fixed16_to_float(equation[3]))
	};
	glClipPlane(plane, eq);
}

static void GLES1_APIENTRY desktop_glLightx(GLenum light, GLenum pname, GLES1::GLfixed_t param) {
	glLightf(light, pname, _gl_fixed16_to_float(param));
}

static void GLES1_APIENTRY desktop_glLightxv(GLenum light, GLenum pname, const GLES1::GLfixed_t *params) {
	GLfloat v[4] = {
		_gl_fixed16_to_float(params[0]),
		_gl_fixed16_to_float(params[1]),
		_gl_fixed16_to_float(params[2]),
		(pname == GL_SPOT_DIRECTION) ? 0.0f : _gl_fixed16_to_float(params[3])
	};
	glLightfv(light, pname, v);
}

static void GLES1_APIENTRY desktop_glLightModelx(GLenum pname, GLES1::GLfixed_t param) {
	glLightModelf(pname, _gl_fixed16_to_float(param));
}

static void GLES1_APIENTRY desktop_glLightModelxv(GLenum pname, const GLES1::GLfixed_t *params) {
	if (pname == GL_LIGHT_MODEL_TWO_SIDE) {
		GLfloat v = _gl_fixed16_to_float(params[0]);
		glLightModelfv(pname, &v);
	} else {
		GLfloat v[4] = {
			_gl_fixed16_to_float(params[0]),
			_gl_fixed16_to_float(params[1]),
			_gl_fixed16_to_float(params[2]),
			_gl_fixed16_to_float(params[3])
		};
		glLightModelfv(pname, v);
	}
}

static void GLES1_APIENTRY desktop_glMaterialx(GLenum face, GLenum pname, GLES1::GLfixed_t param) {
	glMaterialf(face, pname, _gl_fixed16_to_float(param));
}

static void GLES1_APIENTRY desktop_glMaterialxv(GLenum face, GLenum pname, const GLES1::GLfixed_t *params) {
	GLfloat v[4] = {
		_gl_fixed16_to_float(params[0]),
		_gl_fixed16_to_float(params[1]),
		_gl_fixed16_to_float(params[2]),
		_gl_fixed16_to_float(params[3])
	};
	glMaterialfv(face, pname, v);
}

static void GLES1_APIENTRY desktop_glFogx(GLenum pname, GLES1::GLfixed_t param) {
	if (pname == GL_FOG_MODE) {
		glFogi(pname, static_cast<GLint>(param));
	} else {
		glFogf(pname, _gl_fixed16_to_float(param));
	}
}

static void GLES1_APIENTRY desktop_glFogxv(GLenum pname, const GLES1::GLfixed_t *params) {
	GLfloat v[4] = {
		_gl_fixed16_to_float(params[0]),
		_gl_fixed16_to_float(params[1]),
		_gl_fixed16_to_float(params[2]),
		_gl_fixed16_to_float(params[3])
	};
	glFogfv(pname, v);
}

static void GLES1_APIENTRY desktop_glTexParameterx(GLenum target, GLenum pname, GLES1::GLfixed_t param) {
	switch (pname) {
		case GL_TEXTURE_MIN_FILTER:
		case GL_TEXTURE_MAG_FILTER:
		case GL_TEXTURE_WRAP_S:
		case GL_TEXTURE_WRAP_T:
		case GL_TEXTURE_COMPARE_MODE:
		case GL_TEXTURE_COMPARE_FUNC:
			glTexParameteri(target, pname, static_cast<GLint>(param));
			break;
		default:
			glTexParameterf(target, pname, _gl_fixed16_to_float(param));
			break;
	}
}

static void GLES1_APIENTRY desktop_glTexEnvx(GLenum target, GLenum pname, GLES1::GLfixed_t param) {
	switch (pname) {
		case GL_RGB_SCALE:
		case GL_ALPHA_SCALE:
			glTexEnvf(target, pname, _gl_fixed16_to_float(param));
			break;
		default:
			glTexEnvi(target, pname, static_cast<GLint>(param));
			break;
	}
}

static void GLES1_APIENTRY desktop_glTexEnvxv(GLenum target, GLenum pname, const GLES1::GLfixed_t *params) {
	GLfloat v[4] = {
		_gl_fixed16_to_float(params[0]),
		_gl_fixed16_to_float(params[1]),
		_gl_fixed16_to_float(params[2]),
		_gl_fixed16_to_float(params[3])
	};
	glTexEnvfv(target, pname, v);
}

static void GLES1_APIENTRY desktop_glPolygonOffsetx(GLES1::GLfixed_t factor, GLES1::GLfixed_t units) {
	glPolygonOffset(_gl_fixed16_to_float(factor), _gl_fixed16_to_float(units));
}

static void GLES1_APIENTRY desktop_glLineWidthx(GLES1::GLfixed_t width) {
	glLineWidth(_gl_fixed16_to_float(width));
}

static void GLES1_APIENTRY desktop_glPointSizex(GLES1::GLfixed_t size) {
	glPointSize(_gl_fixed16_to_float(size));
}

static void GLES1_APIENTRY desktop_glGetFixedv(GLenum pname, GLES1::GLfixed_t *params) {
	GLfloat v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	glGetFloatv(pname, v);
	const int count = (pname == GL_COLOR_CLEAR_VALUE) ? 4 : 1;
	for (int i = 0; i < count; i++) {
		params[i] = _gl_float_to_fixed16(v[i]);
	}
}

static void GLES1_APIENTRY desktop_glGetTexEnvxv(GLenum target, GLenum pname, GLES1::GLfixed_t *params) {
	switch (pname) {
		case GL_RGB_SCALE:
		case GL_ALPHA_SCALE: {
			GLfloat v = 0.0f;
			glGetTexEnvfv(target, pname, &v);
			params[0] = _gl_float_to_fixed16(v);
		} break;
		case GL_TEXTURE_ENV_COLOR: {
			GLfloat v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			glGetTexEnvfv(target, pname, v);
			for (int i = 0; i < 4; i++) {
				params[i] = _gl_float_to_fixed16(v[i]);
			}
		} break;
		default: {
			GLint v = 0;
			glGetTexEnviv(target, pname, &v);
			params[0] = static_cast<GLES1::GLfixed_t>(v);
		} break;
	}
}

#endif // GLES1_ENABLED

#endif // DESKTOP_FIXED_FUNCTIONS_H
