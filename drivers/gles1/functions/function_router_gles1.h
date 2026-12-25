/**************************************************************************/
/*  function_router_gles1.h                                               */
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

#ifndef FUNCTION_ROUTER_GLES1_H
#define FUNCTION_ROUTER_GLES1_H

#ifdef GLES1_ENABLED

#include "core/typedefs.h"

#include <stdint.h>

namespace GLES1 {

using GLenum_t = uint32_t;
using GLint_t = int32_t;
using GLfloat_t = float;
using GLfixed_t = int32_t;

class Router {
public:
	struct DispatchTable {
		void (*clear_depth)(float p_depth) = nullptr;
		void (*clear_color)(float p_r, float p_g, float p_b, float p_a) = nullptr;
		void (*depth_range)(float p_near, float p_far) = nullptr;
		void (*color4)(float p_r, float p_g, float p_b, float p_a) = nullptr;
		void (*normal3)(float p_x, float p_y, float p_z) = nullptr;
		void (*multi_tex_coord4)(GLenum_t p_target, float p_s, float p_t, float p_r, float p_q) = nullptr;
		void (*load_matrix)(const GLfloat_t *p_mat) = nullptr;
		void (*mult_matrix)(const GLfloat_t *p_mat) = nullptr;
		void (*translate)(float p_x, float p_y, float p_z) = nullptr;
		void (*scale)(float p_x, float p_y, float p_z) = nullptr;
		void (*rotate)(float p_angle, float p_x, float p_y, float p_z) = nullptr;
		void (*alpha_func)(GLenum_t p_func, float p_ref) = nullptr;
		void (*clip_plane)(GLenum_t p_plane, const GLfloat_t *p_eqs) = nullptr;
		void (*light)(GLenum_t p_light, GLenum_t p_pname, float p_param) = nullptr;
		void (*lightv)(GLenum_t p_light, GLenum_t p_pname, const GLfloat_t *p_params) = nullptr;
		void (*light_model)(GLenum_t p_pname, float p_param) = nullptr;
		void (*light_modelv)(GLenum_t p_pname, const GLfloat_t *p_params) = nullptr;
		void (*material)(GLenum_t p_face, GLenum_t p_pname, float p_param) = nullptr;
		void (*materialv)(GLenum_t p_face, GLenum_t p_pname, const GLfloat_t *p_params) = nullptr;
		void (*fog)(GLenum_t p_pname, float p_param) = nullptr;
		void (*fogv)(GLenum_t p_pname, const GLfloat_t *p_params) = nullptr;
		void (*tex_parameteri)(GLenum_t p_target, GLenum_t p_pname, GLint_t p_param) = nullptr;
		void (*tex_parameterf)(GLenum_t p_target, GLenum_t p_pname, float p_param) = nullptr;
		void (*tex_envi)(GLenum_t p_target, GLenum_t p_pname, GLint_t p_param) = nullptr;
		void (*tex_envf)(GLenum_t p_target, GLenum_t p_pname, float p_param) = nullptr;
		void (*tex_envfv)(GLenum_t p_target, GLenum_t p_pname, const GLfloat_t *p_params) = nullptr;
		void (*get_tex_envi)(GLenum_t p_target, GLenum_t p_pname, GLint_t *r_param) = nullptr;
		void (*polygon_offset)(float p_factor, float p_units) = nullptr;
		void (*line_width)(float p_width) = nullptr;
		void (*point_size)(float p_size) = nullptr;
	};

private:
	static DispatchTable dispatch;
	static float pos_scale_2d;

public:
	static void initialize();
	_FORCE_INLINE_ static float get_2d_pos_scale() { return pos_scale_2d; }

	// ===========================================
	// Non-templated dispatch table entry points
	// ===========================================

	_FORCE_INLINE_ static void clear_depth(float p_depth) { dispatch.clear_depth(p_depth); }
	_FORCE_INLINE_ static void clear_color(float p_r, float p_g, float p_b, float p_a) { dispatch.clear_color(p_r, p_g, p_b, p_a); }
	_FORCE_INLINE_ static void depth_range(float p_near, float p_far) { dispatch.depth_range(p_near, p_far); }
	_FORCE_INLINE_ static void color4(float p_r, float p_g, float p_b, float p_a) { dispatch.color4(p_r, p_g, p_b, p_a); }
	_FORCE_INLINE_ static void normal3(float p_x, float p_y, float p_z) { dispatch.normal3(p_x, p_y, p_z); }
	_FORCE_INLINE_ static void multi_tex_coord4(GLenum_t p_target, float p_s, float p_t, float p_r, float p_q) { dispatch.multi_tex_coord4(p_target, p_s, p_t, p_r, p_q); }
	_FORCE_INLINE_ static void load_matrix(const GLfloat_t *p_mat) { dispatch.load_matrix(p_mat); }
	_FORCE_INLINE_ static void mult_matrix(const GLfloat_t *p_mat) { dispatch.mult_matrix(p_mat); }
	_FORCE_INLINE_ static void translate(float p_x, float p_y, float p_z) { dispatch.translate(p_x, p_y, p_z); }
	_FORCE_INLINE_ static void scale(float p_x, float p_y, float p_z) { dispatch.scale(p_x, p_y, p_z); }
	_FORCE_INLINE_ static void rotate(float p_angle, float p_x, float p_y, float p_z) { dispatch.rotate(p_angle, p_x, p_y, p_z); }
	_FORCE_INLINE_ static void alpha_func(GLenum_t p_func, float p_ref) { dispatch.alpha_func(p_func, p_ref); }
	_FORCE_INLINE_ static void clip_plane(GLenum_t p_plane, const GLfloat_t *p_eqs) { dispatch.clip_plane(p_plane, p_eqs); }
	_FORCE_INLINE_ static void light(GLenum_t p_light, GLenum_t p_pname, float p_param) { dispatch.light(p_light, p_pname, p_param); }
	_FORCE_INLINE_ static void lightv(GLenum_t p_light, GLenum_t p_pname, const GLfloat_t *p_params) { dispatch.lightv(p_light, p_pname, p_params); }
	_FORCE_INLINE_ static void light_model(GLenum_t p_pname, float p_param) { dispatch.light_model(p_pname, p_param); }
	_FORCE_INLINE_ static void light_modelv(GLenum_t p_pname, const GLfloat_t *p_params) { dispatch.light_modelv(p_pname, p_params); }
	_FORCE_INLINE_ static void material(GLenum_t p_face, GLenum_t p_pname, float p_param) { dispatch.material(p_face, p_pname, p_param); }
	_FORCE_INLINE_ static void materialv(GLenum_t p_face, GLenum_t p_pname, const GLfloat_t *p_params) { dispatch.materialv(p_face, p_pname, p_params); }
	_FORCE_INLINE_ static void fog(GLenum_t p_pname, float p_param) { dispatch.fog(p_pname, p_param); }
	_FORCE_INLINE_ static void fogv(GLenum_t p_pname, const GLfloat_t *p_params) { dispatch.fogv(p_pname, p_params); }
	_FORCE_INLINE_ static void tex_parameteri(GLenum_t p_target, GLenum_t p_pname, GLint_t p_param) { dispatch.tex_parameteri(p_target, p_pname, p_param); }
	_FORCE_INLINE_ static void tex_parameterf(GLenum_t p_target, GLenum_t p_pname, float p_param) { dispatch.tex_parameterf(p_target, p_pname, p_param); }
	_FORCE_INLINE_ static void tex_envi(GLenum_t p_target, GLenum_t p_pname, GLint_t p_param) { dispatch.tex_envi(p_target, p_pname, p_param); }
	_FORCE_INLINE_ static void tex_envf(GLenum_t p_target, GLenum_t p_pname, float p_param) { dispatch.tex_envf(p_target, p_pname, p_param); }
	_FORCE_INLINE_ static void tex_envfv(GLenum_t p_target, GLenum_t p_pname, const GLfloat_t *p_params) { dispatch.tex_envfv(p_target, p_pname, p_params); }
	_FORCE_INLINE_ static void get_tex_envi(GLenum_t p_target, GLenum_t p_pname, GLint_t *r_param) { dispatch.get_tex_envi(p_target, p_pname, r_param); }
	_FORCE_INLINE_ static void polygon_offset(float p_factor, float p_units) { dispatch.polygon_offset(p_factor, p_units); }
	_FORCE_INLINE_ static void line_width(float p_width) { dispatch.line_width(p_width); }
	_FORCE_INLINE_ static void point_size(float p_size) { dispatch.point_size(p_size); }
};

} // namespace GLES1

#endif // GLES1_ENABLED

#endif // FUNCTION_ROUTER_GLES1_H
