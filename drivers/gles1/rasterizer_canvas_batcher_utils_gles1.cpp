/**************************************************************************/
/*  rasterizer_canvas_batcher_utils_gles1.cpp                             */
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

#include "rasterizer_canvas_gles1.h"
#include "rasterizer_gles1.h"

#ifdef GLES1_ENABLED

#include "core/os/os.h"
#include "servers/rendering/rendering_server_default.h"
#include "servers/rendering/rendering_server_globals.h"
#include "storage/config.h"
#include "storage/mesh_storage.h"
#include "storage/texture_storage.h"
#include "storage/utilities.h"

/* DRAW PRIMITIVES */

void RasterizerCanvasGLES1::_draw_gui_primitive(int p_points, const Vector2 *p_vertices, const Color *p_colors, const Vector2 *p_uvs, const float *p_light_angles) {
	if (p_points <= 0) {
		return;
	}
	ERR_FAIL_NULL(p_vertices);
	ERR_FAIL_NULL(p_uvs);

	const GLenum coord_type = RasterizerGLES1::is_cl() ? GL_FIXED : GL_FLOAT;
	const GLenum color_type = RasterizerGLES1::is_cl() ? GL_UNSIGNED_BYTE : GL_FLOAT;

	const uint32_t vertex_size = p_points * 2 * sizeof(float);
	const uint32_t color_size = p_colors ? (RasterizerGLES1::is_cl() ? (p_points * 4) : (p_points * sizeof(Color))) : 0;
	const uint32_t uv_size = p_uvs ? p_points * 2 * sizeof(float) : 0;
	const uint32_t total_size = vertex_size + color_size + uv_size;

	const void *vtx_src_ptr = p_vertices;
	const void *uv_src_ptr = p_uvs;
	const void *col_src_ptr = p_colors;

	if (RasterizerGLES1::is_cl()) {
		GLES1::GLfixed_t *vtx_x = SAFE_ALLOCA_ARRAY(GLES1::GLfixed_t, p_points * 2);
		_convert_vec2_to_fixed(p_vertices, vtx_x, p_points, CL_2D_POS_SCALE);
		vtx_src_ptr = vtx_x;

		if (p_uvs) {
			GLES1::GLfixed_t *uv_x = SAFE_ALLOCA_ARRAY(GLES1::GLfixed_t, p_points * 2);
			_convert_vec2_to_fixed(p_uvs, uv_x, p_points);
			uv_src_ptr = uv_x;
		}
		if (p_colors) {
			uint8_t *col_u8 = SAFE_ALLOCA_ARRAY(uint8_t, p_points * 4);
			_convert_colors_to_rgba8(p_colors, col_u8, p_points);
			col_src_ptr = col_u8;
		}
	} else {
		// Lower VRAM fragmentation by only growing the buffer.
		// If it fits, we pass the tracked size with
		// nullptr to perform a zero-cost buffer orphan.
#ifdef REAL_T_IS_DOUBLE
		// Vertices
		float *vtx_f = SAFE_ALLOCA_ARRAY(float, p_points * 2);
		for (int i = 0; i < p_points; i++) {
			vtx_f[i * 2 + 0] = static_cast<float>(p_vertices[i].x);
			vtx_f[i * 2 + 1] = static_cast<float>(p_vertices[i].y);
		}
		vtx_src_ptr = vtx_f;

		// UVs
		if (p_uvs) {
			float *uv_f = SAFE_ALLOCA_ARRAY(float, p_points * 2);
			for (int i = 0; i < p_points; i++) {
				uv_f[i * 2 + 0] = static_cast<float>(p_uvs[i].x);
				uv_f[i * 2 + 1] = static_cast<float>(p_uvs[i].y);
			}
			uv_src_ptr = uv_f;
		}
#endif
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	bool use_vbo = (data.polygon_buffer != 0);
	const void *vtx_gl_ptr = vtx_src_ptr;
	const void *col_gl_ptr = col_src_ptr;
	const void *uv_gl_ptr = uv_src_ptr;

	if (use_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, data.polygon_buffer);

		bool upload_ok = true;
		if (total_size > data.polygon_buffer_size) {
			const uint32_t target_poly_size = next_power_of_2(total_size);
			if (utils->buffer_resize_data(GL_ARRAY_BUFFER, data.polygon_buffer, target_poly_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT, true)) {
				data.polygon_buffer_size = target_poly_size;
			} else {
				upload_ok = false;
			}
		}

		uint32_t offset = 0;
		if (upload_ok) {
			upload_ok = _buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, vertex_size, vtx_src_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false);
			vtx_gl_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(offset));
			offset += vertex_size;
		}

		if (upload_ok && p_colors) {
			upload_ok = _buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, color_size, col_src_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true);
			col_gl_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(offset));
			offset += color_size;
		}

		if (upload_ok && p_uvs) {
			upload_ok = _buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, uv_size, uv_src_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true);
			uv_gl_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(offset));
		}

		if (unlikely(!upload_ok)) {
			use_vbo = false;
		}
	}

	if (!use_vbo) { // non-VBO
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		vtx_gl_ptr = vtx_src_ptr;
		col_gl_ptr = col_src_ptr;
		uv_gl_ptr = uv_src_ptr;
	}

	glEnableClientState(GL_VERTEX_ARRAY);
	glVertexPointer(2, coord_type, 0, vtx_gl_ptr);

	const GLint max_units = GLES1_CONFIG->max_texture_units;
	if (state.using_light) {
		const void *dir_ptr = p_uvs ? uv_gl_ptr : vtx_gl_ptr;
		if (state.normal_used && max_units >= 4) {
			if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 3);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);
			} else {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, vtx_gl_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 3);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, vtx_gl_ptr);
			}
		} else {
			if (max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
			if (max_units >= 4) {
				glClientActiveTexture(GL_TEXTURE0 + 3);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}

			if (max_units >= 2) {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, vtx_gl_ptr);
			}
			if (state.using_shadow && max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, vtx_gl_ptr);
			}
		}
		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	} else if (state.using_canvas_group && max_units >= 2) {
		glClientActiveTexture(GL_TEXTURE0 + 1);
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(2, coord_type, 0, vtx_gl_ptr);
		for (int i = 2; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glClientActiveTexture(GL_TEXTURE0);
	} else {
		for (int i = 1; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	}

	if (p_colors) {
		glEnableClientState(GL_COLOR_ARRAY);
		glColorPointer(4, color_type, 0, col_gl_ptr);
	} else {
		glDisableClientState(GL_COLOR_ARRAY);
		Color c = state.uniforms.final_modulate;
		GLES1::Router::color4(c.r, c.g, c.b, c.a);
	}

	if (p_uvs) {
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(2, coord_type, 0, uv_gl_ptr);
		glEnable(GL_TEXTURE_2D);
	} else {
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		glDisable(GL_TEXTURE_2D);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_draw_gui_primitive: pointers bound");

	// For Gizmos, we often draw Lines, Triangles, or Points depending on p_points
	GLenum draw_mode = GL_INVALID_ENUM;
	
	if (p_points == 1) {
		draw_mode = GL_POINTS;
	} else if (p_points == 2) {
		draw_mode = GL_LINES;
	} else if (p_points == 3) {
		draw_mode = GL_TRIANGLES;
	} else {
		draw_mode = GL_TRIANGLE_FAN;
	}

	glDrawArrays(draw_mode, 0, p_points);
	record_render_info(draw_mode, p_points);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_draw_gui_primitive: glDrawArrays");

	glDisableClientState(GL_VERTEX_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisable(GL_TEXTURE_2D);
	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_draw_gui_primitive: glBindBuffer");
	}
}

void RasterizerCanvasGLES1::_legacy_draw_primitive(Item::CommandPrimitive *p_pr, GLES1::CanvasMaterialData *p_material) {
	_set_texture_rect_mode(false);

	bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

	ERR_FAIL_COND(p_pr->point_count < 1);

	_bind_canvas_texture(p_pr->texture, state.default_filter, state.default_repeat);

	_set_canvas_uniforms();

	if (rebind && p_material) {
		p_material->bind_uniforms();
	}
	_setup_canvas_group_combiners();

	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);

	if (p_pr->texture.is_valid() || state.using_canvas_group) {
		glEnable(GL_TEXTURE_2D);
	} else {
		glDisable(GL_TEXTURE_2D);
	}

	// Bake the colors before sending them down the pipeline
	Color *baked_colors = SAFE_ALLOCA_ARRAY(Color, p_pr->point_count);
	if (likely(baked_colors)) {
		for (uint32_t i = 0; i < p_pr->point_count; i++) {
			baked_colors[i] = p_pr->colors[i] * state.uniforms.final_modulate;
		}
		_draw_gui_primitive(p_pr->point_count, p_pr->points, baked_colors, p_pr->uvs);
	} else {
		_draw_gui_primitive(p_pr->point_count, p_pr->points, p_pr->colors, p_pr->uvs);
	}

	_cleanup_canvas_group_combiners();
	glDisable(GL_TEXTURE_2D);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_legacy_draw_primitive: cleanup");
}

void RasterizerCanvasGLES1::_legacy_draw_line(Item::CommandPrimitive *p_pr, GLES1::CanvasMaterialData *p_material) {
	// Godot 4 uses TYPE_PRIMITIVE with 2 points to draw lines
	_legacy_draw_primitive(p_pr, p_material);
}

void RasterizerCanvasGLES1::_legacy_draw_polygon(Item::CommandPolygon *p_poly, GLES1::CanvasMaterialData *p_material) {
	if (!polygon_cache.has(p_poly->polygon.polygon_id)) {
		return;
	}

	const PolyData &pd = polygon_cache[p_poly->polygon.polygon_id];
	if (pd.points.is_empty()) {
		return;
	}

	_set_texture_rect_mode(false);

	bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

	// Bind texture and get pixel size
	_bind_canvas_texture(p_poly->texture, state.default_filter, state.default_repeat);

	_set_canvas_uniforms();

	if (rebind && p_material) {
		p_material->bind_uniforms();
	}
	_setup_canvas_group_combiners();

	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);
	glEnable(GL_TEXTURE_2D);

	const GLenum coord_type = RasterizerGLES1::is_cl() ? GL_FIXED : GL_FLOAT;
	const GLenum color_type = RasterizerGLES1::is_cl() ? GL_UNSIGNED_BYTE : GL_FLOAT;

	const uint32_t points_count = pd.points.size();
	const uint32_t points_size = points_count * 2 * sizeof(float);
	const uint32_t uvs_size = pd.uvs.size() * 2 * sizeof(float);

	// Only allocate VBO space for colors if there is actually one color per vertex
	const bool use_vertex_colors = pd.colors.size() > 1;
	const uint32_t colors_size = use_vertex_colors ? (RasterizerGLES1::is_cl() ? (points_count * 4) : (points_count * sizeof(Color))) : 0;
	const uint32_t bones_size = pd.bones.size() * sizeof(float);
	const uint32_t weights_size = pd.weights.size() * sizeof(float);

	LocalVector<GLES1::GLfixed_t> pts_x;
	LocalVector<GLES1::GLfixed_t> uv_x;
	LocalVector<Color> precalced_colors_vec;
	LocalVector<uint8_t> col_u8;

	const void *pts_src_ptr = pd.points.ptr();
	const void *uv_src_ptr = (uvs_size > 0) ? pd.uvs.ptr() : nullptr;
	const void *col_src_ptr = nullptr;

	if (RasterizerGLES1::is_cl()) {
		pts_x.resize(points_count * 2);
		_convert_vec2_to_fixed(pd.points.ptr(), pts_x.ptr(), points_count, CL_2D_POS_SCALE);
		pts_src_ptr = pts_x.ptr();

		if (uvs_size > 0) {
			uv_x.resize(pd.uvs.size() * 2);
			_convert_vec2_to_fixed(pd.uvs.ptr(), uv_x.ptr(), pd.uvs.size());
			uv_src_ptr = uv_x.ptr();
		}
	} else {
		// Points
#ifdef REAL_T_IS_DOUBLE
		float *pts_f = SAFE_ALLOCA_ARRAY(float, points_count * 2);
		for (uint32_t i = 0; i < points_count; i++) {
			pts_f[i * 2 + 0] = static_cast<float>(pd.points[i].x);
			pts_f[i * 2 + 1] = static_cast<float>(pd.points[i].y);
		}
		pts_src_ptr = pts_f;

		if (uvs_size > 0) {
			float *uv_f = SAFE_ALLOCA_ARRAY(float, pd.uvs.size() * 2);
			for (uint32_t i = 0; i < pd.uvs.size(); i++) {
				uv_f[i * 2 + 0] = static_cast<float>(pd.uvs[i].x);
				uv_f[i * 2 + 1] = static_cast<float>(pd.uvs[i].y);
			}
			uv_src_ptr = uv_f;
		}
#endif
	}

	if (use_vertex_colors) {
		// Vertex colored polygon
		precalced_colors_vec.resize(points_count);
		Color *precalced_colors = precalced_colors_vec.ptr();
		const int num_colors_specified = MIN((int)pd.colors.size(), (int)points_count);
		const Color vcol = pd.colors[0] * state.uniforms.final_modulate;

		for (int n = 0; n < num_colors_specified; n++) {
			precalced_colors[n] = pd.colors[n] * state.uniforms.final_modulate;
		}
		// Pad the missing vertices
		for (int n = num_colors_specified; n < (int)points_count; n++) {
			precalced_colors[n] = vcol;
		}

		if (RasterizerGLES1::is_cl()) {
			col_u8.resize(points_count * 4);
			_convert_colors_to_rgba8(precalced_colors, col_u8.ptr(), points_count);
			col_src_ptr = col_u8.ptr();
		} else {
			col_src_ptr = precalced_colors;
		}
	}

	bool use_vbo = (data.polygon_buffer != 0 && data.polygon_index_buffer != 0);
	const void *pts_gl_ptr = pts_src_ptr;
	const void *uv_gl_ptr = uv_src_ptr;
	const void *col_gl_ptr = col_src_ptr;

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	if (use_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, data.polygon_buffer);

		bool upload_ok = true;
		const uint32_t total_size = points_size + uvs_size + colors_size + bones_size + weights_size;
		if (total_size > data.polygon_buffer_size) {
			const uint32_t target_poly_size = next_power_of_2(total_size);
			if (utils->buffer_resize_data(GL_ARRAY_BUFFER, data.polygon_buffer, target_poly_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT, true)) {
				data.polygon_buffer_size = target_poly_size;
			} else {
				upload_ok = false;
			}
		}

		uint32_t offset = 0;
		if (upload_ok) {
			upload_ok = _buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, points_size, pts_src_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false);
			pts_gl_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(offset));
			offset += points_size;
		}

		if (upload_ok && uvs_size > 0) {
			upload_ok = _buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, uvs_size, uv_src_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true);
			uv_gl_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(offset));
			offset += uvs_size;
		}

		if (upload_ok && use_vertex_colors && col_src_ptr) {
			upload_ok = _buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, colors_size, col_src_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true);
			col_gl_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(offset));
		}

		if (unlikely(!upload_ok)) {
			use_vbo = false;
		}
	}

	if (!use_vbo) {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}
		pts_gl_ptr = pts_src_ptr;
		uv_gl_ptr = uv_src_ptr;
		col_gl_ptr = col_src_ptr;
	}

	glEnableClientState(GL_VERTEX_ARRAY);
	glVertexPointer(2, coord_type, 0, pts_gl_ptr);

	const GLint max_units = GLES1_CONFIG->max_texture_units;
	if (state.using_light) {
		const void *dir_ptr = (uvs_size > 0) ? uv_gl_ptr : pts_gl_ptr;
		if (state.normal_used && max_units >= 4) {
			if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 3);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);
			} else {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, pts_gl_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, dir_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 3);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, pts_gl_ptr);
			}
		} else {
			if (max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
			if (max_units >= 4) {
				glClientActiveTexture(GL_TEXTURE0 + 3);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}

			if (max_units >= 2) {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, pts_gl_ptr);
			}
			if (state.using_shadow && max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, pts_gl_ptr);
			}
		}
		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	} else if (state.using_canvas_group && max_units >= 2) {
		glClientActiveTexture(GL_TEXTURE0 + 1);
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(2, coord_type, 0, pts_gl_ptr);
		for (int i = 2; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glClientActiveTexture(GL_TEXTURE0);
	} else {
		for (int i = 1; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	}

	if (uvs_size > 0) {
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(2, coord_type, 0, uv_gl_ptr);
	} else {
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	}

	if (pd.colors.size() == 1) {
		// Flat colored polygon (e.g., editor backgrounds)
		glDisableClientState(GL_COLOR_ARRAY);
		const Color combined_color = pd.colors[0] * state.uniforms.final_modulate;
		GLES1::Router::color4(combined_color.r, combined_color.g, combined_color.b, combined_color.a);
	} else if (use_vertex_colors && col_gl_ptr) {
		// Vertex colored polygon
		glEnableClientState(GL_COLOR_ARRAY);
		glColorPointer(4, color_type, 0, col_gl_ptr);
	} else {
		// Default modulate color
		glDisableClientState(GL_COLOR_ARRAY);
		const Color c = state.uniforms.final_modulate;
		GLES1::Router::color4(c.r, c.g, c.b, c.a);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_legacy_draw_polygon: pointers bound");

	// Map primitive type
	GLenum gl_primitive = _gl_get_primitive_type(p_poly->primitive);

	// Draw
	if (!pd.indices.is_empty()) {
		int index_count = pd.indices.size();

		// GLES1 strictly requires 16-bit indices.
		if (unlikely(pd.points.size() > 65535)) {
			ERR_PRINT_ONCE("GLES1: Cannot draw polygon with more than 65535 vertices due to 16-bit index hardware limits.");
			_cleanup_canvas_group_combiners();
			glDisableClientState(GL_VERTEX_ARRAY);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			glDisableClientState(GL_COLOR_ARRAY);
			glDisable(GL_TEXTURE_2D);
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_legacy_draw_polygon: early return cleanup");
			return;
		}

		uint16_t *indices_16 = SAFE_ALLOCA_ARRAY(uint16_t, index_count);
		for (int i = 0; i < index_count; i++) {
			indices_16[i] = (uint16_t)pd.indices[i];
		}

		bool use_ibo = use_vbo && data.polygon_index_buffer != 0;
		if (use_ibo) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, data.polygon_index_buffer);

			uint32_t index_size = index_count * sizeof(uint16_t);
			bool upload_success = true;

			if (index_size > data.polygon_index_buffer_size) {
				const uint32_t target_idx_size = next_power_of_2(index_size);
				if (utils->buffer_resize_data(GL_ELEMENT_ARRAY_BUFFER, data.polygon_index_buffer, target_idx_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Index Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT, true)) {
					data.polygon_index_buffer_size = target_idx_size;
				} else {
					upload_success = false;
				}
			}

			if (upload_success) {
				upload_success = _buffer_orphan_and_upload_2d(data.polygon_index_buffer_size, 0, index_size, indices_16, GL_ELEMENT_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false);
			}
			if (unlikely(!upload_success)) {
				use_ibo = false;
			}
		}

		if (use_ibo) {
			glDrawElements(gl_primitive, index_count, GL_UNSIGNED_SHORT, nullptr);
			record_render_info(gl_primitive, index_count);
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			}
		} else {
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			}
			glDrawElements(gl_primitive, index_count, GL_UNSIGNED_SHORT, indices_16);
			record_render_info(gl_primitive, index_count);
		}
	} else {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}

		// Draw arrays if no indices
		// Godot passes PRIMITIVE_TRIANGLES, but un-indexed polygons must be fanned.
		if (gl_primitive == GL_TRIANGLES) {
			glDrawArrays(GL_TRIANGLE_FAN, 0, pd.points.size());
			record_render_info(GL_TRIANGLE_FAN, pd.points.size());
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_legacy_draw_polygon: glDrawArrays (GL_TRIANGLE_FAN)");
		} else {
			glDrawArrays(gl_primitive, 0, pd.points.size());
			record_render_info(gl_primitive, pd.points.size());
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_legacy_draw_polygon: glDrawArrays (Primitive)");
		}
	}

	// Cleanup
	_cleanup_canvas_group_combiners();
	glDisableClientState(GL_VERTEX_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisable(GL_TEXTURE_2D);
	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_legacy_draw_polygon: cleanup");
}

/* BIND BUFFERS */

void RasterizerCanvasGLES1::_bind_quad_buffer() const {
	const GLenum coord_type = RasterizerGLES1::is_cl() ? GL_FIXED : GL_FLOAT;
	const bool use_vbo = (data.canvas_quad_vertices != 0);
	const void *quad_ptr = nullptr;

	if (use_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, data.canvas_quad_vertices);
	} else {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		if (RasterizerGLES1::is_cl()) {
			quad_ptr = static_cast<const void *>(QUAD_VERTICES_X);
		} else {
			quad_ptr = static_cast<const void *>(CanvasBatcher2D::QUAD_VERTICES);
		}
	}

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glVertexPointer(2, coord_type, 0, quad_ptr);
	glTexCoordPointer(2, coord_type, 0, quad_ptr);

	const GLint max_units = GLES1_CONFIG->max_texture_units;
	if (state.using_light) {
		if (state.normal_used && max_units >= 4) {
			glClientActiveTexture(GL_TEXTURE0 + 1);
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(2, coord_type, 0, quad_ptr);

			glClientActiveTexture(GL_TEXTURE0 + 2);
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(2, coord_type, 0, quad_ptr);

			glClientActiveTexture(GL_TEXTURE0 + 3);
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(2, coord_type, 0, quad_ptr);
		} else {
			if (max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
			if (max_units >= 4) {
				glClientActiveTexture(GL_TEXTURE0 + 3);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}

			if (max_units >= 2) {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, quad_ptr);
			}
			if (state.using_shadow && max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, 0, quad_ptr);
			}
		}
		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	} else if (state.using_canvas_group && max_units >= 2) {
		glClientActiveTexture(GL_TEXTURE0 + 1);
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(2, coord_type, 0, quad_ptr);
		for (int i = 2; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glClientActiveTexture(GL_TEXTURE0);
	} else {
		for (int i = 1; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}

		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	}
}

bool RasterizerCanvasGLES1::_buffer_orphan_and_upload_2d(unsigned int p_buffer_size_bytes, unsigned int p_offset_bytes, unsigned int p_data_size_bytes, const void *p_data, GLenum p_target, GLenum p_usage, bool p_optional_orphan) const {
	ERR_FAIL_COND_V(!GLES1_CONFIG->support_vbo, false);
	ERR_FAIL_COND_V((p_offset_bytes + p_data_size_bytes) > p_buffer_size_bytes, false);

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	if (!p_optional_orphan && GLES1_CONFIG->is_android_emulator) {
		if (p_offset_bytes == 0 && p_buffer_size_bytes == p_data_size_bytes) {
			// Workaround: Buggy emulators crash or race on standard orphaning.
			// Passing the exact size and data directly to glBufferData forces a safe internal reallocation.
			glBufferData(p_target, p_buffer_size_bytes, p_data, p_usage);

			if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
				utils->vram_gov_report_oom(p_buffer_size_bytes, p_buffer_size_bytes);
				return false;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_buffer_orphan_and_upload_2d: glBufferData emulator");
			return true;
		}

		glBufferData(p_target, p_buffer_size_bytes, nullptr, p_usage);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			utils->vram_gov_report_oom(p_buffer_size_bytes, p_buffer_size_bytes);
			return false;
		}
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_buffer_orphan_and_upload_2d: glBufferData orphan");
#ifdef RASTERIZER_EXTRA_CHECKS
		// fill with garbage off the end of the array
		if (p_buffer_size_bytes) {
			unsigned int start = p_offset_bytes + p_data_size_bytes;
			unsigned int end = start + 1024;
			if (end < p_buffer_size_bytes) {
				uint8_t *garbage = SAFE_ALLOCA_ARRAY(uint8_t, 1024);
				for (int n = 0; n < 1024; n++) {
					garbage[n] = Math::random(0, 255);
				}
				glBufferSubData(p_target, start, 1024, garbage);
			}
		}
#endif
	}

	glBufferSubData(p_target, p_offset_bytes, p_data_size_bytes, p_data);
	if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
		utils->vram_gov_report_oom(p_data_size_bytes, p_buffer_size_bytes);
		return false;
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_buffer_orphan_and_upload_2d: glBufferSubData");
	return true;
}

/* BATCH */

bool RasterizerCanvasGLES1::_batch_upload_buffers_2d() {
	if (bdata.vertices.size() == 0) {
		return true;
	}
	if (bdata.gl_vertex_buffer == 0 || bdata.gl_index_buffer == 0) {
		return false;
	}

	uint32_t buffer_bytes = 0;
	const void *data_ptr = nullptr;
	if (unlikely(!_batch_resolve_upload_payload_2d(buffer_bytes, data_ptr))) {
		ERR_PRINT_ONCE("GLES1: Batch vertex buffer payload exceeds VRAM allocation! Falling back to client memory.");
		return false;
	}

	if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl && bdata.vertices.size() > 0) {
		int v_stride = static_cast<int>(buffer_bytes / bdata.vertices.size());
		if (bdata.fvf == BatcherEnums::FVF_UNBATCHED || bdata.fvf == BatcherEnums::FVF_REGULAR) {
			v_stride = static_cast<int>(sizeof(BatchVertex));
		}
		_convert_2d_batch_verts_to_fixed(const_cast<uint8_t *>(reinterpret_cast<const uint8_t *>(data_ptr)), bdata.vertices.size(), v_stride);
	}

	glBindBuffer(GL_ARRAY_BUFFER, bdata.gl_vertex_buffer);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::batch_upload: glBindBuffer");

	uint32_t alloc_size = bdata.vertex_buffer_size_bytes;
	if (GLES1_CONFIG->is_android_emulator) {
		alloc_size = buffer_bytes; // Emulator workaround: shrink allocation
	}

	// Propagate upload status so OOM cleanly engages Tier 2 client-memory fallback,
	// while always unbinding to keep GL state clean.
	const bool upload_ok = _buffer_orphan_and_upload_2d(alloc_size, 0, buffer_bytes, data_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	return upload_ok;
}

#endif // GLES1_ENABLED
