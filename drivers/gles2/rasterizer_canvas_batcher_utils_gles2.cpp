/**************************************************************************/
/*  rasterizer_canvas_batcher_utils_gles2.cpp                             */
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

#include "rasterizer_canvas_gles2.h"

#ifdef GLES2_ENABLED

#include "core/os/os.h"
#include "servers/rendering/rendering_server_default.h"
#include "servers/rendering/rendering_server_globals.h"
#include "storage/config.h"
#include "storage/mesh_storage.h"
#include "storage/texture_storage.h"
#include "storage/utilities.h"

/* DRAW PRIMITIVES */

void RasterizerCanvasGLES2::_draw_gui_primitive(int p_points, const Vector2 *p_vertices, const Color *p_colors, const Vector2 *p_uvs, const float *p_light_angles) {
	if (unlikely(p_points <= 0)) {
		return;
	}
	uint32_t vertex_size = p_points * 2 * sizeof(float);
	uint32_t color_size = p_colors ? p_points * sizeof(Color) : 0;
	uint32_t uv_size = p_uvs ? p_points * 2 * sizeof(float) : 0;
	uint32_t total_size = vertex_size + color_size + uv_size;

#ifdef REAL_T_IS_DOUBLE
	float *vertex_f = SAFE_ALLOCA_ARRAY(float, p_points * 2);
	for (int i = 0; i < p_points; i++) {
		vertex_f[i * 2 + 0] = static_cast<float>(p_vertices[i].x);
		vertex_f[i * 2 + 1] = static_cast<float>(p_vertices[i].y);
	}
	const void *vert_data = vertex_f;

	float *uv_f = nullptr;
	if (p_uvs) {
		uv_f = SAFE_ALLOCA_ARRAY(float, p_points * 2);
		for (int i = 0; i < p_points; i++) {
			uv_f[i * 2 + 0] = static_cast<float>(p_uvs[i].x);
			uv_f[i * 2 + 1] = static_cast<float>(p_uvs[i].y);
		}
	}
	const void *uv_data = uv_f;
#else
	const void *vert_data = p_vertices;
	const void *uv_data = p_uvs;
#endif

	GLES2::Utilities *utils = GLES2::Utilities::get_singleton();
	bool use_vbo = (data.polygon_buffer != 0);
	if (use_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, data.polygon_buffer);
		uint32_t offset = 0;

		if (total_size > data.polygon_buffer_size) {
			const uint32_t target_poly_size = next_power_of_2(total_size);
			if (utils->buffer_resize_data(GL_ARRAY_BUFFER, data.polygon_buffer, target_poly_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT, true)) {
				data.polygon_buffer_size = target_poly_size;
			} else {
				use_vbo = false;
			}
		}

		// Vertices
		if (use_vbo) {
			if (unlikely(!_buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, vertex_size, vert_data, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false))) {
				use_vbo = false;
			} else {
				glEnableVertexAttribArray(RS::ARRAY_VERTEX);
				glVertexAttribPointer(RS::ARRAY_VERTEX, 2, GL_FLOAT, GL_FALSE, 0, (const void *)(uintptr_t)offset);
				offset += vertex_size;
			}
		}

		// Colors
		if (use_vbo) {
			if (p_colors) {
				if (unlikely(!_buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, color_size, p_colors, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true))) {
					use_vbo = false;
				} else {
					glEnableVertexAttribArray(RS::ARRAY_COLOR);
					glVertexAttribPointer(RS::ARRAY_COLOR, 4, GL_FLOAT, GL_FALSE, 0, (const void *)(uintptr_t)offset);
					offset += color_size;
				}
			} else {
				glDisableVertexAttribArray(RS::ARRAY_COLOR);
				glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
			}
		}

		// UVs
		if (use_vbo) {
			if (p_uvs) {
				if (unlikely(!_buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, uv_size, uv_data, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true))) {
					use_vbo = false;
				} else {
					glEnableVertexAttribArray(RS::ARRAY_TEX_UV);
					glVertexAttribPointer(RS::ARRAY_TEX_UV, 2, GL_FLOAT, GL_FALSE, 0, (const void *)(uintptr_t)offset);
					offset += uv_size;
				}
			} else {
				glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
			}
		}

		if (use_vbo) {
			GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_draw_gui_primitive::buffer_subdata_and_pointers");
		}
	}

	if (!use_vbo) {
		// Bind client-memory pointers directly on VRAM OOM.
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glEnableVertexAttribArray(RS::ARRAY_VERTEX);
		glVertexAttribPointer(RS::ARRAY_VERTEX, 2, GL_FLOAT, GL_FALSE, 0, vert_data);

		if (p_colors) {
			glEnableVertexAttribArray(RS::ARRAY_COLOR);
			glVertexAttribPointer(RS::ARRAY_COLOR, 4, GL_FLOAT, GL_FALSE, 0, p_colors);
		} else {
			glDisableVertexAttribArray(RS::ARRAY_COLOR);
			glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
		}

		if (p_uvs) {
			glEnableVertexAttribArray(RS::ARRAY_TEX_UV);
			glVertexAttribPointer(RS::ARRAY_TEX_UV, 2, GL_FLOAT, GL_FALSE, 0, uv_data);
		} else {
			glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
		}
		GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::draw_gui: client-memory fallback pointers");
	}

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

	glDisableVertexAttribArray(RS::ARRAY_VERTEX);
	glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
	glDisableVertexAttribArray(RS::ARRAY_COLOR);
	glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::draw_gui: glDrawArrays");
}

void RasterizerCanvasGLES2::_legacy_draw_primitive(Item::CommandPrimitive *p_pr, GLES2::CanvasMaterialData *p_material) {
	ERR_FAIL_COND(p_pr->point_count < 1);

	_bind_canvas_texture(p_pr->texture, state.default_filter, state.default_repeat);

	_set_texture_rect_mode(false);

	bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);
	_set_canvas_uniforms();

	if (rebind && p_material) {
		p_material->bind_uniforms();
	}

	state.canvas_shader->version_set_uniform(CanvasShaderGLES2::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);
	_draw_gui_primitive(p_pr->point_count, p_pr->points, p_pr->colors, p_pr->uvs);
}

void RasterizerCanvasGLES2::_legacy_draw_line(Item::CommandPrimitive *p_pr, GLES2::CanvasMaterialData *p_material) {
	// Godot 4 uses TYPE_PRIMITIVE with 2 points to draw lines
	_legacy_draw_primitive(p_pr, p_material);
}

void RasterizerCanvasGLES2::_legacy_draw_polygon(Item::CommandPolygon *p_poly, GLES2::CanvasMaterialData *p_material) {
	if (!polygon_cache.has(p_poly->polygon.polygon_id)) {
		return;
	}

	const PolyData &pd = polygon_cache[p_poly->polygon.polygon_id];
	if (pd.points.is_empty()) {
		return;
	}

	// Bind texture and get pixel size
	_bind_canvas_texture(p_poly->texture, state.default_filter, state.default_repeat);

	_set_texture_rect_mode(false);

	bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);
	_set_canvas_uniforms();

	if (rebind && p_material) {
		p_material->bind_uniforms();
	}

	state.canvas_shader->version_set_uniform(CanvasShaderGLES2::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);

	uint32_t points_count = pd.points.size();
	uint32_t points_size = points_count * 2 * sizeof(float);
	uint32_t uvs_size = pd.uvs.size() * 2 * sizeof(float);

	// Only allocate VBO space for colors if there is actually one color per vertex
	bool use_vertex_colors = pd.colors.size() > 1;
	uint32_t colors_size = use_vertex_colors ? (points_count * sizeof(Color)) : 0;

	uint32_t bones_size = pd.bones.size() * sizeof(float);
	uint32_t weights_size = pd.weights.size() * sizeof(float);

#ifdef REAL_T_IS_DOUBLE
	float *points_f = SAFE_ALLOCA_ARRAY(float, points_count * 2);
	for (uint32_t i = 0; i < points_count; i++) {
		points_f[i * 2 + 0] = static_cast<float>(pd.points[i].x);
		points_f[i * 2 + 1] = static_cast<float>(pd.points[i].y);
	}
	const void *points_data = points_f;

	float *uv_f = nullptr;
	if (uvs_size > 0) {
		uv_f = SAFE_ALLOCA_ARRAY(float, pd.uvs.size() * 2);
		for (int i = 0; i < pd.uvs.size(); i++) {
			uv_f[i * 2 + 0] = static_cast<float>(pd.uvs[i].x);
			uv_f[i * 2 + 1] = static_cast<float>(pd.uvs[i].y);
		}
	}
	const void *uv_data = uv_f;
#else
	const void *points_data = pd.points.ptr();
	const void *uv_data = uvs_size > 0 ? pd.uvs.ptr() : nullptr;
#endif

	Color *precalced_colors = nullptr;
	if (use_vertex_colors) {
		precalced_colors = SAFE_ALLOCA_ARRAY(Color, points_count);
		if (precalced_colors) {
			int num_colors_specified = MIN((int)pd.colors.size(), (int)points_count);
			Color vcol = pd.colors[0];

			for (int n = 0; n < num_colors_specified; n++) {
				precalced_colors[n] = pd.colors[n];
			}

			// Pad the missing vertices
			for (int n = num_colors_specified; n < (int)points_count; n++) {
				precalced_colors[n] = vcol;
			}
		}
	}

	GLES2::Utilities *utils = GLES2::Utilities::get_singleton();
	bool use_vbo = data.polygon_buffer != 0;
	if (use_vbo) {
		// Setup vertex attributes
		glBindBuffer(GL_ARRAY_BUFFER, data.polygon_buffer);

		// Grow the buffer if needed
		uint32_t total_size = points_size + uvs_size + colors_size + bones_size + weights_size;
		if (total_size > data.polygon_buffer_size) {
			const uint32_t target_poly_size = next_power_of_2(total_size);
			if (utils->buffer_resize_data(GL_ARRAY_BUFFER, data.polygon_buffer, target_poly_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT, true)) {
				data.polygon_buffer_size = target_poly_size;
			} else {
				use_vbo = false;
			}
		}
		uint32_t offset = 0;

		// Points
		if (use_vbo) {
			if (unlikely(!_buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, points_size, points_data, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false))) {
				use_vbo = false;
			} else {
				glEnableVertexAttribArray(RS::ARRAY_VERTEX);
				glVertexAttribPointer(RS::ARRAY_VERTEX, 2, GL_FLOAT, GL_FALSE, 0, (const void *)(uintptr_t)offset);
				offset += points_size;
			}
		}

		// UVs
		if (use_vbo) {
			if (uvs_size > 0) {
				if (unlikely(!_buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, uvs_size, uv_data, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true))) {
					use_vbo = false;
				} else {
					glEnableVertexAttribArray(RS::ARRAY_TEX_UV);
					glVertexAttribPointer(RS::ARRAY_TEX_UV, 2, GL_FLOAT, GL_FALSE, 0, (const void *)(uintptr_t)offset);
					offset += uvs_size;
				}
			} else {
				glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
			}
		}

		// Colors
		if (use_vbo) {
			if (pd.colors.size() == 1) {
				// Flat colored polygon (e.g., editor backgrounds)
				glDisableVertexAttribArray(RS::ARRAY_COLOR);
				glVertexAttrib4f(RS::ARRAY_COLOR, pd.colors[0].r, pd.colors[0].g, pd.colors[0].b, pd.colors[0].a);
			} else if (use_vertex_colors && precalced_colors) {
				// Vertex colored polygon
				if (unlikely(!_buffer_orphan_and_upload_2d(data.polygon_buffer_size, offset, colors_size, precalced_colors, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true))) {
					use_vbo = false;
				} else {
					glEnableVertexAttribArray(RS::ARRAY_COLOR);
					glVertexAttribPointer(RS::ARRAY_COLOR, 4, GL_FLOAT, GL_FALSE, 0, (const void *)(uintptr_t)offset);
				}
			} else {
				// No color
				glDisableVertexAttribArray(RS::ARRAY_COLOR);
				glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f); // Default white
			}
		}

		if (use_vbo) {
			GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_legacy_draw_polygon: buffer subdata and pointers");
		}
	}

	if (!use_vbo) {
		// Tier 4 fallback: bind client-memory pointers directly on VRAM OOM.
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glEnableVertexAttribArray(RS::ARRAY_VERTEX);
		glVertexAttribPointer(RS::ARRAY_VERTEX, 2, GL_FLOAT, GL_FALSE, 0, points_data);

		if (uvs_size > 0) {
			glEnableVertexAttribArray(RS::ARRAY_TEX_UV);
			glVertexAttribPointer(RS::ARRAY_TEX_UV, 2, GL_FLOAT, GL_FALSE, 0, uv_data);
		} else {
			glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
		}

		if (pd.colors.size() == 1) {
			glDisableVertexAttribArray(RS::ARRAY_COLOR);
			glVertexAttrib4f(RS::ARRAY_COLOR, pd.colors[0].r, pd.colors[0].g, pd.colors[0].b, pd.colors[0].a);
		} else if (use_vertex_colors && precalced_colors) {
			glEnableVertexAttribArray(RS::ARRAY_COLOR);
			glVertexAttribPointer(RS::ARRAY_COLOR, 4, GL_FLOAT, GL_FALSE, 0, precalced_colors);
		} else {
			glDisableVertexAttribArray(RS::ARRAY_COLOR);
			glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
		}
		GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_legacy_draw_polygon: client-memory fallback pointers");
	}

	// Map primitive type
	GLenum gl_primitive = _gl_get_primitive_type(p_poly->primitive);

	// Draw
	if (!pd.indices.is_empty()) {
		int index_count = pd.indices.size();

		// GLES2 strictly requires 16-bit indices.
		if (unlikely(pd.points.size() > 65535)) {
			ERR_PRINT_ONCE("GLES2: Cannot draw polygon with more than 65535 vertices due to 16-bit index hardware limits.");
			glDisableVertexAttribArray(RS::ARRAY_VERTEX);
			glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
			glDisableVertexAttribArray(RS::ARRAY_COLOR);
			glBindBuffer(GL_ARRAY_BUFFER, 0);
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

			if (index_size > data.polygon_index_buffer_size) {
				const uint32_t target_idx_size = next_power_of_2(index_size);
				if (utils->buffer_resize_data(GL_ELEMENT_ARRAY_BUFFER, data.polygon_index_buffer, target_idx_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Index Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT, true)) {
					data.polygon_index_buffer_size = target_idx_size;
				} else {
					use_ibo = false;
				}
			}

			if (use_ibo && unlikely(!_buffer_orphan_and_upload_2d(data.polygon_index_buffer_size, 0, index_size, indices_16, GL_ELEMENT_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false))) {
				// Unbind IBO and draw indices from client memory on VRAM OOM.
				use_ibo = false;
			}
		}

		if (use_ibo) {
			glDrawElements(gl_primitive, index_count, GL_UNSIGNED_SHORT, nullptr);
		} else {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			glDrawElements(gl_primitive, index_count, GL_UNSIGNED_SHORT, indices_16);
		}
		record_render_info(gl_primitive, index_count);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	} else {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

		// Draw arrays if no indices
		// Godot passes PRIMITIVE_TRIANGLES, but un-indexed polygons must be fanned.
		if (gl_primitive == GL_TRIANGLES) {
			glDrawArrays(GL_TRIANGLE_FAN, 0, pd.points.size());
			record_render_info(GL_TRIANGLE_FAN, pd.points.size());
			GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_legacy_draw_polygon: glDrawArrays (GL_TRIANGLE_FAN)");
		} else {
			glDrawArrays(gl_primitive, 0, pd.points.size());
			record_render_info(gl_primitive, pd.points.size());
			GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_legacy_draw_polygon: glDrawArrays (Primitive)");
		}
	}

	// Cleanup
	glDisableVertexAttribArray(RS::ARRAY_VERTEX);
	glDisableVertexAttribArray(RS::ARRAY_TEX_UV);
	glDisableVertexAttribArray(RS::ARRAY_COLOR);
	glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_legacy_draw_polygon: cleanup");
}

/* BIND BUFFERS */

void RasterizerCanvasGLES2::_bind_quad_buffer() const {
	glBindBuffer(GL_ARRAY_BUFFER, data.canvas_quad_vertices);
	glEnableVertexAttribArray(RS::ARRAY_VERTEX);
	glVertexAttribPointer(RS::ARRAY_VERTEX, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
}

_FORCE_INLINE_ bool RasterizerCanvasGLES2::_buffer_orphan_and_upload_2d(unsigned int p_buffer_size_bytes, unsigned int p_offset_bytes, unsigned int p_data_size_bytes, const void *p_data, GLenum p_target, GLenum p_usage, bool p_optional_orphan) const {
	ERR_FAIL_COND_V((p_offset_bytes + p_data_size_bytes) > p_buffer_size_bytes, false);

	GLES2::Utilities *utils = GLES2::Utilities::get_singleton();

	if (!p_optional_orphan && GLES2_CONFIG->is_android_emulator) {
		if (p_offset_bytes == 0 && p_buffer_size_bytes == p_data_size_bytes) {
			// Workaround: Buggy emulators crash or race on standard orphaning.
			// Passing the exact size and data directly to glBufferData forces a safe internal reallocation.
			glBufferData(p_target, p_buffer_size_bytes, p_data, p_usage);

			if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
				utils->vram_gov_report_oom(p_buffer_size_bytes, p_buffer_size_bytes);
				return false;
			}
			GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_buffer_orphan_and_upload_2d: glBufferData emulator");
			return true;
		}

		glBufferData(p_target, p_buffer_size_bytes, nullptr, p_usage);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			utils->vram_gov_report_oom(p_buffer_size_bytes, p_buffer_size_bytes);
			return false;
		}
		GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_buffer_orphan_and_upload_2d: glBufferData orphan");
#ifdef RASTERIZER_EXTRA_CHECKS
		// fill with garbage off the end of the array
		if (p_buffer_size_bytes) {
			unsigned int start = p_offset_bytes + p_data_size_bytes;
			unsigned int end = start + 1024;
			if (end < p_buffer_size_bytes) {
				uint8_t *garbage = SAFE_ALLOCA_ARRAY(uint8_t, 1024); // (uint8_t *)alloca(1024);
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
	GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::_buffer_orphan_and_upload_2d: glBufferSubData");
	return true;
}

/* BATCH */

bool RasterizerCanvasGLES2::_batch_upload_buffers_2d() {
	if (bdata.vertices.size() == 0) {
		return true;
	}
	if (bdata.gl_vertex_buffer == 0 || bdata.gl_index_buffer == 0) {
		return false;
	}

	uint32_t buffer_bytes = 0;
	const void *data_ptr = nullptr;
	if (unlikely(!_batch_resolve_upload_payload_2d(buffer_bytes, data_ptr))) {
		ERR_PRINT_ONCE("GLES2: Batch vertex buffer payload exceeds VRAM allocation! Falling back to client memory.");
		return false;
	}

	glBindBuffer(GL_ARRAY_BUFFER, bdata.gl_vertex_buffer);
	GL_CHECK_ERROR("GLES2::RasterizerCanvasGLES2::batch_upload: glBindBuffer");

	uint32_t alloc_size = bdata.vertex_buffer_size_bytes;
	if (GLES2_CONFIG->is_android_emulator) {
		alloc_size = buffer_bytes; // Emulator workaround: shrink allocation
	}
	const bool upload_ok = _buffer_orphan_and_upload_2d(alloc_size, 0, buffer_bytes, data_ptr, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false);

	// Cleanup
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	return upload_ok;
}

#endif // GLES2_ENABLED
