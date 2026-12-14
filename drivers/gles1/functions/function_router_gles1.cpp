/**************************************************************************/
/*  function_router_gles1.cpp                                             */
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

#include "function_router_gles1.h"

#ifdef GLES1_ENABLED

#include "drivers/gles1/storage/config.h"
#include "drivers/gles_common/common_defines.h"
#include "drivers/gles_common/error_macros.h"
#include "platform_gl.h"
#include "drivers/gles1/polyfill_gles1.h"
#include "drivers/gles_common/common_math.h"

#include <type_traits>

static_assert(std::is_same_v<GLES1::GLenum_t, GLenum>, "GLenum_t must match GLenum");
static_assert(std::is_same_v<GLES1::GLint_t, GLint>, "GLint_t must match GLint");
static_assert(std::is_same_v<GLES1::GLfloat_t, GLfloat>, "GLfloat_t must match GLfloat");

using namespace GLES1;

Router::DispatchTable Router::dispatch = {};

namespace {

template <bool IS_CL>
void clear_depth_t(float p_depth) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::clearDepthx)) {
			Polyfill::clearDepthx(_gl_float_to_fixed16(p_depth));
			GL_CHECK_ERROR("GLES1::Router::clear_depth_t: glClearDepthx");
		}
	} else {
#ifdef GL_API_ENABLED
		if (GLES1_CONFIG->is_desktop_gl) {
			glClearDepth(static_cast<double>(p_depth));
			GL_CHECK_ERROR("GLES1::Router::clear_depth_t: glClearDepth");
			return;
		}
#endif
#ifdef GLES_API_ENABLED
		glClearDepthf(p_depth);
		GL_CHECK_ERROR("GLES1::Router::clear_depth_t: glClearDepthf");
#endif
	}
}

template <bool IS_CL>
void clear_color_t(float p_r, float p_g, float p_b, float p_a) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::clearColorx)) {
			Polyfill::clearColorx(_gl_float_to_fixed16(p_r), _gl_float_to_fixed16(p_g), _gl_float_to_fixed16(p_b), _gl_float_to_fixed16(p_a));
			GL_CHECK_ERROR("GLES1::Router::clear_color_t: glClearColorx");
		}
	} else {
		glClearColor(p_r, p_g, p_b, p_a);
		GL_CHECK_ERROR("GLES1::Router::clear_color_t: glClearColor");
	}
}

template <bool IS_CL>
void depth_range_t(float p_near, float p_far) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::depthRangex)) {
			Polyfill::depthRangex(_gl_float_to_fixed16(p_near), _gl_float_to_fixed16(p_far));
			GL_CHECK_ERROR("GLES1::Router::depth_range_t: glDepthRangex");
		}
	} else {
		if (GLES1_CONFIG->is_desktop_gl && Polyfill::depthRange) {
			Polyfill::depthRange(static_cast<double>(p_near), static_cast<double>(p_far));
			GL_CHECK_ERROR("GLES1::Router::depth_range_t: glDepthRange");
		} else if (Polyfill::depthRangef) {
			Polyfill::depthRangef(p_near, p_far);
			GL_CHECK_ERROR("GLES1::Router::depth_range_t: glDepthRangef");
		}
	}
}

template <bool IS_CL>
void color4_t(float p_r, float p_g, float p_b, float p_a) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::color4x)) {
			Polyfill::color4x(_gl_float_to_fixed16(p_r), _gl_float_to_fixed16(p_g), _gl_float_to_fixed16(p_b), _gl_float_to_fixed16(p_a));
			GL_CHECK_ERROR("GLES1::Router::color4_t: glColor4x");
		}
	} else {
		glColor4f(p_r, p_g, p_b, p_a);
		GL_CHECK_ERROR("GLES1::Router::color4_t: glColor4f");
	}
}

template <bool IS_CL>
void normal3_t(float p_x, float p_y, float p_z) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::normal3x)) {
			Polyfill::normal3x(_gl_float_to_fixed16(p_x), _gl_float_to_fixed16(p_y), _gl_float_to_fixed16(p_z));
			GL_CHECK_ERROR("GLES1::Router::normal3_t: glNormal3x");
		}
	} else {
		glNormal3f(p_x, p_y, p_z);
		GL_CHECK_ERROR("GLES1::Router::normal3_t: glNormal3f");
	}
}

template <bool IS_CL>
void multi_tex_coord4_t(GLenum_t p_target, float p_s, float p_t, float p_r, float p_q) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::multiTexCoord4x)) {
			Polyfill::multiTexCoord4x(p_target, _gl_float_to_fixed16(p_s), _gl_float_to_fixed16(p_t), _gl_float_to_fixed16(p_r), _gl_float_to_fixed16(p_q));
			GL_CHECK_ERROR("GLES1::Router::multi_tex_coord4_t: glMultiTexCoord4x");
		}
	} else {
		glMultiTexCoord4f(p_target, p_s, p_t, p_r, p_q);
		GL_CHECK_ERROR("GLES1::Router::multi_tex_coord4_t: glMultiTexCoord4f");
	}
}

template <bool IS_CL>
void load_matrix_t(const GLfloat_t *p_mat) {
	if constexpr (IS_CL) {
		GLfixed_t m[16] = {};
		GLfloat_t max_xy = 0.0f;
		for (int i = 0; i < 4; i++) {
			const GLfloat_t ax = (p_mat[i * 4 + 0] < 0.0f) ? -p_mat[i * 4 + 0] : p_mat[i * 4 + 0];
			const GLfloat_t ay = (p_mat[i * 4 + 1] < 0.0f) ? -p_mat[i * 4 + 1] : p_mat[i * 4 + 1];
			if (ax > max_xy) {
				max_xy = ax;
			}
			if (ay > max_xy) {
				max_xy = ay;
			}
		}

		if (max_xy > 0.0f && max_xy < 128.0f && likely(Polyfill::scalex && Polyfill::multMatrixx)) {
			for (int i = 0; i < 4; i++) {
				m[i * 4 + 0] = _gl_float_to_fixed16(p_mat[i * 4 + 0] * 256.0f);
				m[i * 4 + 1] = _gl_float_to_fixed16(p_mat[i * 4 + 1] * 256.0f);
				m[i * 4 + 2] = _gl_float_to_fixed16(p_mat[i * 4 + 2]);
				m[i * 4 + 3] = _gl_float_to_fixed16(p_mat[i * 4 + 3]);
			}
			glLoadIdentity();
			GL_CHECK_ERROR("GLES1::Router::load_matrix_t: glLoadIdentity");
			// 256 in 16.16 fixed-point is exactly 1.0 / 256.0.
			Polyfill::scalex(256, 256, 65536);
			GL_CHECK_ERROR("GLES1::Router::load_matrix_t: glScalex");
			Polyfill::multMatrixx(m);
			GL_CHECK_ERROR("GLES1::Router::load_matrix_t: glMultMatrixx");
		} else if (likely(Polyfill::loadMatrixx)) {
			for (int i = 0; i < 16; i++) {
				m[i] = _gl_float_to_fixed16(p_mat[i]);
			}
			Polyfill::loadMatrixx(m);
			GL_CHECK_ERROR("GLES1::Router::load_matrix_t: glLoadMatrixx");
		}
	} else {
		glLoadMatrixf(p_mat);
		GL_CHECK_ERROR("GLES1::Router::load_matrix_t: glLoadMatrixf");
	}
}

template <bool IS_CL>
void mult_matrix_t(const GLfloat_t *p_mat) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::multMatrixx)) {
			GLfixed_t m[16];
			for (int i = 0; i < 16; i++) {
				m[i] = _gl_float_to_fixed16(p_mat[i]);
			}
			Polyfill::multMatrixx(m);
			GL_CHECK_ERROR("GLES1::Router::mult_matrix_t: glMultMatrixx");
		}
	} else {
		glMultMatrixf(p_mat);
		GL_CHECK_ERROR("GLES1::Router::mult_matrix_t: glMultMatrixf");
	}
}

template <bool IS_CL>
void translate_t(float p_x, float p_y, float p_z) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::translatex)) {
			Polyfill::translatex(_gl_float_to_fixed16(p_x), _gl_float_to_fixed16(p_y), _gl_float_to_fixed16(p_z));
			GL_CHECK_ERROR("GLES1::Router::translate_t: glTranslatex");
		}
	} else {
		glTranslatef(p_x, p_y, p_z);
		GL_CHECK_ERROR("GLES1::Router::translate_t: glTranslatef");
	}
}

template <bool IS_CL>
void scale_t(float p_x, float p_y, float p_z) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::scalex)) {
			Polyfill::scalex(_gl_float_to_fixed16(p_x), _gl_float_to_fixed16(p_y), _gl_float_to_fixed16(p_z));
			GL_CHECK_ERROR("GLES1::Router::scale_t: glScalex");
		}
	} else {
		glScalef(p_x, p_y, p_z);
		GL_CHECK_ERROR("GLES1::Router::scale_t: glScalef");
	}
}

template <bool IS_CL>
void rotate_t(float p_angle, float p_x, float p_y, float p_z) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::rotatex)) {
			Polyfill::rotatex(_gl_float_to_fixed16(p_angle), _gl_float_to_fixed16(p_x), _gl_float_to_fixed16(p_y), _gl_float_to_fixed16(p_z));
			GL_CHECK_ERROR("GLES1::Router::rotate_t: glRotatex");
		}
	} else {
		glRotatef(p_angle, p_x, p_y, p_z);
		GL_CHECK_ERROR("GLES1::Router::rotate_t: glRotatef");
	}
}

template <bool IS_CL>
void alpha_func_t(GLenum_t p_func, float p_ref) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::alphaFuncx)) {
			Polyfill::alphaFuncx(p_func, _gl_float_to_fixed16(p_ref));
			GL_CHECK_ERROR("GLES1::Router::alpha_func_t: glAlphaFuncx");
		}
	} else {
		glAlphaFunc(p_func, p_ref);
		GL_CHECK_ERROR("GLES1::Router::alpha_func_t: glAlphaFunc");
	}
}

template <bool IS_CL>
void clip_plane_t(GLenum_t p_plane, const GLfloat_t *p_eqs) {
	if (!GLES1_CONFIG->support_clip_planes) {
		return;
	}
	if constexpr (IS_CL) {
		if (likely(Polyfill::clipPlanex)) {
			GLfixed_t eq[4] = {
				_gl_float_to_fixed16(p_eqs[0]),
				_gl_float_to_fixed16(p_eqs[1]),
				_gl_float_to_fixed16(p_eqs[2]),
				_gl_float_to_fixed16(p_eqs[3])
			};
			Polyfill::clipPlanex(p_plane, eq);
			GL_CHECK_ERROR("GLES1::Router::clip_plane_t: glClipPlanex");
		}
	} else {
#ifdef GL_API_ENABLED
		if (GLES1_CONFIG->is_desktop_gl) {
			const GLdouble eq[4] = {
				static_cast<GLdouble>(p_eqs[0]),
				static_cast<GLdouble>(p_eqs[1]),
				static_cast<GLdouble>(p_eqs[2]),
				static_cast<GLdouble>(p_eqs[3])
			};
			glClipPlane(p_plane, eq);
			GL_CHECK_ERROR("GLES1::Router::clip_plane_t: glClipPlane");
			return;
		}
#endif
#ifdef GLES_API_ENABLED
		glClipPlanef(p_plane, p_eqs);
		GL_CHECK_ERROR("GLES1::Router::clip_plane_t: glClipPlanef");
#endif
	}
}

template <bool IS_CL>
void light_t(GLenum_t p_light, GLenum_t p_pname, float p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::lightx)) {
			Polyfill::lightx(p_light, p_pname, _gl_float_to_fixed16(p_param));
			GL_CHECK_ERROR("GLES1::Router::light_t: glLightx");
		}
	} else {
		glLightf(p_light, p_pname, p_param);
		GL_CHECK_ERROR("GLES1::Router::light_t: glLightf");
	}
}

template <bool IS_CL>
void lightv_t(GLenum_t p_light, GLenum_t p_pname, const GLfloat_t *p_params) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::lightxv)) {
			const int count = (p_pname == GL_SPOT_DIRECTION) ? 3 : 4;
			GLfixed_t v[4] = { 0, 0, 0, 0 };
			for (int i = 0; i < count; i++) {
				v[i] = _gl_float_to_fixed16(p_params[i]);
			}
			Polyfill::lightxv(p_light, p_pname, v);
			GL_CHECK_ERROR("GLES1::Router::lightv_t: glLightxv");
		}
	} else {
		glLightfv(p_light, p_pname, p_params);
		GL_CHECK_ERROR("GLES1::Router::lightv_t: glLightfv");
	}
}

template <bool IS_CL>
void light_model_t(GLenum_t p_pname, float p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::lightModelx)) {
			Polyfill::lightModelx(p_pname, _gl_float_to_fixed16(p_param));
			GL_CHECK_ERROR("GLES1::Router::light_model_t: glLightModelx");
		}
	} else {
		glLightModelf(p_pname, p_param);
		GL_CHECK_ERROR("GLES1::Router::light_model_t: glLightModelf");
	}
}

template <bool IS_CL>
void light_modelv_t(GLenum_t p_pname, const GLfloat_t *p_params) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::lightModelxv)) {
			const int count = (p_pname == GL_LIGHT_MODEL_TWO_SIDE) ? 1 : 4;
			GLfixed_t v[4] = { 0, 0, 0, 0 };
			for (int i = 0; i < count; i++) {
				v[i] = _gl_float_to_fixed16(p_params[i]);
			}
			Polyfill::lightModelxv(p_pname, v);
			GL_CHECK_ERROR("GLES1::Router::light_modelv_t: glLightModelxv");
		}
	} else {
		glLightModelfv(p_pname, p_params);
		GL_CHECK_ERROR("GLES1::Router::light_modelv_t: glLightModelfv");
	}
}

template <bool IS_CL>
void material_t(GLenum_t p_face, GLenum_t p_pname, float p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::materialx)) {
			Polyfill::materialx(p_face, p_pname, _gl_float_to_fixed16(p_param));
			GL_CHECK_ERROR("GLES1::Router::material_t: glMaterialx");
		}
	} else {
		glMaterialf(p_face, p_pname, p_param);
		GL_CHECK_ERROR("GLES1::Router::material_t: glMaterialf");
	}
}

template <bool IS_CL>
void materialv_t(GLenum_t p_face, GLenum_t p_pname, const GLfloat_t *p_params) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::materialxv)) {
			GLfixed_t v[4] = {
				_gl_float_to_fixed16(p_params[0]),
				_gl_float_to_fixed16(p_params[1]),
				_gl_float_to_fixed16(p_params[2]),
				_gl_float_to_fixed16(p_params[3])
			};
			Polyfill::materialxv(p_face, p_pname, v);
			GL_CHECK_ERROR("GLES1::Router::materialv_t: glMaterialxv");
		}
	} else {
		glMaterialfv(p_face, p_pname, p_params);
		GL_CHECK_ERROR("GLES1::Router::materialv_t: glMaterialfv");
	}
}

template <bool IS_CL>
void fog_t(GLenum_t p_pname, float p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::fogx)) {
			const GLfixed_t val = (p_pname == GL_FOG_MODE) ? static_cast<GLfixed_t>(p_param) : _gl_float_to_fixed16(p_param);
			Polyfill::fogx(p_pname, val);
			GL_CHECK_ERROR("GLES1::Router::fog_t: glFogx");
		}
	} else {
		glFogf(p_pname, p_param);
		GL_CHECK_ERROR("GLES1::Router::fog_t: glFogf");
	}
}

template <bool IS_CL>
void fogv_t(GLenum_t p_pname, const GLfloat_t *p_params) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::fogxv)) {
			const GLfixed_t v[4] = {
				_gl_float_to_fixed16(p_params[0]),
				_gl_float_to_fixed16(p_params[1]),
				_gl_float_to_fixed16(p_params[2]),
				_gl_float_to_fixed16(p_params[3])
			};
			Polyfill::fogxv(p_pname, v);
			GL_CHECK_ERROR("GLES1::Router::fogv_t: glFogxv");
		}
	} else {
		glFogfv(p_pname, p_params);
		GL_CHECK_ERROR("GLES1::Router::fogv_t: glFogfv");
	}
}

template <bool IS_CL>
void tex_parameteri_t(GLenum_t p_target, GLenum_t p_pname, GLint_t p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::texParameterx)) {
			Polyfill::texParameterx(p_target, p_pname, static_cast<GLfixed_t>(p_param));
			GL_CHECK_ERROR("GLES1::Router::tex_parameteri_t: glTexParameterx");
		}
	} else {
		if (GLES1_CONFIG->support_tex_param_int) {
			glTexParameteri(p_target, p_pname, p_param);
			GL_CHECK_ERROR("GLES1::Router::tex_parameteri_t: glTexParameteri");
		} else {
			glTexParameterf(p_target, p_pname, static_cast<GLfloat>(p_param));
			GL_CHECK_ERROR("GLES1::Router::tex_parameteri_t: glTexParameterf");
		}
	}
}

template <bool IS_CL>
void tex_parameterf_t(GLenum_t p_target, GLenum_t p_pname, float p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::texParameterx)) {
			Polyfill::texParameterx(p_target, p_pname, _gl_float_to_fixed16(p_param));
			GL_CHECK_ERROR("GLES1::Router::tex_parameterf_t: glTexParameterx");
		}
	} else {
		glTexParameterf(p_target, p_pname, p_param);
		GL_CHECK_ERROR("GLES1::Router::tex_parameterf_t: glTexParameterf");
	}
}

template <bool IS_CL>
void tex_envi_t(GLenum_t p_target, GLenum_t p_pname, GLint_t p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::texEnvx)) {
			Polyfill::texEnvx(p_target, p_pname, static_cast<GLfixed_t>(p_param));
			GL_CHECK_ERROR("GLES1::Router::tex_envi_t: glTexEnvx");
		}
	} else {
		if (GLES1_CONFIG->support_tex_param_int) {
			glTexEnvi(p_target, p_pname, p_param);
			GL_CHECK_ERROR("GLES1::Router::tex_envi_t: glTexEnvi");
		} else {
			glTexEnvf(p_target, p_pname, static_cast<GLfloat>(p_param));
			GL_CHECK_ERROR("GLES1::Router::tex_envi_t: glTexEnvf");
		}
	}
}

template <bool IS_CL>
void tex_envf_t(GLenum_t p_target, GLenum_t p_pname, float p_param) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::texEnvx)) {
			Polyfill::texEnvx(p_target, p_pname, _gl_float_to_fixed16(p_param));
			GL_CHECK_ERROR("GLES1::Router::tex_envf_t: glTexEnvx");
		}
	} else {
		glTexEnvf(p_target, p_pname, p_param);
		GL_CHECK_ERROR("GLES1::Router::tex_envf_t: glTexEnvf");
	}
}

template <bool IS_CL>
void tex_envfv_t(GLenum_t p_target, GLenum_t p_pname, const GLfloat_t *p_params) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::texEnvxv)) {
			const GLfixed_t v[4] = {
				_gl_float_to_fixed16(p_params[0]),
				_gl_float_to_fixed16(p_params[1]),
				_gl_float_to_fixed16(p_params[2]),
				_gl_float_to_fixed16(p_params[3])
			};
			Polyfill::texEnvxv(p_target, p_pname, v);
			GL_CHECK_ERROR("GLES1::Router::tex_envfv_t: glTexEnvxv");
		}
	} else {
		glTexEnvfv(p_target, p_pname, p_params);
		GL_CHECK_ERROR("GLES1::Router::tex_envfv_t: glTexEnvfv");
	}
}

template <bool IS_CL>
void get_tex_envi_t(GLenum_t p_target, GLenum_t p_pname, GLint_t *r_param) {
	if (!r_param || !GLES1_CONFIG->support_state_queries) {
		return;
	}
	if constexpr (IS_CL) {
		if (likely(Polyfill::getTexEnvxv)) {
			GLfixed_t val = 0;
			Polyfill::getTexEnvxv(p_target, p_pname, &val);
			*r_param = static_cast<GLint_t>(val);
			GL_CHECK_ERROR("GLES1::Router::get_tex_envi_t: glGetTexEnvxv");
		}
	} else {
		if (GLES1_CONFIG->support_tex_param_int) {
			glGetTexEnviv(p_target, p_pname, r_param);
			GL_CHECK_ERROR("GLES1::Router::get_tex_envi_t: glGetTexEnviv");
		} else {
			GLfloat val = 0.0f;
			glGetTexEnvfv(p_target, p_pname, &val);
			*r_param = static_cast<GLint_t>(val);
			GL_CHECK_ERROR("GLES1::Router::get_tex_envi_t: glGetTexEnvfv");
		}
	}
}

template <bool IS_CL>
void polygon_offset_t(float p_factor, float p_units) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::polygonOffsetx)) {
			Polyfill::polygonOffsetx(_gl_float_to_fixed16(p_factor), _gl_float_to_fixed16(p_units));
			GL_CHECK_ERROR("GLES1::Router::polygon_offset_t: glPolygonOffsetx");
		}
	} else {
		glPolygonOffset(p_factor, p_units);
		GL_CHECK_ERROR("GLES1::Router::polygon_offset_t: glPolygonOffset");
	}
}

template <bool IS_CL>
void line_width_t(float p_width) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::lineWidthx)) {
			Polyfill::lineWidthx(_gl_float_to_fixed16(p_width));
			GL_CHECK_ERROR("GLES1::Router::line_width_t: glLineWidthx");
		}
	} else {
		glLineWidth(p_width);
		GL_CHECK_ERROR("GLES1::Router::line_width_t: glLineWidth");
	}
}

template <bool IS_CL>
void point_size_t(float p_size) {
	if constexpr (IS_CL) {
		if (likely(Polyfill::pointSizex)) {
			Polyfill::pointSizex(_gl_float_to_fixed16(p_size));
			GL_CHECK_ERROR("GLES1::Router::point_size_t: glPointSizex");
		}
	} else {
		glPointSize(p_size);
		GL_CHECK_ERROR("GLES1::Router::point_size_t: glPointSize");
	}
}

template <bool IS_CL>
void bind_router_dispatch_table(Router::DispatchTable &r_table) {
	r_table.clear_depth = &clear_depth_t<IS_CL>;
	r_table.clear_color = &clear_color_t<IS_CL>;
	r_table.depth_range = &depth_range_t<IS_CL>;
	r_table.color4 = &color4_t<IS_CL>;
	r_table.normal3 = &normal3_t<IS_CL>;
	r_table.multi_tex_coord4 = &multi_tex_coord4_t<IS_CL>;
	r_table.load_matrix = &load_matrix_t<IS_CL>;
	r_table.mult_matrix = &mult_matrix_t<IS_CL>;
	r_table.translate = &translate_t<IS_CL>;
	r_table.scale = &scale_t<IS_CL>;
	r_table.rotate = &rotate_t<IS_CL>;
	r_table.alpha_func = &alpha_func_t<IS_CL>;
	r_table.clip_plane = &clip_plane_t<IS_CL>;
	r_table.light = &light_t<IS_CL>;
	r_table.lightv = &lightv_t<IS_CL>;
	r_table.light_model = &light_model_t<IS_CL>;
	r_table.light_modelv = &light_modelv_t<IS_CL>;
	r_table.material = &material_t<IS_CL>;
	r_table.materialv = &materialv_t<IS_CL>;
	r_table.fog = &fog_t<IS_CL>;
	r_table.fogv = &fogv_t<IS_CL>;
	r_table.tex_parameteri = &tex_parameteri_t<IS_CL>;
	r_table.tex_parameterf = &tex_parameterf_t<IS_CL>;
	r_table.tex_envi = &tex_envi_t<IS_CL>;
	r_table.tex_envf = &tex_envf_t<IS_CL>;
	r_table.tex_envfv = &tex_envfv_t<IS_CL>;
	r_table.get_tex_envi = &get_tex_envi_t<IS_CL>;
	r_table.polygon_offset = &polygon_offset_t<IS_CL>;
	r_table.line_width = &line_width_t<IS_CL>;
	r_table.point_size = &point_size_t<IS_CL>;
}

} // namespace

void Router::initialize() {
	if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
		bind_router_dispatch_table<true>(dispatch);
	} else {
		bind_router_dispatch_table<false>(dispatch);
	}
}

#endif // GLES1_ENABLED
