/**************************************************************************/
/*  rasterizer_canvas_gles1.cpp                                           */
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

#ifdef GLES1_ENABLED

#include "rasterizer_gles1.h"
#include "rasterizer_scene_gles1.h"

#include "drivers/gles_common/error_macros.h"

#include "core/config/project_settings.h"
#include "core/math/geometry_2d.h"
#include "core/math/transform_interpolator.h"
#include "core/os/os.h"
#include "servers/display_server.h"
#include "servers/rendering/rendering_server_default.h"
#include "storage/config.h"
#include "storage/material_storage.h"
#include "storage/mesh_storage.h"
#include "storage/particles_storage.h"
#include "storage/texture_storage.h"

RID RasterizerCanvasGLES1::light_create() {
	CanvasLight canvas_light;
	return canvas_light_owner.make_rid(canvas_light);
}

void RasterizerCanvasGLES1::light_set_texture(RID p_rid, RID p_texture) {
	CanvasLight *cl = canvas_light_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(cl);
	if (cl->texture == p_texture) {
		return;
	}

	cl->texture = p_texture;
}

void RasterizerCanvasGLES1::light_set_use_shadow(RID p_rid, bool p_enable) {
	CanvasLight *cl = canvas_light_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(cl);

	cl->shadow.enabled = p_enable;
}

void RasterizerCanvasGLES1::light_update_shadow(RID p_rid, int p_shadow_index, const Transform2D &p_light_xform, int p_light_mask, float p_near, float p_far, LightOccluderInstance *p_occluders, const Rect2 &p_light_rect) {
	CanvasLight *cl = canvas_light_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(cl);
	ERR_FAIL_COND(!cl->shadow.enabled);

	cl->shadow.z_far = p_far;
	cl->shadow.shadow_volumes.clear();
	cl->shadow.light_to_world = p_light_xform.affine_inverse();

	LightOccluderInstance *instance = p_occluders;
	while (instance) {
		if (instance->light_mask & p_light_mask) {
			OccluderPolygon *oc = occluder_polygon_owner.get_or_null(instance->occluder);
			if (oc && oc->lines.size() > 0) {
				Transform2D xform = p_light_xform * instance->xform_cache;

				for (int i = 0; i < oc->lines.size(); i += 2) {
					Vector2 p1 = xform.xform(oc->lines[i]);
					Vector2 p2 = xform.xform(oc->lines[i + 1]);

					if (p1 == p2) {
						continue;
					}

					if (oc->cull_mode != RS::CANVAS_OCCLUDER_POLYGON_CULL_DISABLED) {
						Vector2 dir = (p2 - p1).normalized();
						Vector2 normal(-dir.y, dir.x);
						Vector2 center = (p1 + p2) * 0.5f;
						float d = normal.dot(center);

						bool front_facing = d < 0;
						if (oc->cull_mode == RS::CANVAS_OCCLUDER_POLYGON_CULL_CLOCKWISE && !front_facing) {
							continue;
						}
						if (oc->cull_mode == RS::CANVAS_OCCLUDER_POLYGON_CULL_COUNTER_CLOCKWISE && front_facing) {
							continue;
						}
					}

					Vector2 p1_ext = p1 + p1.normalized() * p_far;
					Vector2 p2_ext = p2 + p2.normalized() * p_far;

					cl->shadow.shadow_volumes.push_back(static_cast<float>(p1.x));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p1.y));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p2.x));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p2.y));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p2_ext.x));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p2_ext.y));

					cl->shadow.shadow_volumes.push_back(static_cast<float>(p1.x));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p1.y));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p2_ext.x));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p2_ext.y));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p1_ext.x));
					cl->shadow.shadow_volumes.push_back(static_cast<float>(p1_ext.y));
				}
			}
		}
		instance = instance->next;
	}
}

void RasterizerCanvasGLES1::light_update_directional_shadow(RID p_rid, int p_shadow_index, const Transform2D &p_light_xform, int p_light_mask, float p_cull_distance, const Rect2 &p_clip_rect, LightOccluderInstance *p_occluders) {
	CanvasLight *cl = canvas_light_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(cl);
	ERR_FAIL_COND(!cl->shadow.enabled);

	cl->shadow.directional_shadow_volumes.clear();
	Vector2 light_dir = p_light_xform.columns[1].normalized();

	LightOccluderInstance *instance = p_occluders;
	while (instance) {
		if (instance->light_mask & p_light_mask) {
			OccluderPolygon *oc = occluder_polygon_owner.get_or_null(instance->occluder);
			if (oc && oc->lines.size() > 0) {
				Transform2D xform = instance->xform_cache;

				for (int i = 0; i < oc->lines.size(); i += 2) {
					Vector2 p1 = xform.xform(oc->lines[i]);
					Vector2 p2 = xform.xform(oc->lines[i + 1]);

					if (p1 == p2) {
						continue;
					}

					if (oc->cull_mode != RS::CANVAS_OCCLUDER_POLYGON_CULL_DISABLED) {
						Vector2 dir = (p2 - p1).normalized();
						Vector2 normal(-dir.y, dir.x);
						float d = normal.dot(light_dir);

						bool front_facing = d < 0;
						if (oc->cull_mode == RS::CANVAS_OCCLUDER_POLYGON_CULL_CLOCKWISE && !front_facing) {
							continue;
						}
						if (oc->cull_mode == RS::CANVAS_OCCLUDER_POLYGON_CULL_COUNTER_CLOCKWISE && front_facing) {
							continue;
						}
					}

					Vector2 p1_ext = p1 + light_dir * p_cull_distance;
					Vector2 p2_ext = p2 + light_dir * p_cull_distance;

					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p1.x));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p1.y));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p2.x));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p2.y));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p2_ext.x));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p2_ext.y));

					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p1.x));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p1.y));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p2_ext.x));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p2_ext.y));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p1_ext.x));
					cl->shadow.directional_shadow_volumes.push_back(static_cast<float>(p1_ext.y));
				}
			}
		}
		instance = instance->next;
	}
}

void RasterizerCanvasGLES1::render_sdf(RID p_render_target, LightOccluderInstance *p_occluders) {

}

RID RasterizerCanvasGLES1::occluder_polygon_create() {
	OccluderPolygon occluder;
	return occluder_polygon_owner.make_rid(occluder);
}

void RasterizerCanvasGLES1::occluder_polygon_set_shape(RID p_occluder, const Vector<Vector2> &p_points, bool p_closed) {
	OccluderPolygon *oc = occluder_polygon_owner.get_or_null(p_occluder);
	ERR_FAIL_NULL(oc);

	int point_count = p_points.size();
	if (point_count < 2) {
		oc->line_point_count = 0;
		oc->lines.clear();
		return;
	}

	int line_count = p_closed ? point_count : point_count - 1;
	oc->lines.clear();
	oc->lines.resize(line_count * 2);

	for (int i = 0; i < line_count; i++) {
		oc->lines.write[i * 2 + 0] = p_points[i];
		oc->lines.write[i * 2 + 1] = p_points[(i + 1) % point_count];
	}

	oc->line_point_count = line_count * 2;
	oc->vertex_array = 1; // Mark as valid
}

void RasterizerCanvasGLES1::occluder_polygon_set_cull_mode(RID p_occluder, RS::CanvasOccluderPolygonCullMode p_mode) {
	OccluderPolygon *oc = occluder_polygon_owner.get_or_null(p_occluder);
	ERR_FAIL_NULL(oc);
	oc->cull_mode = p_mode;
}

void RasterizerCanvasGLES1::set_shadow_texture_size(int p_size) {
	// Nop
}

bool RasterizerCanvasGLES1::free(RID p_rid) {
	if (canvas_light_owner.owns(p_rid)) {
		CanvasLight *cl = canvas_light_owner.get_or_null(p_rid);
		if (cl && cl->directional_tex_id != 0) {
			GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
			if (utils->has_texture_data(cl->directional_tex_id)) {
				utils->texture_free_data(cl->directional_tex_id);
			} else {
				glDeleteTextures(1, &cl->directional_tex_id);
			}
			cl->directional_tex_id = 0;
		}
		canvas_light_owner.free(p_rid);
		return true;
	} else if (occluder_polygon_owner.owns(p_rid)) {
		occluder_polygon_set_shape(p_rid, Vector<Vector2>(), false);
		occluder_polygon_owner.free(p_rid);
	}

	return true;
}

static constexpr GLfloat TRANSPOSE[16] = { 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

void RasterizerCanvasGLES1::initialize() {
	print_verbose("GLES1: Initializing Canvas Renderer");

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	// Quad buffer
	{
		data.canvas_quad_vertices = 0;
		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, sizeof(float) * 8)) {
			glGenBuffers(1, &data.canvas_quad_vertices);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers quad");
		}

		if (data.canvas_quad_vertices != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, data.canvas_quad_vertices);

			const void *qv_ptr = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? (const void *)QUAD_VERTICES_X : (const void *)CanvasBatcher2D::QUAD_VERTICES;
			if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, data.canvas_quad_vertices, sizeof(float) * 8, qv_ptr, GL_STATIC_DRAW, "Canvas Quad", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &data.canvas_quad_vertices);
				data.canvas_quad_vertices = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data quad");
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT("GLES1: Failed to generate canvas_quad_vertices VBO. Using client memory fallback.");
#endif
		}
	}

	// Polygon buffer
	{
		uint32_t poly_size = GLOBAL_DEF("rendering/limits/buffers/canvas_polygon_buffer_size_kb", 128);
		poly_size = MAX(poly_size, (uint32_t)128); // minimum 128k
		poly_size *= 1024;

		data.polygon_buffer = 0;
		data.polygon_buffer_size = 0;
		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, poly_size)) {
			glGenBuffers(1, &data.polygon_buffer);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers poly");
		}

		if (data.polygon_buffer != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, data.polygon_buffer);
			if (utils->buffer_allocate_data(GL_ARRAY_BUFFER, data.polygon_buffer, poly_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				data.polygon_buffer_size = poly_size;
			} else {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &data.polygon_buffer);
				data.polygon_buffer = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data poly");
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT("GLES1: Failed to generate polygon_buffer VBO. Using client memory fallback.");
#endif
		}

		uint32_t index_size = GLOBAL_DEF("rendering/limits/buffers/canvas_polygon_index_buffer_size_kb", 128);
		index_size = MAX(index_size, (uint32_t)128);
		index_size *= 1024;

		data.polygon_index_buffer = 0;
		data.polygon_index_buffer_size = 0;

		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, index_size)) {
			glGenBuffers(1, &data.polygon_index_buffer);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers poly index");
		}

		if (data.polygon_index_buffer != 0) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, data.polygon_index_buffer);
			if (utils->buffer_allocate_data(GL_ELEMENT_ARRAY_BUFFER, data.polygon_index_buffer, index_size, nullptr, GL_DYNAMIC_DRAW, "Canvas Polygon Index Buffer", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				data.polygon_index_buffer_size = index_size;
			} else {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &data.polygon_index_buffer);
				data.polygon_index_buffer = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data poly index");
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
	}

	// Ninepatch buffers
	{
		data.ninepatch_vertices = 0;

		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, sizeof(float) * (16 + 16) * 2)) {
			glGenBuffers(1, &data.ninepatch_vertices);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers ninepatch");
		}

		if (data.ninepatch_vertices != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, data.ninepatch_vertices);
			if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, data.ninepatch_vertices, sizeof(float) * (16 + 16) * 2, nullptr, GL_DYNAMIC_DRAW, "Canvas Ninepatch Vertices", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &data.ninepatch_vertices);
				data.ninepatch_vertices = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data ninepatch");
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}

		data.ninepatch_elements = 0;

		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, sizeof(CanvasBatcher2D::NINEPATCH_ELEMENTS))) {
			glGenBuffers(1, &data.ninepatch_elements);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers ninepatch index");
		}

		if (data.ninepatch_elements != 0) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, data.ninepatch_elements);
			if (!utils->buffer_allocate_data(GL_ELEMENT_ARRAY_BUFFER, data.ninepatch_elements, sizeof(CanvasBatcher2D::NINEPATCH_ELEMENTS), CanvasBatcher2D::NINEPATCH_ELEMENTS, GL_STATIC_DRAW, "Canvas Ninepatch Elements", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &data.ninepatch_elements);
				data.ninepatch_elements = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data ninepatch index");
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
	}

	// Light vector map (for point light normals)
	{
		data.light_vector_tex = 0;
		constexpr int LV_SIZE = 128;
		const uint32_t lv_bytes = LV_SIZE * LV_SIZE * 4;
		if (utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, lv_bytes)) {
			glGenTextures(1, &data.light_vector_tex);
			glBindTexture(GL_TEXTURE_2D, data.light_vector_tex);

			Vector<uint8_t> lv_data;
			lv_data.resize(lv_bytes);
			uint8_t *lv_ptr = lv_data.ptrw();
			ERR_FAIL_NULL(lv_ptr);

			for (int y = 0; y < LV_SIZE; y++) {
				for (int x = 0; x < LV_SIZE; x++) {
					float px = 1.0f - (x / (float)(LV_SIZE - 1)) * 2.0f;
					float py = 1.0f - (y / (float)(LV_SIZE - 1)) * 2.0f;
					float dist_sq = px * px + py * py;
					float pz = dist_sq < 1.0f ? Math::sqrt(1.0f - dist_sq) : 0.0f;

					Vector3 v(px, py, pz);
					if (dist_sq > 1.0f) {
						v = Vector3(0, 0, 1);
					} else {
						v.normalize();
					}

					int idx = (y * LV_SIZE + x) * 4;
					lv_ptr[idx + 0] = (uint8_t)((v.x * 0.5f + 0.5f) * 255.0f);
					lv_ptr[idx + 1] = (uint8_t)((v.y * 0.5f + 0.5f) * 255.0f);
					lv_ptr[idx + 2] = (uint8_t)((v.z * 0.5f + 0.5f) * 255.0f);
					lv_ptr[idx + 3] = 255;
				}
			}

			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, LV_SIZE, LV_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, lv_data.ptr());
			if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
				utils->vram_gov_report_oom(lv_bytes, lv_bytes);
				glBindTexture(GL_TEXTURE_2D, 0);
				glDeleteTextures(1, &data.light_vector_tex);
				data.light_vector_tex = 0;
			} else {
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				glBindTexture(GL_TEXTURE_2D, 0);
				utils->texture_allocated_data(data.light_vector_tex, lv_bytes, "Canvas light vector map", VRAM_DOMAIN_CANVAS_PERSISTENT);
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: light vector map generation");
		}
	}

	_set_texture_rect_mode(true);

	state.using_light = nullptr;
	state.using_skeleton = false;

	maximum_attributes = RS::ARRAY_MAX;
	shadow_render.shader.initialize();
	shadow_render.shader_version = shadow_render.shader.version_create();

	// Configure limits for this driver.
	limit_settings.light_multiplier = static_cast<float>(GLOBAL_GET("rendering/gl_classic/light_vibrancy_multiplier"));

	// Batcher Initialisation
	batch_initialize();

	if (bdata.vertex_buffer_size_bytes && bdata.index_buffer_size_units > 0) {
		bdata.gl_vertex_buffer = 0;

		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_TRANSIENT, bdata.vertex_buffer_size_bytes)) {
			glGenBuffers(1, &bdata.gl_vertex_buffer);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers batcher");
		}

		if (bdata.gl_vertex_buffer != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, bdata.gl_vertex_buffer);
			if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, bdata.gl_vertex_buffer, bdata.vertex_buffer_size_bytes, nullptr, GL_DYNAMIC_DRAW, "Canvas Batcher Vertices", VRAM_DOMAIN_CANVAS_TRANSIENT)) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &bdata.gl_vertex_buffer);
				bdata.gl_vertex_buffer = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data batcher");
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		} else {
#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			WARN_PRINT("GLES1: Failed to generate Batcher VBOs. Using client memory fallback.");
#endif
		}

		bdata.gl_index_buffer = 0;

		if (GLES1_CONFIG->support_vbo && utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, bdata.index_buffer_size_bytes)) {
			glGenBuffers(1, &bdata.gl_index_buffer);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: glGenBuffers batcher index");
		}

		if (bdata.gl_index_buffer != 0) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bdata.gl_index_buffer);

			Vector<uint16_t> indices;
			indices.resize(bdata.index_buffer_size_units);
			uint16_t *idx_ptr = indices.ptrw();
			ERR_FAIL_NULL(idx_ptr);

			for (unsigned int q = 0; q < bdata.max_quads; q++) {
				int i_pos = q * 6;
				int q_pos = q * 4;

				ERR_FAIL_COND(static_cast<uint32_t>(i_pos + 5) >= bdata.index_buffer_size_units);

				idx_ptr[i_pos] = q_pos;
				idx_ptr[i_pos + 1] = q_pos + 1;
				idx_ptr[i_pos + 2] = q_pos + 2;
				idx_ptr[i_pos + 3] = q_pos;
				idx_ptr[i_pos + 4] = q_pos + 2;
				idx_ptr[i_pos + 5] = q_pos + 3;

#ifdef DEBUG_ENABLED
				CRASH_COND_MSG((q_pos + 3) > 65535, "GLES1 Canvas Batcher: Too many vertices for 16-bit indices!");
#endif
			}

			if (!utils->buffer_allocate_data(GL_ELEMENT_ARRAY_BUFFER, bdata.gl_index_buffer, bdata.index_buffer_size_bytes, indices.ptr(), GL_STATIC_DRAW, "Canvas Batcher Indices", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &bdata.gl_index_buffer);
				bdata.gl_index_buffer = 0;
			}
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::initialize: buffer_allocate_data batcher index");
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
	}

	//
	// Shader states and bindings.
	//
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();

	String global_defines;
	global_defines += "#define MAX_GLOBAL_SHADER_UNIFORMS 256\n"; // TODO: this is arbitrary for now

	material_storage->shaders.canvas_shader.initialize(global_defines, 1);

	state.canvas_shader = &material_storage->shaders.canvas_shader;
	data.canvas_shader_default_version = material_storage->shaders.canvas_shader.version_create();

	{
		default_canvas_group_shader = material_storage->shader_allocate();
		material_storage->shader_initialize(default_canvas_group_shader);

		material_storage->shader_set_code(default_canvas_group_shader, R"(
// Default CanvasGroup shader.

shader_type canvas_item;
render_mode unshaded;

uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_nearest;

void fragment() {
	vec4 c = textureLod(screen_texture, SCREEN_UV, 0.0);

	if (c.a > 0.0001) {
		c.rgb /= c.a;
	}

	COLOR *= c;
}
)");
		default_canvas_group_material = material_storage->material_allocate();
		material_storage->material_initialize(default_canvas_group_material);

		material_storage->material_set_shader(default_canvas_group_material, default_canvas_group_shader);
	}

	{
		default_clip_children_shader = material_storage->shader_allocate();
		material_storage->shader_initialize(default_clip_children_shader);

		material_storage->shader_set_code(default_clip_children_shader, R"(
// Default clip children shader.

shader_type canvas_item;
render_mode unshaded;

uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_nearest;

void fragment() {
	vec4 c = textureLod(screen_texture, SCREEN_UV, 0.0);
	COLOR.rgb = c.rgb;
}
)");
		default_clip_children_material = material_storage->material_allocate();
		material_storage->material_initialize(default_clip_children_material);

		material_storage->material_set_shader(default_clip_children_material, default_clip_children_shader);
	}

	// Allocate the default white texture for untextured polygons/rects
	default_canvas_texture = texture_storage->canvas_texture_allocate();
	texture_storage->canvas_texture_initialize(default_canvas_texture);
	texture_storage->canvas_texture_set_channel(
		default_canvas_texture,
		RS::CANVAS_TEXTURE_CHANNEL_DIFFUSE,
		texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE)
	);
}

void RasterizerCanvasGLES1::update() {

}

void RasterizerCanvasGLES1::_bind_canvas_texture(RID p_texture, RS::CanvasItemTextureFilter p_base_filter, RS::CanvasItemTextureRepeat p_base_repeat) {
	if (p_texture.is_null()) {
		// Fallback to default white if passed null
		p_texture = GLES1::TextureStorage::get_singleton()->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
	}

	// Cache Check (Prevents redundant state changes)
	if (!state.state_dirty && state.current_tex == p_texture && state.current_filter == p_base_filter && state.current_repeat == p_base_repeat) {
		return;
	}

	// Clear the flag and reset RT tracking
	state.state_dirty = false;
	state.current_tex_is_rt = false;

	// Resolve CanvasTexture
	GLES1::CanvasTexture *ct = nullptr;
	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	ERR_FAIL_NULL(texture_storage);

	GLES1::Texture *t = texture_storage->get_texture(p_texture);

	if (t) {
		// If it's a raw texture, it might have an embedded CanvasTexture
		if (!t->canvas_texture) {
			t->canvas_texture = memnew(GLES1::CanvasTexture);
			ERR_FAIL_NULL(t->canvas_texture);
			t->canvas_texture->diffuse = p_texture;
		}
		ct = t->canvas_texture;
	} else {
		// It's a genuine CanvasTexture RID
		ct = texture_storage->get_canvas_texture(p_texture);
	}

	if (!ct) {
		// Completely invalid texture, bind white safely
		RID white_tex = texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
		_bind_canvas_texture(white_tex, p_base_filter, p_base_repeat);
		return;
	}

	// Resolve overrides from CanvasTexture
	RS::CanvasItemTextureFilter filter = ct->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT ? ct->texture_filter : p_base_filter;
	RS::CanvasItemTextureRepeat repeat = ct->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT ? ct->texture_repeat : p_base_repeat;

	// Diffuse
	RID diffuse_rid = ct->diffuse.is_valid() ? ct->diffuse : texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
	GLES1::Texture *diffuse_tex = texture_storage->texture_bind_and_validate(diffuse_rid, GL_TEXTURE0, filter, repeat);

	if (diffuse_tex) {
		state.current_tex_is_rt = diffuse_tex->render_target != nullptr;

		// Calculate pixel size for the shader
		float w = diffuse_tex->width > 0 ? diffuse_tex->width : 1024.0f;
		float h = diffuse_tex->height > 0 ? diffuse_tex->height : 1024.0f;
		state.texpixel_size = Size2(1.0 / w, 1.0 / h);
		state.texture_size = Size2i(w, h);
	}

	GLint max_units = GLES1_CONFIG->max_texture_units;
	bool has_normal = false;

	if (
		state.using_light &&
		max_units >= 4 &&
		ct->normal_map.is_valid() &&
		GLES1_CONFIG->support_texture_env_combine
	) {
		has_normal = true;
	}
	state.normal_used = has_normal;

	if (has_normal) {
		GLES1::Texture *normal_map = texture_storage->get_texture(ct->normal_map);
		state.current_tex_is_rt = state.current_tex_is_rt || (normal_map && normal_map->render_target);

		// TU0: Normal Map (Pass-through)
		glActiveTexture(GL_TEXTURE0);
		glEnable(GL_TEXTURE_2D);
		if (normal_map) {
			glBindTexture(GL_TEXTURE_2D, normal_map->tex_id);
		}
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);

		// TU1: Light Vector Map + DOT3
		glActiveTexture(GL_TEXTURE0 + 1);
		glEnable(GL_TEXTURE_2D);

		if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
			CanvasLight *cl = canvas_light_owner.get_or_null(state.using_light->light_internal);
			ERR_FAIL_NULL(cl);

			uint32_t current_gen = GLES1_CONFIG->context_generation;
			if (cl->directional_tex_id == 0 || cl->context_generation != current_gen) {
				GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
				if (cl->directional_tex_id != 0) {
					if (cl->context_generation != current_gen) {
						utils->texture_forget_data(cl->directional_tex_id);
					} else if (utils->has_texture_data(cl->directional_tex_id)) {
						utils->texture_free_data(cl->directional_tex_id);
					} else {
						glDeleteTextures(1, &cl->directional_tex_id);
					}
					cl->directional_tex_id = 0;
				}
				if (utils->vram_gov_can_allocate(VRAM_DOMAIN_CANVAS_PERSISTENT, 4)) {
					glGenTextures(1, &cl->directional_tex_id);
					cl->context_generation = current_gen;

					glBindTexture(GL_TEXTURE_2D, cl->directional_tex_id);
					GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
					GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
					GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
					GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
					glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, cl->directional_pixel);
					if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
						utils->vram_gov_report_oom(4, 4);
						glBindTexture(GL_TEXTURE_2D, 0);
						glDeleteTextures(1, &cl->directional_tex_id);
						cl->directional_tex_id = 0;
					} else {
						utils->texture_allocated_data(cl->directional_tex_id, 4, "Canvas directional light 1x1", VRAM_DOMAIN_CANVAS_PERSISTENT);
					}
					GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_bind_canvas_texture: create directional 1x1 texture");
				} else {
					glBindTexture(GL_TEXTURE_2D, 0);
				}
			} else {
				glBindTexture(GL_TEXTURE_2D, cl->directional_tex_id);
			}
		} else {
			glBindTexture(GL_TEXTURE_2D, data.light_vector_tex);
		}

		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);

		// Ensure previous light scaling doesn't leak into the normal calculation
		if (GLES1_CONFIG->support_texture_env_combine) {
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
		}
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_bind_canvas_texture: TU1 normal map combiners");

		// TU2: Diffuse Map + Modulate
		glActiveTexture(GL_TEXTURE0 + 2);
		glEnable(GL_TEXTURE_2D);
		if (diffuse_tex) {
			glBindTexture(GL_TEXTURE_2D, diffuse_tex->tex_id);
		}
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_TEXTURE);

		// TU3: Enabled later for Light Attenuation
		glActiveTexture(GL_TEXTURE0 + 3);
		glEnable(GL_TEXTURE_2D);
	} else {
		// Standard No-Normal Setup
		glActiveTexture(GL_TEXTURE0);
		glEnable(GL_TEXTURE_2D);
		if (diffuse_tex) {
			glBindTexture(GL_TEXTURE_2D, diffuse_tex->tex_id);
		}
		const bool is_alpha_mask = (
			diffuse_tex &&
			GLES1_CONFIG->support_texture_env_combine &&
			(diffuse_tex->gl_internal_format_cache == GL_ALPHA || diffuse_tex->gl_internal_format_cache == GL_LUMINANCE_ALPHA)
		);
		if (!is_alpha_mask) {
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}

		if (state.using_light) {
			glActiveTexture(GL_TEXTURE0 + 1);
			glEnable(GL_TEXTURE_2D);

			// Restore Light Base Setup
			RID light_tex_rid = state.using_light->texture;
			GLES1::CanvasTexture *light_ct = texture_storage->get_canvas_texture(light_tex_rid);
			if (light_ct) {
				light_tex_rid = light_ct->diffuse;
			}

			GLES1::Texture *light_tex = texture_storage->get_texture(light_tex_rid);
			if (light_tex) {
				glBindTexture(GL_TEXTURE_2D, light_tex->tex_id);
			} else {
				RID white_tex_rid = texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
				GLES1::Texture *white_tex = texture_storage->get_texture(white_tex_rid);
				if (white_tex) {
					glBindTexture(GL_TEXTURE_2D, white_tex->tex_id);
				} else {
					glBindTexture(GL_TEXTURE_2D, 0);
				}
			}

			// Clamp to edge so unpadded point lights don't bleed across the canvas 
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

			if (GLES1_CONFIG->support_texture_env_combine) {
				GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
				GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
				GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
				GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);

				if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_PRIMARY_COLOR);
				} else {
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
				}
				GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);

				// Prevent alpha squaring during text and directional passes
				if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
				} else {
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
					GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
				}
				GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_bind_canvas_texture: TU1 alpha fallback combiners");
			} else {
				GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
			}

			float rgb_scale = 1.0f;
			if (state.using_light->energy > 2.0f) {
				rgb_scale = 4.0f;
			} else if (state.using_light->energy > 1.0f) {
				rgb_scale = 2.0f;
			}
			
			if (GLES1_CONFIG->support_texture_env_combine) {
				GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, rgb_scale);
				GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
			}

			if (max_units >= 3) {
				glActiveTexture(GL_TEXTURE0 + 2);
				glDisable(GL_TEXTURE_2D);
			}
			if (max_units >= 4) {
				glActiveTexture(GL_TEXTURE0 + 3);
				glDisable(GL_TEXTURE_2D);
			}
		}
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_bind_canvas_texture: apply normal combiners");

	// Specular Map
	if (max_units >= 5) {
		glActiveTexture(GL_TEXTURE0 + 4);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_bind_canvas_texture: glActiveTexture specular map");
		GLES1::Texture *specular_map = GLES1::TextureStorage::get_singleton()->get_texture(ct->specular);
		if (!specular_map) {
			GLES1::Texture *tex_spec = GLES1::TextureStorage::get_singleton()->get_texture(GLES1::TextureStorage::get_singleton()->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE));
			if (tex_spec) {
				glBindTexture(GL_TEXTURE_2D, tex_spec->tex_id);
			} else {
				glBindTexture(GL_TEXTURE_2D, 0);
			}
		} else {
			glBindTexture(GL_TEXTURE_2D, specular_map->tex_id);
			state.current_tex_is_rt = state.current_tex_is_rt || specular_map->render_target;
		}
		glDisable(GL_TEXTURE_2D);
	}

	// Reset Active Texture to 0 so we don't
	// accidentally draw geometry to the specular unit
	if (max_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_bind_canvas_texture: reset glActiveTexture 0");

	// Update State Tracker
	state.current_tex = p_texture;
	state.current_filter = filter;
	state.current_repeat = repeat;
}

void RasterizerCanvasGLES1::_set_canvas_uniforms() {
	if (state.shader_version.is_null()) {
		return;
	}

	// These rely on the generated canvas.glsl.gen.h Uniforms enum and version_set_uniform
	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::PROJECTION_MATRIX, state.uniforms.projection_matrix, state.shader_version, state.mode_variant, state.specialization);
	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::MODELVIEW_MATRIX, state.uniforms.modelview_matrix, state.shader_version, state.mode_variant, state.specialization);
	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::EXTRA_MATRIX, state.uniforms.extra_matrix, state.shader_version, state.mode_variant, state.specialization);
	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::FINAL_MODULATE, state.uniforms.final_modulate, state.shader_version, state.mode_variant, state.specialization);
	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::TIME, state.time, state.shader_version, state.mode_variant, state.specialization);

	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::FINAL_MODULATE, state.uniforms.final_modulate, state.shader_version, state.mode_variant, state.specialization);
	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::TIME, state.time, state.shader_version, state.mode_variant, state.specialization);

	if (state.using_light) {
		RendererCanvasRender::Light *light = state.using_light;
		if (light) {
			Color light_color = light->color * light->energy;
			state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_COLOR, light_color, state.shader_version, state.mode_variant, state.specialization);
			state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_OUTSIDE_ALPHA, 0.0f, state.shader_version, state.mode_variant, state.specialization);

			// Inject texture matrix projection manually
			GLint max_units = GLES1_CONFIG->max_texture_units;
			Transform2D canvas_modelview = state.uniforms.modelview_matrix * state.uniforms.extra_matrix;

			Transform2D light_matrix;
			if (light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
				light_matrix = Transform2D(); // Identity
			} else {
				light_matrix = light->light_shader_xform.affine_inverse();
			}

			if (max_units >= 2) {
				Transform2D final_light_matrix = light_matrix * canvas_modelview;
				GLfloat tex_matrix[16] = {};
				CanvasBatcher2D::_update_transform_2d_to_mat4(final_light_matrix, tex_matrix);

				glActiveTexture(GL_TEXTURE0 + 1);
				glMatrixMode(GL_TEXTURE);

				GLES1::Router::load_matrix(tex_matrix);

				glMatrixMode(GL_MODELVIEW);

				if (max_units >= 4 && state.normal_used) {
					glActiveTexture(GL_TEXTURE0 + 3);
					glMatrixMode(GL_TEXTURE);
					GLES1::Router::load_matrix(tex_matrix); // Light attenuation must follow the world shape
					glMatrixMode(GL_MODELVIEW);
				}
				glActiveTexture(GL_TEXTURE0);
			}

			if (light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
				Vector2 light_dir = light->xform_cache.columns[1].normalized();
				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_POS, -light_dir, state.shader_version, state.mode_variant, state.specialization);

				if (state.normal_used) {
					CanvasLight *cl = canvas_light_owner.get_or_null(light->light_internal);
					ERR_FAIL_NULL(cl);

					Transform2D item_inverse = canvas_modelview.affine_inverse();
					Vector2 local_light_dir = item_inverse.basis_xform(light_dir).normalized();

					// Ensure a tiny minimum baseline so flat sprites aren't completely invisible.
					float z_height = MAX((float)light->height, 0.1f);
					Vector3 l_dir = Vector3(-local_light_dir.x, -local_light_dir.y, z_height).normalized();

					uint8_t enc_x = (uint8_t)((l_dir.x * 0.5f + 0.5f) * 255.0f);
					uint8_t enc_y = (uint8_t)((l_dir.y * 0.5f + 0.5f) * 255.0f);
					uint8_t enc_z = (uint8_t)((l_dir.z * 0.5f + 0.5f) * 255.0f);

					if (cl->directional_pixel[0] != enc_x || cl->directional_pixel[1] != enc_y || cl->directional_pixel[2] != enc_z || cl->directional_tex_id == 0) {
						cl->last_light_dir = local_light_dir;

						cl->directional_pixel[0] = enc_x;
						cl->directional_pixel[1] = enc_y;
						cl->directional_pixel[2] = enc_z;
						cl->directional_pixel[3] = 255;

						if (cl->directional_tex_id != 0) {
							glActiveTexture(GL_TEXTURE0 + 1);
							glBindTexture(GL_TEXTURE_2D, cl->directional_tex_id);
							glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, cl->directional_pixel);
							GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_set_canvas_uniforms: update directional 1x1 texture");
							glActiveTexture(GL_TEXTURE0);
						}
					}
				}

				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_HEIGHT, light->height, state.shader_version, state.mode_variant, state.specialization);
			} else {
				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_MATRIX, light->light_shader_xform.affine_inverse(), state.shader_version, state.mode_variant, state.specialization);
				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_MATRIX_INVERSE, light->light_shader_xform, state.shader_version, state.mode_variant, state.specialization);

				Transform2D light_local = light->xform_cache.affine_inverse();
				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_LOCAL_MATRIX, light_local, state.shader_version, state.mode_variant, state.specialization);

				Vector2 light_pos = light->xform_cache.get_origin();
				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_POS, light_pos, state.shader_version, state.mode_variant, state.specialization);

				state.canvas_shader->version_set_uniform(CanvasShaderGLES1::LIGHT_HEIGHT, light->height, state.shader_version, state.mode_variant, state.specialization);
			}
		}
	}

	if (state.render_target != RID()) {
		GLES1::RenderTarget *rt = GLES1::TextureStorage::get_singleton()->get_render_target(state.render_target);
		if (rt) {
			Vector2 screen_pixel_size;
			screen_pixel_size.x = 1.0 / rt->size.width;
			screen_pixel_size.y = 1.0 / rt->size.height;
			state.canvas_shader->version_set_uniform(CanvasShaderGLES1::SCREEN_PIXEL_SIZE, screen_pixel_size, state.shader_version, state.mode_variant, state.specialization);
		}
	}

	if (state.using_skeleton) {
		state.canvas_shader->version_set_uniform(CanvasShaderGLES1::SKELETON_TRANSFORM, state.skeleton_transform, state.shader_version, state.mode_variant, state.specialization);
		state.canvas_shader->version_set_uniform(CanvasShaderGLES1::SKELETON_TRANSFORM_INVERSE, state.skeleton_transform_inverse, state.shader_version, state.mode_variant, state.specialization);
		state.canvas_shader->version_set_uniform(CanvasShaderGLES1::SKELETON_TEXTURE_SIZE, state.skeleton_texture_size, state.shader_version, state.mode_variant, state.specialization);
	}
}

void RasterizerCanvasGLES1::_setup_canvas_group_combiners() {
	if (!state.using_canvas_group || state.using_light != nullptr) {
		return;
	}

	GLES1::Config *config = GLES1::Config::get_singleton();
	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	if (!config || !texture_storage || config->max_texture_units < 2) {
		return;
	}

	GLES1::RenderTarget *rt = texture_storage->get_render_target(state.render_target);
	if (!rt || rt->backbuffer == 0 || rt->size.width <= 0 || rt->size.height <= 0) {
		return;
	}

	// Bind the populated backbuffer texture to TU1 and project item local vertex coordinates
	// into normalised [0, 1] screen UVs via the TU1 matrix so the owner shape masks the backbuffer.
	glActiveTexture(GL_TEXTURE0 + 1);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, rt->backbuffer);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_setup_canvas_group_combiners: bind backbuffer TU1");

	Transform2D canvas_modelview = state.uniforms.modelview_matrix * state.uniforms.extra_matrix;
	Transform2D to_screen_uv;
	float inv_w = 1.0f / MAX(1.0f, (float)rt->size.width);
	float inv_h = 1.0f / MAX(1.0f, (float)rt->size.height);

	// When backbuffer_fbo is used (FBO supported and not direct_to_screen), children were rendered
	// with positive y_scale into the backbuffer texture, so screen UVs are always bottom-up (0..1)
	// in local canvas coordinates regardless of whether the main RT has an override color texture.
	bool flip_v = (rt->backbuffer_fbo == 0) && (rt->direct_to_screen || rt->overridden.color.is_valid());
	if (flip_v) {
		to_screen_uv.columns[0] = Vector2(inv_w, 0.0f);
		to_screen_uv.columns[1] = Vector2(0.0f, -inv_h);
		to_screen_uv.columns[2] = Vector2(0.0f, 1.0f);
	} else {
		to_screen_uv.columns[0] = Vector2(inv_w, 0.0f);
		to_screen_uv.columns[1] = Vector2(0.0f, inv_h);
		to_screen_uv.columns[2] = Vector2(0.0f, 0.0f);
	}

	Transform2D tex_xform = to_screen_uv * canvas_modelview;
	GLfloat tex_mat[16] = {};
	CanvasBatcher2D::_update_transform_2d_to_mat4(tex_xform, tex_mat);

	glMatrixMode(GL_TEXTURE);
	GLES1::Router::load_matrix(tex_mat);
	glMatrixMode(GL_MODELVIEW);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_setup_canvas_group_combiners: glLoadMatrixf TU1");

	if (config->support_texture_env_combine) {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		if (state.canvas_group_mode == RS::CANVAS_GROUP_MODE_TRANSPARENT) {
			// Default CanvasGroup: multiply owner COLOR * backbuffer c
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);

			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
		} else {
			// CLIP_ONLY / CLIP_AND_DRAW: COLOR.rgb = backbuffer.rgb, COLOR.a = owner.a
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);

			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
		}
		
		if (GLES1_CONFIG->support_texture_env_combine) {
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
		}
	} else {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	}

	glActiveTexture(GL_TEXTURE0);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_setup_canvas_group_combiners: setup TU1");
}

void RasterizerCanvasGLES1::_cleanup_canvas_group_combiners() {
	if (!state.using_canvas_group) {
		return;
	}

	GLES1::Config *config = GLES1::Config::get_singleton();
	if (!config || config->max_texture_units < 2) {
		return;
	}

	glActiveTexture(GL_TEXTURE0 + 1);
	glMatrixMode(GL_TEXTURE);
	glLoadIdentity();
	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);

	glClientActiveTexture(GL_TEXTURE0 + 1);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glClientActiveTexture(GL_TEXTURE0);
	glActiveTexture(GL_TEXTURE0);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_cleanup_canvas_group_combiners: cleanup TU1");
}

void RasterizerCanvasGLES1::canvas_begin(RID p_to_render_target, bool p_to_backbuffer) {
	if (unlikely(is_context_lost())) {
		WARN_PRINT("VBO Context loss at canvas_begin. Rebuilding.");
		force_context_recovery();
	}
	batch_canvas_begin();

	state.render_target = p_to_render_target;
	state.specialization = 0;
	state.mode_variant = CanvasShaderGLES1::ShaderVariant::MODE_QUAD;
	state.shader_version = data.canvas_shader_default_version;

	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	ERR_FAIL_NULL(texture_storage);

	GLES1::RenderTarget *render_target = texture_storage->get_render_target(p_to_render_target);
	GLES1::Config *config = GLES1::Config::get_singleton();
	ERR_FAIL_NULL(config);

	if (render_target) {
		render_target->was_used = true;
	}

	// Determine a safe texture unit for the screen/backbuffer.
	// We prefer texture unit 3, but fallback to 1 (sacrificing normal maps) if limited to 2 units.
	GLenum screen_tex_unit = GL_TEXTURE0;
	if (config->max_texture_units >= 4) {
		screen_tex_unit = GL_TEXTURE3;
	} else if (config->max_texture_units >= 2) {
		screen_tex_unit = GL_TEXTURE1;
	}

	if (render_target && render_target->fbo != 0) {
		if (config->support_fbo && glIsFramebufferOES(render_target->fbo) == GL_FALSE) {
			print_verbose("GLES1: Dead FBO detected. Forcing recreation.");
			render_target->fbo = 0; 
			texture_storage->render_target_set_size(p_to_render_target, render_target->size.width, render_target->size.height, render_target->view_count);
		}
	}

	// Bind the correct Framebuffer
	if (p_to_backbuffer) {
		if (render_target && render_target->backbuffer_fbo == 0 && config->support_fbo) {
			texture_storage->check_backbuffer(render_target, true, false);
		}
		if (render_target && render_target->backbuffer_fbo != 0) {
			texture_storage->bind_framebuffer(render_target->backbuffer_fbo);
		} else {
			texture_storage->bind_framebuffer(render_target ? render_target->fbo : 0);
		}
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: bind backbuffer fbo");
		texture_storage->texture_bind_and_validate(
			texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE),
			screen_tex_unit,
			RS::CANVAS_ITEM_TEXTURE_FILTER_NEAREST,
			RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED
		);
	} else {
		texture_storage->bind_framebuffer(render_target ? render_target->fbo : 0);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: bind fbo");
		if (config->max_texture_units > 1) {
			glActiveTexture(screen_tex_unit);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: glActiveTexture screen_tex_unit");
		}
		if (render_target) {
			glBindTexture(GL_TEXTURE_2D, render_target->backbuffer);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: glBindTexture backbuffer");
		}
	}

	// Reset the active texture back to 0 immediately after,
	// otherwise, the very next draw call may accidentally bind
	// its diffuse texture to the screen texture unit.
	if (config->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}

	state.transparent_render = (render_target && render_target->is_transparent) || p_to_backbuffer;

	// Set blending and clear buffers if needed
	if (state.transparent_render) {
		if (config->support_blend_func_separate) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
	} else {
		if (config->support_blend_func_separate) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
	}

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: glColorMask clear");

	if (!p_to_backbuffer && render_target && render_target->clear_requested) {
		const Color &col = render_target->clear_color;
		GLES1::Router::clear_color(col.r, col.g, col.b, render_target->is_transparent ? col.a : 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: clear requested");
		render_target->clear_requested = false;
	}

	// Set Viewport dimensions
	Size2 render_target_size;
	if (render_target) {
		render_target_size = texture_storage->render_target_get_size(p_to_render_target);
	} else {
		render_target_size = DisplayServer::get_singleton()->window_get_size();
	}
	GLsizei vp_w = MAX(0, (int)render_target_size.x);
	GLsizei vp_h = MAX(0, (int)render_target_size.y);

	glViewport(0, 0, vp_w, vp_h);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin: glViewport");

	reset_canvas();

	// Bind the default white texture so untextured items draw correctly
	RID white_tex_rid = texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
	texture_storage->texture_bind_and_validate(
		white_tex_rid,
		GL_TEXTURE0,
		RS::CANVAS_ITEM_TEXTURE_FILTER_NEAREST,
		RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED
	);

	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	glDisableClientState(GL_COLOR_ARRAY);

	// Calculate Projection Matrix
	// Godot 4 seems to expect 3D transforms even in 2D.
	Transform3D canvas_transform;

	if (state.render_target != RID() && render_target) {
		render_target_size = render_target->size;
	} else {
		render_target_size = DisplayServer::get_singleton()->window_get_size();
	}

	// In Godot 4, the default Y-scale for OpenGL is positive 2.0 when rendering to FBOs.
	// We must flip it to -2.0 if we are rendering directly to the screen (no FBO support),
	// or if there is an overridden color texture (like XR).
	float y_scale = 2.0f;

	if (!p_to_backbuffer || !render_target || render_target->backbuffer_fbo == 0) {
		if (!render_target || render_target->direct_to_screen) {
			y_scale = -2.0f;
		} else if (state.render_target != RID()) {
			RID override_color = texture_storage->render_target_get_override_color(state.render_target);

			if (override_color.is_valid()) {
				y_scale = -2.0f;
			}
		}
	}

	float rt_w = MAX(1.0f, render_target_size.width);
	float rt_h = MAX(1.0f, render_target_size.height);

	const float cl_proj_scale = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? 256.0f : 1.0f;
	const float cl_pos_scale = 1.0f / cl_proj_scale;
	Transform3D translate(Basis(), Vector3(-(rt_w / 2.0f) * cl_pos_scale, -(rt_h / 2.0f) * cl_pos_scale, 0.0f));
	Transform3D scale(Basis().scaled(Vector3((2.0f * cl_proj_scale) / rt_w, (y_scale * cl_proj_scale) / rt_h, 1.0f)), Vector3());
	canvas_transform = scale * translate;

	state.uniforms.projection_matrix = canvas_transform;
	state.uniforms.final_modulate = Color(1, 1, 1, 1);
	state.uniforms.modelview_matrix = Transform2D();
	state.uniforms.extra_matrix = Transform2D();

	// Bind the shader before setting uniforms
	state.canvas_shader->version_bind_shader(data.canvas_shader_default_version, state.mode_variant, state.specialization);
	_set_canvas_uniforms();
}

void RasterizerCanvasGLES1::canvas_end() {
	batch_canvas_end();

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	glDisableClientState(GL_VERTEX_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_NORMAL_ARRAY);

	// Sterilize secondary TU leak
	GLint max_units = GLES1_CONFIG->max_texture_units;
	for (int i = 1; i < max_units; i++) {
		glActiveTexture(GL_TEXTURE0 + i);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		
		if (GLES1_CONFIG->support_texture_env_combine) {
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
		}
		glDisable(GL_TEXTURE_2D);
		glClientActiveTexture(GL_TEXTURE0 + i);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	}
	if (max_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}

	// The loop above only disables the TUs for slots 1
	// or above. This cleans it up for slot 0
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	
	if (GLES1_CONFIG->support_texture_env_combine) {
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
	}
	if (max_units > 1) {
		glClientActiveTexture(GL_TEXTURE0);
	}

	glDisable(GL_TEXTURE_2D);
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_end: disable states");

	Size2 render_target_size;
	if (state.render_target != RID()) {
		render_target_size = GLES1::TextureStorage::get_singleton()->render_target_get_size(state.render_target);
	} else {
		render_target_size = DisplayServer::get_singleton()->window_get_size();
	}
	GLsizei vp_w = MAX(0, (int)render_target_size.x);
	GLsizei vp_h = MAX(0, (int)render_target_size.y);

	glViewport(0, 0, vp_w, vp_h);
	glScissor(0, 0, vp_w, vp_h);
	glDisable(GL_SCISSOR_TEST);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_end: reset viewport/scissor");

	state.using_skeleton = false;
	state.using_ninepatch = false;
	state.using_light = nullptr;
}

void RasterizerCanvasGLES1::reset_canvas() {
	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	glDepthMask(GL_FALSE);
	glDepthFunc(GL_LESS);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_DITHER);
	glEnable(GL_BLEND);
	glDisable(GL_LIGHTING);
	glDisable(GL_ALPHA_TEST);
	glDisable(GL_TEXTURE_2D);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::reset_canvas: states");

	// Eradicate client state leakage
	glDisableClientState(GL_VERTEX_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_NORMAL_ARRAY);

	// Force sterilise secondary texture units
	// and their matrices
	GLint max_units = GLES1_CONFIG->max_texture_units;
	for (int i = 1; i < max_units; i++) {
		glActiveTexture(GL_TEXTURE0 + i);
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (GLES1_CONFIG->support_cubemap) {
			glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		}

		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		if (GLES1_CONFIG->support_texture_env_combine) {
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
		}

		glMatrixMode(GL_TEXTURE);
		glLoadIdentity();
		glMatrixMode(GL_MODELVIEW);

		glClientActiveTexture(GL_TEXTURE0 + i);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	}

	if (max_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}

	// The loop above only disables the ENVs for slots 1
	// or above. This cleans it up for slot 0.
	glMatrixMode(GL_TEXTURE);
	glLoadIdentity();
	glMatrixMode(GL_MODELVIEW);

	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	if (GLES1_CONFIG->support_texture_env_combine) {
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
	}
	if (max_units > 1) {
		glClientActiveTexture(GL_TEXTURE0);
	}
	glDisable(GL_TEXTURE_2D);
	if (GLES1_CONFIG->support_cubemap) {
		glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::reset_canvas: disable client states and matrices");

	if (state.transparent_render) {
		if (GLES1_CONFIG->support_blend_func_separate) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
	} else {
		if (GLES1_CONFIG->support_blend_func_separate) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::reset_canvas: blend func");

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::reset_canvas: unbind buffers");
	}

	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::reset_canvas: reset color");

	state.state_dirty = true;
}

void RasterizerCanvasGLES1::set_debug_redraw(bool p_enabled, double p_time, const Color &p_color) {
	if (p_enabled) {
		WARN_PRINT_ONCE("Debug CanvasItem Redraw is not available yet when using the GL Classic backend.");
	}
}

uint32_t RasterizerCanvasGLES1::get_pipeline_compilations(RS::PipelineSource p_source) {
	return 0;
}

void RasterizerCanvasGLES1::canvas_render_items(RID p_to_render_target, Item *p_item_list, const Color &p_modulate, Light *p_light_list, Light *p_directional_light_list, const Transform2D &p_canvas_transform, RS::CanvasItemTextureFilter p_default_filter, RS::CanvasItemTextureRepeat p_default_repeat, bool p_snap_2d_vertices_to_pixel, bool &r_sdf_used, RenderingMethod::RenderInfo *r_render_info) {
	// Cache the default texture filtering and repeat settings for this pass
	state.default_filter = p_default_filter;
	state.default_repeat = p_default_repeat;

	// Record the current render info for tracking
	current_render_info = r_render_info;

	// Begin the rendering
	batch_canvas_render_items_all(p_to_render_target, p_item_list, p_modulate, p_light_list, p_directional_light_list, p_canvas_transform);

	// Set it to null for the next run
	current_render_info = nullptr;
}

Color RasterizerCanvasGLES1::canvas_compute_light_modulate(const Color &p_modulate, const Light *p_light) const {
	if (!p_light) {
		return p_modulate;
	}
	const float energy = MAX(0.0f, p_light->energy);
	const float rgb_scale = (p_light->blend_mode == RS::CANVAS_LIGHT_BLEND_MODE_MIX) ? MIN(energy, 1.0f) : energy;
	return Color(
		p_light->color.r * rgb_scale,
		p_light->color.g * rgb_scale,
		p_light->color.b * rgb_scale,
		(p_light->blend_mode == RS::CANVAS_LIGHT_BLEND_MODE_MIX) ? CLAMP(p_light->color.a * energy, 0.0f, 1.0f) : 1.0f
	);
}

void RasterizerCanvasGLES1::canvas_render_items_begin(const Color &p_modulate, Light *p_light, const Transform2D &p_base_transform) {
	batch_canvas_render_items_begin(p_modulate, p_light, p_base_transform);
}

void RasterizerCanvasGLES1::canvas_begin_render_pass_state(Light *p_light) {
	// Ensure skeleton usage is off by default for the pass
	state.using_skeleton = false;

	// Reset texture state
	state.current_tex = RID();
	state.current_tex_is_rt = false;

	// Force baseline 2D state for the pass
	reset_canvas();

	state.using_light = p_light;
	state.using_shadow = false;

	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();

	if (p_light) {
		const bool support_subtract = GLES1_CONFIG->support_blend_subtract;
		const bool support_separate = GLES1_CONFIG->support_blend_func_separate;

		switch (p_light->blend_mode) {
			case RS::CANVAS_LIGHT_BLEND_MODE_ADD: {
				if (support_subtract) {
					glBlendEquationOES(GL_FUNC_ADD_OES);
				}
				if (support_separate) {
					glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
				} else {
					glBlendFunc(GL_SRC_ALPHA, GL_ONE);
				}
			} break;
			case RS::CANVAS_LIGHT_BLEND_MODE_SUB: {
				if (support_subtract) {
					glBlendEquationOES(GL_FUNC_REVERSE_SUBTRACT_OES);
					if (support_separate) {
						glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
					} else {
						glBlendFunc(GL_SRC_ALPHA, GL_ONE);
					}
				} else {
					glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);
				}
			} break;
			case RS::CANVAS_LIGHT_BLEND_MODE_MIX: {
				if (support_subtract) {
					glBlendEquationOES(GL_FUNC_ADD_OES);
				}
				if (support_separate) {
					glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
				} else {
					glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				}
			} break;
		}
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin_render_pass_state: light blend setup");

		// Shadow volume depth-buffer masking
		if (p_light->use_shadow) {
			CanvasLight *cl = canvas_light_owner.get_or_null(p_light->light_internal);
			if (cl && cl->shadow.enabled) {
				const bool is_dir = (p_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL);
				const Vector<float> &vols = is_dir ? cl->shadow.directional_shadow_volumes : cl->shadow.shadow_volumes;
				if (!vols.is_empty()) {
					state.using_shadow = true;

					glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
					glEnable(GL_DEPTH_TEST);
					glDepthMask(GL_TRUE);
					glDepthFunc(GL_ALWAYS);
					GLES1::Router::clear_depth(1.0f);
					glClear(GL_DEPTH_BUFFER_BIT);

					glMatrixMode(GL_PROJECTION);
					GLfloat proj_mat[16] = {};
					CanvasBatcher2D::_update_transform_to_mat4(state.uniforms.projection_matrix, proj_mat);
					GLES1::Router::load_matrix(proj_mat);

					glMatrixMode(GL_MODELVIEW);
					if (is_dir) {
						glLoadIdentity();
					} else {
						GLfloat mv_mat[16] = {};
						CanvasBatcher2D::_update_transform_2d_to_mat4(cl->shadow.light_to_world, mv_mat);
						if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
							mv_mat[12] *= CL_2D_POS_SCALE;
							mv_mat[13] *= CL_2D_POS_SCALE;
						}
						GLES1::Router::load_matrix(mv_mat);
					}

					if (GLES1_CONFIG->support_vbo) {
						glBindBuffer(GL_ARRAY_BUFFER, 0);
					}
					glEnableClientState(GL_VERTEX_ARRAY);
					glDisableClientState(GL_TEXTURE_COORD_ARRAY);
					glDisableClientState(GL_COLOR_ARRAY);
					glDisable(GL_TEXTURE_2D);

					const uint32_t vert_count = vols.size() / 2;
					if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
						LocalVector<GLES1::GLfixed_t> vols_x;
						vols_x.resize(vols.size());
						_convert_floats_to_fixed(vols.ptr(), vols_x.ptr(), vols.size(), CL_2D_POS_SCALE);
						glVertexPointer(2, GL_FIXED, 0, vols_x.ptr());
						glDrawArrays(GL_TRIANGLES, 0, vert_count);
					} else {
						glVertexPointer(2, GL_FLOAT, 0, vols.ptr());
						glDrawArrays(GL_TRIANGLES, 0, vert_count);
					}
					glDisableClientState(GL_VERTEX_ARRAY);

					// Restore color writes and lock depth test so lit fragments inside shadow volumes fail
					glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

					// Base geometry does not write depth
					glDepthMask(GL_FALSE);

					// Geometry depth must be less than buffer depth
					glDepthFunc(GL_LESS);
					GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin_render_pass_state: shadow volume pass");
				}
			}
		}
	}

	// Bind default white texture to texture unit 0
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	RID white_tex_rid = texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
	GLES1::Texture *tex_white = texture_storage->get_texture(white_tex_rid);
	if (tex_white) {
		glBindTexture(GL_TEXTURE_2D, tex_white->tex_id);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::canvas_begin_render_pass_state: bind GL_TEXTURE0/GL_TEXTURE_2D");
}

void RasterizerCanvasGLES1::canvas_end_render_pass_state(bool p_time_used) {
	if (state.using_shadow) {
		glDisable(GL_DEPTH_TEST);
		glDepthMask(GL_FALSE);
		glDepthFunc(GL_LESS);
		state.using_shadow = false;
	}

	if (p_time_used) {
		RenderingServerDefault::redraw_request();
	}
}

GLES1::CanvasMaterialData *RasterizerCanvasGLES1::canvas_resolve_item_material(Item *p_item, bool p_allow_screen_copy, bool &r_time_used, Item *&r_current_clip, bool &r_reclip) {
	if (!p_item) {
		return nullptr;
	}

	RID material_rid = p_item->material;
	if (p_item->use_canvas_group && material_rid.is_null() && p_item->canvas_group != nullptr) {
		if (p_item->canvas_group->mode == RS::CANVAS_GROUP_MODE_TRANSPARENT) {
			material_rid = default_canvas_group_material;
		} else {
			material_rid = default_clip_children_material;
		}
	}

	if (!material_rid.is_valid()) {
		return nullptr;
	}

	GLES1::Material *material = GLES1::MaterialStorage::get_singleton()->get_material(material_rid);
	if (!material || !material->data) {
		return nullptr;
	}

	GLES1::CanvasMaterialData *mat_data = static_cast<GLES1::CanvasMaterialData *>(material->data);
	GLES1::CanvasShaderData *shader_data = mat_data->shader_data;
	if (shader_data) {
		if (shader_data->uses_time) {
			r_time_used = true;
		}
		if (p_allow_screen_copy && shader_data->uses_screen_texture) {
			if (r_current_clip) {
				disable_scissor();
				r_current_clip = nullptr;
				r_reclip = true;
			}
			GLES1::TextureStorage::get_singleton()->render_target_copy_to_back_buffer(state.render_target, Rect2i(), shader_data->uses_screen_texture_mipmaps);
		}
	}
	return mat_data;
}

void RasterizerCanvasGLES1::canvas_prepare_legacy_item_skeleton(Item *p_item, const Transform2D &p_base_transform) {
	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();
	if (p_item->skeleton.is_valid()) {
		const Item::Command *c = p_item->first_command;
		while (c) {
			if (c->type == Item::Command::TYPE_MESH) {
				const Item::CommandMesh *cm = static_cast<const Item::CommandMesh *>(c);
				Transform2D canvas_transform_inverse = p_base_transform.affine_inverse();
				if (cm->mesh_instance.is_valid()) {
					mesh_storage->mesh_instance_check_for_update(cm->mesh_instance);
					mesh_storage->mesh_instance_set_canvas_item_transform(
						cm->mesh_instance,
						canvas_transform_inverse * p_item->final_transform
					);
				}
			}
			c = c->next;
		}

		if (mesh_storage->owns_skeleton(p_item->skeleton)) {
			GLES1::Skeleton *skeleton = mesh_storage->get_skeleton(p_item->skeleton);
			if (skeleton && skeleton->use_2d) {
				mesh_storage->update_mesh_instances();
			}
		}
	}

	state.using_skeleton = false;
	if (state.specialization & CanvasShaderGLES1::USE_SKELETON) {
		state.specialization &= ~CanvasShaderGLES1::USE_SKELETON;
	}
}

void RasterizerCanvasGLES1::canvas_render_items_implementation(Item *p_item_list, int p_z, const Color &p_modulate, Light *p_light, const Transform2D &p_base_transform) {
	batch_canvas_render_items_implementation(p_item_list, p_z, p_modulate, p_light, p_base_transform);
}

void RasterizerCanvasGLES1::canvas_render_items_internal(Item *p_item_list, int p_z, const Color &p_modulate, Light *p_light, const Transform2D &p_base_transform) {
	batch_canvas_render_items(p_item_list, p_z, p_modulate, p_light, p_base_transform);
}

void RasterizerCanvasGLES1::canvas_render_items_end() {
	batch_canvas_render_items_end();
}

void RasterizerCanvasGLES1::enable_scissor(int p_x, int p_y, int p_width, int p_height) const {
	glEnable(GL_SCISSOR_TEST);

	float matrix_y_scale = state.uniforms.projection_matrix.basis[1][1];
	if (matrix_y_scale < 0.0f) {
		// Negative Y scale means top-down rendering (Screen/XR/FBO Fallback).
		// We derive the viewport height from the projection matrix Y scale
		// (matrix_y_scale = -2.0 * cl_proj_scale / window_h  =>  window_h = -2.0 * cl_proj_scale / matrix_y_scale)
		const float cl_proj_scale = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? 256.0f : 1.0f;
		int window_h = Math::round((-2.0f * cl_proj_scale) / matrix_y_scale);
		int flipped_y = window_h - (p_y + p_height);
		glScissor(p_x, flipped_y, p_width, p_height);
	} else {
		glScissor(p_x, p_y, p_width, p_height);
	}

	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::enable_scissor: glScissor");
}

void RasterizerCanvasGLES1::disable_scissor() const {
	glDisable(GL_SCISSOR_TEST);
}

bool RasterizerCanvasGLES1::_batch_render_generic(const Batch &p_batch, GLES1::CanvasMaterialData *p_material) {
	ERR_FAIL_COND_V(p_batch.num_commands <= 0, false);

	const bool use_light_angles = bdata.use_light_angles;
	const bool use_modulate = bdata.use_modulate;
	const bool use_large_verts = bdata.use_large_verts;
	const bool colored_verts = (
		bdata.use_colored_vertices ||
		use_light_angles ||
		use_modulate ||
		use_large_verts
	);

	int sizeof_vert = 0;

	switch (bdata.fvf) {
		case BatcherEnums::FVF_UNBATCHED:
			return true;
		case BatcherEnums::FVF_REGULAR:
			sizeof_vert = sizeof(BatchVertex);
			break;
		case BatcherEnums::FVF_COLOR:
			sizeof_vert = sizeof(BatchVertexColored);
			break;
		case BatcherEnums::FVF_LIGHT_ANGLE:
			sizeof_vert = sizeof(BatchVertexLightAngled);
			break;
		case BatcherEnums::FVF_MODULATED:
			sizeof_vert = sizeof(BatchVertexModulated);
			break;
		case BatcherEnums::FVF_LARGE:
			sizeof_vert = sizeof(BatchVertexLarge);
			break;
		default:
			break;
	}

	ERR_FAIL_COND_V_MSG(sizeof_vert == 0, false, "GLES1 batcher: Invalid FVF format size! Aborting draw");
	_set_texture_rect_mode(false, use_light_angles, use_modulate, use_large_verts);

	const BatchTex &tex = bdata.batch_textures[p_batch.batch_texture_id];

	if (tex.tile_mode == BatchTex::TILE_FORCE_REPEAT) {
		state.specialization |= CanvasShaderGLES1::USE_FORCE_REPEAT;
	}

	bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

	// Determine Texture Filter and Repeat from the Batch FVF flags
	RS::CanvasItemTextureRepeat repeat = state.default_repeat;
	if (p_batch.item && p_batch.item->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
		repeat = p_batch.item->texture_repeat;
	}
	if (tex.tile_mode != BatchTex::TILE_OFF) {
		repeat = RS::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED;
	}

	RS::CanvasItemTextureFilter filter = state.default_filter;
	if (p_batch.item && p_batch.item->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
		filter = p_batch.item->texture_filter;
	}

	_bind_canvas_texture(tex.RID_texture, filter, repeat);
	glEnable(GL_TEXTURE_2D);

	_set_canvas_uniforms();

	bool procedural_mat = is_procedural_material(p_material);
	if ((rebind && p_material) || procedural_mat) {
		p_material->bind_uniforms();
		if (procedural_mat) {
			state.state_dirty = true;
		}
	}

	bool use_vbo = (
		!bdata.use_client_memory_fallback &&
		bdata.gl_vertex_buffer != 0 &&
		bdata.gl_index_buffer != 0
	);

	if (use_vbo) {
		// Bind the massive dynamic buffer
		glBindBuffer(GL_ARRAY_BUFFER, bdata.gl_vertex_buffer);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bdata.gl_index_buffer);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::batch_render_generic: bind VBO/IBO");
	} else {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::batch_render_generic: bind VBO/IBO");
		}
	}

	uint64_t pointer_offset = p_batch.first_vert * sizeof_vert;
	const void *base_ptr = nullptr;

	if (!use_vbo) {
		if (bdata.fvf == BatcherEnums::FVF_UNBATCHED || bdata.fvf == BatcherEnums::FVF_REGULAR) {
			base_ptr = (const void *)bdata.vertices.get_data();
		} else {
			base_ptr = (const void *)bdata.unit_vertices.get_data();
		}
		ERR_FAIL_NULL_V(base_ptr, false);
		pointer_offset += (uintptr_t)base_ptr;
	}

	const GLenum coord_type = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? GL_FIXED : GL_FLOAT;
	if (!use_vbo && GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
		// When VBO upload was bypassed (client-memory path), convert this batch's slice in-place.
		const uint32_t vert_count = (
			p_batch.type == BatcherEnums::BT_RECT
		) ? (p_batch.num_commands * 4) : p_batch.num_commands;
		_convert_2d_batch_verts_to_fixed(reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(pointer_offset)), vert_count, sizeof_vert);
	}

	const void *pos_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(pointer_offset + offsetof(BatchVertex, pos)));
	const void *uv_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(pointer_offset + offsetof(BatchVertex, uv)));

	glEnableClientState(GL_VERTEX_ARRAY);
	glVertexPointer(2, coord_type, sizeof_vert, pos_ptr);

	if (GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE0);
	}
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glTexCoordPointer(2, coord_type, sizeof_vert, uv_ptr);

	if (state.using_light) {
		const GLint max_units = GLES1_CONFIG->max_texture_units;
		if (state.normal_used && max_units >= 4) {
			if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, uv_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, uv_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 3);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, uv_ptr);
			} else {
				glClientActiveTexture(GL_TEXTURE0 + 1);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, pos_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, uv_ptr);

				glClientActiveTexture(GL_TEXTURE0 + 3);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, pos_ptr);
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
				glTexCoordPointer(2, coord_type, sizeof_vert, pos_ptr);
			}
			if (state.using_shadow && max_units >= 3) {
				glClientActiveTexture(GL_TEXTURE0 + 2);
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				glTexCoordPointer(2, coord_type, sizeof_vert, pos_ptr);
			}
		}

		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::batch_render_generic: light texcoord pointer projection");
	} else {
		const GLint max_units = GLES1_CONFIG->max_texture_units;
		for (int i = 1; i < max_units; i++) {
			glClientActiveTexture(GL_TEXTURE0 + i);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}

		if (max_units > 1) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	}

	if (procedural_mat) {
		glDisableClientState(GL_COLOR_ARRAY);
	} else if (!colored_verts) {
		glDisableClientState(GL_COLOR_ARRAY);
		GLES1::Router::color4(
			p_batch.color.r / 255.0f,
			p_batch.color.g / 255.0f,
			p_batch.color.b / 255.0f,
			p_batch.color.a / 255.0f
		);
	} else {
		glEnableClientState(GL_COLOR_ARRAY);
		glColorPointer(4, GL_UNSIGNED_BYTE, sizeof_vert, (const void *)(uintptr_t)(pointer_offset + offsetof(BatchVertexColored, col)));
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::batch_render_generic: setup client states");

	state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);

	bool draw_ok = true;
	switch (p_batch.type) {
		case BatcherEnums::BT_RECT: {
			int num_elements = p_batch.num_commands * 6;
			if (use_vbo) {
				glDrawElements(GL_TRIANGLES, num_elements, GL_UNSIGNED_SHORT, nullptr);
				if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
					GLES1::Utilities::get_singleton()->vram_gov_report_oom(0, bdata.vertex_buffer_size_bytes);
				}
			} else {
				if (unlikely(num_elements > bdata.fallback_indices.size() || !bdata.fallback_indices.get_data())) {
					draw_ok = false;
					break;
				}
				glDrawElements(GL_TRIANGLES, num_elements, GL_UNSIGNED_SHORT, bdata.fallback_indices.get_data());
			}
			record_render_info(GL_TRIANGLES, num_elements);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_batch_render_generic: glDrawElements (BT_RECT)");
		} break;
		case BatcherEnums::BT_POLY: {
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			}
			int num_elements = p_batch.num_commands;
			glDrawArrays(GL_TRIANGLES, 0, num_elements);
			if (use_vbo && unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
				GLES1::Utilities::get_singleton()->vram_gov_report_oom(0, bdata.vertex_buffer_size_bytes);
			}
			record_render_info(GL_TRIANGLES, num_elements);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::_batch_render_generic: glDrawArrays (BT_POLY)");
		} break;
		default:
			break;
	}

	// Cleanup
	if (tex.tile_mode == BatchTex::TILE_FORCE_REPEAT) {
		state.specialization &= ~(CanvasShaderGLES1::USE_FORCE_REPEAT);
	}

	glDisableClientState(GL_VERTEX_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisable(GL_TEXTURE_2D);

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	// Restore baseline color if the vertex array or
	// material override, or a procedural material messed it up
	if (colored_verts || procedural_mat) {
		GLES1::Router::color4(
			state.uniforms.final_modulate.r,
			state.uniforms.final_modulate.g,
			state.uniforms.final_modulate.b,
			state.uniforms.final_modulate.a
		);
	}
	GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::batch_render_generic: cleanup");
	return draw_ok;
}

bool RasterizerCanvasGLES1::render_batches(Item::Command *const *p_commands, Item *p_current_clip, bool &r_reclip, GLES1::CanvasMaterialData *p_material) {
	int num_batches = bdata.batches.size();
	bool skipping = false;
	Transform2D base_extra = state.uniforms.extra_matrix;

	// Extract and apply the CanvasItemMaterial blend mode
	bool transparent_rt = false;
	if (state.render_target != RID()) {
		GLES1::RenderTarget *rt = GLES1::TextureStorage::get_singleton()->get_render_target(state.render_target);
		if (rt && rt->is_transparent) {
			transparent_rt = true;
		}
	} else {
		transparent_rt = true; // Backbuffer
	}

	GLES1::CanvasShaderData::BlendMode blend_mode = GLES1::CanvasShaderData::BLEND_MODE_MIX;
	if (p_material && p_material->shader_data) {
		blend_mode = p_material->shader_data->blend_mode;
	}

	// Blend modes
	if (!state.using_light) {
		set_gl_blend_mode(blend_mode, transparent_rt);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: set_gl_blend_mode");
	}

	for (int batch_num = 0; batch_num < num_batches; batch_num++) {
		const Batch &batch = bdata.batches[batch_num];

		// Reset specialization
		state.specialization = 0;
		state.mode_variant = CanvasShaderGLES1::ShaderVariant::MODE_QUAD;
		state.shader_version = data.canvas_shader_default_version;

		if (state.using_skeleton) {
			state.specialization |= CanvasShaderGLES1::USE_SKELETON;
		}

		if (state.using_light) {
			state.specialization |= CanvasShaderGLES1::USE_LIGHTING;

			if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
				state.specialization |= CanvasShaderGLES1::USE_DIRECTIONAL_LIGHT;
			}

#if defined(DEBUG_ENABLED) || defined(TOOLS_ENABLED)
			if (state.using_shadow) {
				switch (state.using_light->shadow_filter) {
					case RS::CANVAS_LIGHT_FILTER_PCF13:
					case RS::CANVAS_LIGHT_FILTER_PCF5:
					case RS::CANVAS_LIGHT_FILTER_MAX:
						WARN_PRINT_ONCE_ED("Shadow filters for lights other than None (Fast) are not supported in the Classic renderer.");
					break;
					default:
						break;
				}
			}
#endif
		}

		if (p_material && p_material->shader_data) {
			if (p_material->shader_data->version.is_valid() && p_material->shader_data->valid) {
				state.shader_version = p_material->shader_data->version;
			} else {
				state.shader_version = state.canvas_shader->default_version;
			}
		}

		switch (batch.type) {
			case BatcherEnums::BT_DEFAULT: {
				Transform2D prev_matrix = state.uniforms.modelview_matrix;
				Color prev_modulate = state.uniforms.final_modulate;

				bool prev_using_skeleton = state.using_skeleton;
				GLES1::Skeleton *skeleton = nullptr;

				if (
					batch.item &&
					batch.item->skeleton.is_valid() &&
					GLES1::MeshStorage::get_singleton()->owns_skeleton(batch.item->skeleton)
				) {
					skeleton = GLES1::MeshStorage::get_singleton()->get_skeleton(batch.item->skeleton);
					if (skeleton && skeleton->use_2d) {
						// CPU skinning is used
					} else {
						skeleton = nullptr;
					}
				}

				state.using_skeleton = false;
				state.specialization &= ~CanvasShaderGLES1::USE_SKELETON;

				if (batch.item) {
					state.uniforms.modelview_matrix = batch.item->final_transform;
					state.uniforms.final_modulate = batch.item->final_modulate * _render_item_state.item_group_modulate;
					state.uniforms.extra_matrix = Transform2D();
					state.using_canvas_group = batch.item->use_canvas_group && batch.item->canvas_group != nullptr;
					state.canvas_group_mode = state.using_canvas_group ? batch.item->canvas_group->mode : RS::CANVAS_GROUP_MODE_DISABLED;
				} else {
					state.uniforms.modelview_matrix = _render_item_state.item_group_base_transform;
					state.uniforms.final_modulate = _render_item_state.item_group_modulate;
					state.uniforms.extra_matrix = Transform2D();
					state.using_canvas_group = false;
					state.canvas_group_mode = RS::CANVAS_GROUP_MODE_DISABLED;
				}

				Item::Command *command = batch.first_command;
				for (uint32_t i = 0; i < batch.num_commands && command != nullptr; i++, command = command->next) {
					if (skipping && command->type != Item::Command::TYPE_ANIMATION_SLICE) {
						command = command->next;
						continue;
					}

					switch (command->type) {
						case Item::Command::TYPE_RECT: {
							Item::CommandRect *r = static_cast<Item::CommandRect *>(command);

							// Clean state
							// (so that rubbish/garbage doesn't ruin stuff later)
							glDisableClientState(GL_COLOR_ARRAY);
							glDisableClientState(GL_TEXTURE_COORD_ARRAY);

							// Texture binding
							RS::CanvasItemTextureRepeat repeat = state.default_repeat;
							if (batch.item && batch.item->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = batch.item->texture_repeat;
							} else if (p_current_clip && p_current_clip->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = p_current_clip->texture_repeat;
							}

							if (r->flags & CANVAS_RECT_TILE) {
								repeat = RS::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED;
							}

							// Texture filtering
							RS::CanvasItemTextureFilter filter = state.default_filter;
							if (batch.item && batch.item->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = batch.item->texture_filter;
							} else if (p_current_clip && p_current_clip->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = p_current_clip->texture_filter;
							}

							_bind_canvas_texture(r->texture, filter, repeat);

							// Shader setup
							_set_texture_rect_mode(true);

							bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

							// Must be called every single draw in immediate mode to update the matrices.
							_set_canvas_uniforms();

							// Get the color now after the uniforms to not
							// overwrite it
							Color combined_color = r->modulate * state.uniforms.final_modulate;
							GLES1::Router::color4(combined_color.r, combined_color.g, combined_color.b, combined_color.a);

							bool procedural_mat = is_procedural_material(p_material);
							if ((rebind && p_material) || procedural_mat) {
								p_material->bind_uniforms();
								if (procedural_mat) {
									state.state_dirty = true;
								}
							}
							_setup_canvas_group_combiners();

							// Bind the default quad buffer
							_bind_quad_buffer();

							// Calculate rects
							Rect2 src_rect;
							Rect2 dst_rect;
							CanvasBatcher2D::_resolve_rect_draw_coords(r->rect, r->source, r->flags, state.texpixel_size, true, false, src_rect, dst_rect);

							// Push uniforms now
							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);

							// Protect stack
							glMatrixMode(GL_MODELVIEW);
							glPushMatrix();
							glMatrixMode(GL_TEXTURE);
							glPushMatrix();

							if (state.using_light) {
								GLint max_units = GLES1_CONFIG->max_texture_units;
								if (max_units >= 2) {
									glActiveTexture(GL_TEXTURE0 + 1);
									glMatrixMode(GL_TEXTURE);
									glPushMatrix();
									GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
									GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
									if (dst_rect.size.x < 0) {
										GLES1::Router::mult_matrix(TRANSPOSE);
									}
									glActiveTexture(GL_TEXTURE0);
								}
								if (state.normal_used && max_units >= 4) {
									glActiveTexture(GL_TEXTURE0 + 3);
									glMatrixMode(GL_TEXTURE);
									glPushMatrix();
									GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
									GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
									if (dst_rect.size.x < 0) {
										GLES1::Router::mult_matrix(TRANSPOSE);
									}
									glActiveTexture(GL_TEXTURE0);
								} else if (state.using_shadow && max_units >= 3) {
									glActiveTexture(GL_TEXTURE0 + 2);
									glMatrixMode(GL_TEXTURE);
									glPushMatrix();
									GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
									GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
									if (dst_rect.size.x < 0) {
										GLES1::Router::mult_matrix(TRANSPOSE);
									}
									glActiveTexture(GL_TEXTURE0);
								}
								glMatrixMode(GL_TEXTURE); // return to GL_TEXTURE0 matrix mode expectation
							} else if (state.using_canvas_group && GLES1_CONFIG->max_texture_units >= 2) {
								glActiveTexture(GL_TEXTURE0 + 1);
								glMatrixMode(GL_TEXTURE);
								glPushMatrix();
								GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
								GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
								if (dst_rect.size.x < 0) {
									GLES1::Router::mult_matrix(TRANSPOSE);
								}
								glActiveTexture(GL_TEXTURE0);
								glMatrixMode(GL_TEXTURE);
							}

							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::DST_RECT, Color(dst_rect.position.x, dst_rect.position.y, dst_rect.size.x, dst_rect.size.y), state.shader_version, state.mode_variant, state.specialization);
							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::SRC_RECT, Color(src_rect.position.x, src_rect.position.y, src_rect.size.x, src_rect.size.y), state.shader_version, state.mode_variant, state.specialization);

							glEnable(GL_TEXTURE_2D);
							glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
							record_render_info(GL_TRIANGLE_FAN, 2);
							GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_RECT glDrawArrays");

							// Cleanup and restore
							if (state.using_light) {
								GLint max_units = GLES1_CONFIG->max_texture_units;
								if (max_units >= 2) {
									glActiveTexture(GL_TEXTURE0 + 1);
									glMatrixMode(GL_TEXTURE);
									glPopMatrix();
									glActiveTexture(GL_TEXTURE0);
								}
								if (state.normal_used && max_units >= 4) {
									glActiveTexture(GL_TEXTURE0 + 3);
									glMatrixMode(GL_TEXTURE);
									glPopMatrix();
									glActiveTexture(GL_TEXTURE0);
								} else if (state.using_shadow && max_units >= 3) {
									glActiveTexture(GL_TEXTURE0 + 2);
									glMatrixMode(GL_TEXTURE);
									glPopMatrix();
									glActiveTexture(GL_TEXTURE0);
								}
								glMatrixMode(GL_TEXTURE);
							}

							if (!state.using_light && state.using_canvas_group && GLES1_CONFIG->max_texture_units >= 2) {
								glActiveTexture(GL_TEXTURE0 + 1);
								glMatrixMode(GL_TEXTURE);
								glPopMatrix();
								glActiveTexture(GL_TEXTURE0);
							}
							_cleanup_canvas_group_combiners();

							glMatrixMode(GL_TEXTURE);
							glPopMatrix();
							glMatrixMode(GL_MODELVIEW);
							glPopMatrix();
							GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_RECT glPopMatrix");

							if (GLES1_CONFIG->support_vbo) {
								glBindBuffer(GL_ARRAY_BUFFER, 0);
							}
							glDisableClientState(GL_VERTEX_ARRAY);
							glDisableClientState(GL_TEXTURE_COORD_ARRAY);
							glDisable(GL_TEXTURE_2D);
							
							state.specialization &= ~(CanvasShaderGLES1::USE_FORCE_REPEAT);
						} break;

						case Item::Command::TYPE_MULTIRECT: {
							Item::CommandMultiRect *mr = static_cast<Item::CommandMultiRect *>(command);

							// Clean state
							// (so that rubbish/garbage doesn't ruin stuff later)
							glDisableClientState(GL_COLOR_ARRAY);
							glDisableClientState(GL_TEXTURE_COORD_ARRAY);

							// Texture binding
							RS::CanvasItemTextureRepeat repeat = state.default_repeat;
							if (batch.item && batch.item->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = batch.item->texture_repeat;
							} else if (p_current_clip && p_current_clip->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = p_current_clip->texture_repeat;
							}

							if (mr->flags & CANVAS_RECT_TILE) {
								repeat = RS::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED;
							}

							// Texture filtering
							RS::CanvasItemTextureFilter filter = state.default_filter;
							if (batch.item && batch.item->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = batch.item->texture_filter;
							} else if (p_current_clip && p_current_clip->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = p_current_clip->texture_filter;
							}

							_bind_canvas_texture(mr->texture, filter, repeat);

							// Shader setup
							_set_texture_rect_mode(true);

							bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

							// Must be called every single draw in immediate mode to update the matrices.
							_set_canvas_uniforms();

							if (rebind && p_material) {
								p_material->bind_uniforms();
							}

							// Get the color now after the uniforms to not overwrite it
							Color combined_color = mr->modulate * state.uniforms.final_modulate;
							GLES1::Router::color4(combined_color.r, combined_color.g, combined_color.b, combined_color.a);

							// Bind the default quad buffer
							_bind_quad_buffer();

							// Push constant uniforms
							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);

							bool valid_tex = mr->texture != RID();

							glEnable(GL_TEXTURE_2D);

							for (int ii = 0; ii < mr->rects.size(); ii++) {
								Rect2 src_rect;
								Rect2 dst_rect;
								CanvasBatcher2D::_resolve_rect_draw_coords(mr->rects[ii], valid_tex ? mr->sources[ii] : Rect2(), mr->flags, state.texpixel_size, valid_tex, false, src_rect, dst_rect);

								// Protect stack
								glMatrixMode(GL_MODELVIEW);
								glPushMatrix();
								glMatrixMode(GL_TEXTURE);
								glPushMatrix();

								if (state.using_light) {
									GLint max_units = GLES1_CONFIG->max_texture_units;
									if (max_units >= 2) {
										glActiveTexture(GL_TEXTURE0 + 1);
										glMatrixMode(GL_TEXTURE);
										glPushMatrix();
										GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
										GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
										if (dst_rect.size.x < 0) {
											GLES1::Router::mult_matrix(TRANSPOSE);
										}
										glActiveTexture(GL_TEXTURE0);
									}
									if (state.normal_used && max_units >= 4) {
										glActiveTexture(GL_TEXTURE0 + 3);
										glMatrixMode(GL_TEXTURE);
										glPushMatrix();
										GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
										GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
										if (dst_rect.size.x < 0) {
											GLES1::Router::mult_matrix(TRANSPOSE);
										}
										glActiveTexture(GL_TEXTURE0);
									} else if (state.using_shadow && max_units >= 3) {
										glActiveTexture(GL_TEXTURE0 + 2);
										glMatrixMode(GL_TEXTURE);
										glPushMatrix();
										GLES1::Router::translate(dst_rect.position.x, dst_rect.position.y, 0.0f);
										GLES1::Router::scale(Math::abs(dst_rect.size.x), Math::abs(dst_rect.size.y), 1.0f);
										if (dst_rect.size.x < 0) {
											GLES1::Router::mult_matrix(TRANSPOSE);
										}
										glActiveTexture(GL_TEXTURE0);
									}
									glMatrixMode(GL_TEXTURE); // return to GL_TEXTURE0 matrix mode expectation
								}

								state.canvas_shader->version_set_uniform(CanvasShaderGLES1::DST_RECT, Color(dst_rect.position.x, dst_rect.position.y, dst_rect.size.x, dst_rect.size.y), state.shader_version, state.mode_variant, state.specialization);
								state.canvas_shader->version_set_uniform(CanvasShaderGLES1::SRC_RECT, Color(src_rect.position.x, src_rect.position.y, src_rect.size.x, src_rect.size.y), state.shader_version, state.mode_variant, state.specialization);

								glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
								record_render_info(GL_TRIANGLE_FAN, 2);

								// Cleanup and restore per rect
								if (state.using_light) {
									GLint max_units = GLES1_CONFIG->max_texture_units;
									if (max_units >= 2) {
										glActiveTexture(GL_TEXTURE0 + 1);
										glMatrixMode(GL_TEXTURE);
										glPopMatrix();
										glActiveTexture(GL_TEXTURE0);
									}
									if (state.normal_used && max_units >= 4) {
										glActiveTexture(GL_TEXTURE0 + 3);
										glMatrixMode(GL_TEXTURE);
										glPopMatrix();
										glActiveTexture(GL_TEXTURE0);
									} else if (state.using_shadow && max_units >= 3) {
										glActiveTexture(GL_TEXTURE0 + 2);
										glMatrixMode(GL_TEXTURE);
										glPopMatrix();
										glActiveTexture(GL_TEXTURE0);
									}
									glMatrixMode(GL_TEXTURE);
								}

								glMatrixMode(GL_TEXTURE);
								glPopMatrix();
								glMatrixMode(GL_MODELVIEW);
								glPopMatrix();
							}

							GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIRECT glDrawArrays");

							// Cleanup
							if (GLES1_CONFIG->support_vbo) {
								glBindBuffer(GL_ARRAY_BUFFER, 0);
							}
							glDisableClientState(GL_VERTEX_ARRAY);
							glDisableClientState(GL_TEXTURE_COORD_ARRAY);
							glDisable(GL_TEXTURE_2D);

							state.specialization &= ~(CanvasShaderGLES1::USE_FORCE_REPEAT);
						} break;

						case Item::Command::TYPE_NINEPATCH: {
							Item::CommandNinePatch *np = static_cast<Item::CommandNinePatch *>(command);
							_set_texture_rect_mode(false);

							bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

							glDisableClientState(GL_COLOR_ARRAY);
							Color combined_color = np->color * state.uniforms.final_modulate;
							GLES1::Router::color4(combined_color.r, combined_color.g, combined_color.b, combined_color.a);

							RS::CanvasItemTextureRepeat repeat = state.default_repeat;
							if (batch.item && batch.item->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = batch.item->texture_repeat;
							} else if (p_current_clip && p_current_clip->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = p_current_clip->texture_repeat;
							}

							RS::CanvasItemTextureFilter filter = state.default_filter;
							if (batch.item && batch.item->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = batch.item->texture_filter;
							} else if (p_current_clip && p_current_clip->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = p_current_clip->texture_filter;
							}

							_bind_canvas_texture(np->texture, filter, repeat);

							_set_canvas_uniforms();

							if (state.texpixel_size == Size2(0.0, 0.0)) {
								continue;
							}

							if (rebind && p_material) {
								p_material->bind_uniforms();
							}
							_setup_canvas_group_combiners();
							glEnable(GL_TEXTURE_2D);

							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);

							const GLenum coord_type = RasterizerGLES1::is_cl() ? GL_FIXED : GL_FLOAT;
							constexpr GLsizei NP_STRIDE = 4 * sizeof(float);

							float buffer[16 * 2 + 16 * 2] = {};
							CanvasBatcher2D::_build_ninepatch_vertex_buffer(np, state.texpixel_size, state.texture_size, bdata.settings_ninepatch_mode, buffer);
							if (RasterizerGLES1::is_cl()) {
								GLES1::GLfixed_t *fixed_buf = reinterpret_cast<GLES1::GLfixed_t *>(buffer);
								for (int ii = 0; ii < 16; ii++) {
									fixed_buf[ii * 4 + 0] = _gl_float_to_fixed16(buffer[ii * 4 + 0] * CL_2D_POS_SCALE);
									fixed_buf[ii * 4 + 1] = _gl_float_to_fixed16(buffer[ii * 4 + 1] * CL_2D_POS_SCALE);
									fixed_buf[ii * 4 + 2] = _gl_float_to_fixed16(buffer[ii * 4 + 2]);
									fixed_buf[ii * 4 + 3] = _gl_float_to_fixed16(buffer[ii * 4 + 3]);
								}
							}

							bool use_ninepatch_vbo = (data.ninepatch_vertices != 0 && data.ninepatch_elements != 0);
							if (use_ninepatch_vbo) {
								glBindBuffer(GL_ARRAY_BUFFER, data.ninepatch_vertices);
								constexpr uint32_t BUFFER_SIZE = sizeof(float) * (16 + 16) * 2;
								if (unlikely(!_buffer_orphan_and_upload_2d(BUFFER_SIZE, 0, BUFFER_SIZE, buffer, GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, false))) {
									// Drop to client memory instead of losing the ninepatch on VRAM OOM.
									use_ninepatch_vbo = false;
								}
							}

							const void *np_pos_ptr = nullptr;
							const void *np_uv_ptr = nullptr;
							if (use_ninepatch_vbo) {
								glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, data.ninepatch_elements);
								np_pos_ptr = nullptr;
								np_uv_ptr = reinterpret_cast<const void *>(sizeof(float) * 2);
							} else {
								if (GLES1_CONFIG->support_vbo) {
									glBindBuffer(GL_ARRAY_BUFFER, 0);
									glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
								}
								np_pos_ptr = buffer;
								np_uv_ptr = buffer + 2;
							}

							glEnableClientState(GL_VERTEX_ARRAY);
							glEnableClientState(GL_TEXTURE_COORD_ARRAY);
							glDisableClientState(GL_COLOR_ARRAY);

							glVertexPointer(2, coord_type, NP_STRIDE, np_pos_ptr);
							glTexCoordPointer(2, coord_type, NP_STRIDE, np_uv_ptr);

							const GLint max_units = GLES1_CONFIG->max_texture_units;
							if (state.using_light) {
								if (state.normal_used && max_units >= 4) {
									if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
										glClientActiveTexture(GL_TEXTURE0 + 1);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_uv_ptr);

										glClientActiveTexture(GL_TEXTURE0 + 2);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_uv_ptr);

										glClientActiveTexture(GL_TEXTURE0 + 3);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_uv_ptr);
									} else {
										glClientActiveTexture(GL_TEXTURE0 + 1);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_pos_ptr);

										glClientActiveTexture(GL_TEXTURE0 + 2);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_uv_ptr);

										glClientActiveTexture(GL_TEXTURE0 + 3);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_pos_ptr);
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
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_pos_ptr);
									}
									if (state.using_shadow && max_units >= 3) {
										glClientActiveTexture(GL_TEXTURE0 + 2);
										glEnableClientState(GL_TEXTURE_COORD_ARRAY);
										glTexCoordPointer(2, coord_type, NP_STRIDE, np_pos_ptr);
									}
								}
								if (max_units > 1) {
									glClientActiveTexture(GL_TEXTURE0);
								}
							} else if (state.using_canvas_group && max_units >= 2) {
								glClientActiveTexture(GL_TEXTURE0 + 1);
								glEnableClientState(GL_TEXTURE_COORD_ARRAY);
								glTexCoordPointer(2, coord_type, NP_STRIDE, np_pos_ptr);
								for (int ii = 2; ii < max_units; ii++) {
									glClientActiveTexture(GL_TEXTURE0 + ii);
									glDisableClientState(GL_TEXTURE_COORD_ARRAY);
								}
								glClientActiveTexture(GL_TEXTURE0);
							} else {
								for (int ii = 1; ii < max_units; ii++) {
									glClientActiveTexture(GL_TEXTURE0 + ii);
									glDisableClientState(GL_TEXTURE_COORD_ARRAY);
								}
								if (max_units > 1) {
									glClientActiveTexture(GL_TEXTURE0);
								}
							}
							GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_NINEPATCH client states");

							const GLsizei np_elem_count = 18 * 3 - (np->draw_center ? 0 : 6);
							glDrawElements(GL_TRIANGLES, np_elem_count, GL_UNSIGNED_BYTE, use_ninepatch_vbo ? nullptr : CanvasBatcher2D::NINEPATCH_ELEMENTS);
							record_render_info(GL_TRIANGLES, np_elem_count / 3);
							GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_NINEPATCH glDrawElements");

							_cleanup_canvas_group_combiners();

							if (GLES1_CONFIG->support_vbo) {
								glBindBuffer(GL_ARRAY_BUFFER, 0);
								glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
							}
							glDisableClientState(GL_VERTEX_ARRAY);
							glDisableClientState(GL_TEXTURE_COORD_ARRAY);
							glDisable(GL_TEXTURE_2D);
						} break;

						case Item::Command::TYPE_CLIP_IGNORE: {
							Item::CommandClipIgnore *ci = static_cast<Item::CommandClipIgnore *>(command);

							if (p_current_clip) {
								if (ci->ignore != r_reclip) {
									if (ci->ignore) {
										disable_scissor();
										r_reclip = true;
									} else {
										int x = p_current_clip->final_clip_rect.position.x;
										int y = p_current_clip->final_clip_rect.position.y;
										int w = MAX(0, (int)p_current_clip->final_clip_rect.size.x);
										int h = MAX(0, (int)p_current_clip->final_clip_rect.size.y);
										enable_scissor(x, y, w, h);
										GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: Item::Command::TYPE_CLIP_IGNORE: glScissor");
										r_reclip = false;
									}
								}
							}
						} break;

						case Item::Command::TYPE_POLYGON: {
							Item::CommandPolygon *polygon = static_cast<Item::CommandPolygon *>(command);
							_legacy_draw_polygon(polygon, p_material);
						} break;

						case Item::Command::TYPE_PRIMITIVE: {
							Item::CommandPrimitive *pr = static_cast<Item::CommandPrimitive *>(command);

							switch (pr->point_count) {
								case 2: {
									_legacy_draw_line(pr, p_material);
								} break;
								default: {
									_legacy_draw_primitive(pr, p_material);
								} break;
							}
						} break;

						case Item::Command::TYPE_MESH: {
							Item::CommandMesh *mesh_cmd = static_cast<Item::CommandMesh *>(command);
							_set_texture_rect_mode(false);

							// Bind Shader and stack the item's material (if any)
							bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

							// CommandMesh has its own transform and modulate that stack with the item's baseline
							Transform2D prev_transform_extra = state.uniforms.extra_matrix;
							Color prev_colour_module = state.uniforms.final_modulate;

							state.uniforms.extra_matrix = state.uniforms.extra_matrix * mesh_cmd->transform;
							state.uniforms.final_modulate = state.uniforms.final_modulate * mesh_cmd->modulate;

							// Setup Texture, Filter, and Repeat
							RS::CanvasItemTextureRepeat repeat = state.default_repeat;
							if (batch.item && batch.item->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = batch.item->texture_repeat;
							} else if (p_current_clip && p_current_clip->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = p_current_clip->texture_repeat;
							}

							RS::CanvasItemTextureFilter filter = state.default_filter;
							if (batch.item && batch.item->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = batch.item->texture_filter;
							} else if (p_current_clip && p_current_clip->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = p_current_clip->texture_filter;
							}

							_bind_canvas_texture(mesh_cmd->texture, filter, repeat);

							_set_canvas_uniforms();

							if (rebind && p_material) {
								p_material->bind_uniforms();
							}

							glEnable(GL_TEXTURE_2D);

							if (state.texpixel_size != Size2(0.0, 0.0)) {
								state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);
							}

							// Fetch and Draw Mesh Data
							GLES1::Mesh *mesh_data = GLES1::MeshStorage::get_singleton()->get_mesh(mesh_cmd->mesh);
							if (mesh_data) {
								bool apply_tu1 = (
									!state.using_light &&
									GLES1_CONFIG->max_texture_units >= 2 &&
									GLES1_CONFIG->support_texture_env_combine
								);
								if (apply_tu1) {
									RID white_tex_rid = GLES1::TextureStorage::get_singleton()->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
									GLES1::TextureStorage::get_singleton()->texture_bind_and_validate(
										white_tex_rid,
										GL_TEXTURE1,
										state.default_filter,
										state.default_repeat
									);

									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_CONSTANT);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_CONSTANT);
									GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: Item::Command::TYPE_MESH: tu1 glTexEnvi");

									float env_color[4] = {
										state.uniforms.final_modulate.r,
										state.uniforms.final_modulate.g,
										state.uniforms.final_modulate.b,
										state.uniforms.final_modulate.a
									};
									GLES1::Router::tex_envfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env_color);
									GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: Item::Command::TYPE_MESH: tu1 glTexEnvfv");
									glActiveTexture(GL_TEXTURE0);
								}

								// Loop using the double pointer array
								for (uint32_t j = 0; j < mesh_data->surface_count; j++) {
									GLES1::Mesh::Surface *s = mesh_data->surfaces[j];
									uint32_t context_generation = GLES1_CONFIG->context_generation;
									if (unlikely(!s)) {
										continue;
									}

									// Context loss detection
									if (unlikely(s->context_generation != context_generation)) {
										s->vertex_buffer = 0;
										s->attribute_buffer = 0;
										s->index_buffer = 0;

										if (s->versions) {
											for (uint32_t v = 0; v < s->version_count; v++) {
												s->versions[v].vertex_array = 0;
											}
										}

										s->context_generation = context_generation;
									}

									bool use_vertex_vbo = s->vertex_buffer != 0;
									bool use_attr_vbo = s->attribute_buffer != 0;
									bool use_index_vbo = s->index_buffer != 0;

									if (GLES1_CONFIG->support_vbo) {
										if (s->index_count > 0 && use_index_vbo) {
											glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->index_buffer);
										} else {
											glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
										}
										GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MESH bind IBO");
									}

									bool surface_has_colors = false;

									// Setup vertex attributes from the cached Version struct
									if (likely(s->version_count > 0 && s->versions)) {
										GLES1::Mesh::Surface::Version *v = &s->versions[0];

										if (unlikely(!v)) {
											continue;
										}

										for (int k = 0; k < maximum_attributes; k++) {
											if (v->attribs[k].enabled) {
												if (k == RS::ARRAY_VERTEX) {
													bool instance_bound = false;
													if (mesh_cmd->mesh_instance.is_valid()) {
														GLES1::MeshInstance *mi = GLES1::MeshStorage::get_singleton()->get_mesh_instance(mesh_cmd->mesh_instance);
														if (mi && mi->surfaces.size() > j) {
															const GLenum mesh_coord_type = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? GL_FIXED : GL_FLOAT;
															if (GLES1_CONFIG->support_vbo && mi->surfaces[j].vertex_buffer != 0) {
																glBindBuffer(GL_ARRAY_BUFFER, mi->surfaces[j].vertex_buffer);
																glEnableClientState(GL_VERTEX_ARRAY);
																glVertexPointer(mi->surfaces[j].vertex_size_cache, mesh_coord_type, mi->surfaces[j].vertex_stride_cache, nullptr);
																instance_bound = true;
															} else if (!mi->surfaces[j].vertex_buffer_fallback.is_empty()) {
																if (GLES1_CONFIG->support_vbo) {
																	glBindBuffer(GL_ARRAY_BUFFER, 0);
																}
																glEnableClientState(GL_VERTEX_ARRAY);
																glVertexPointer(mi->surfaces[j].vertex_size_cache, mesh_coord_type, mi->surfaces[j].vertex_stride_cache, mi->surfaces[j].vertex_buffer_fallback.ptr());
																instance_bound = true;
															}
														}
													}

													if (!instance_bound) {
														if (GLES1_CONFIG->support_vbo && use_vertex_vbo) {
															// Positions live in the vertex buffer
															glBindBuffer(GL_ARRAY_BUFFER, s->vertex_buffer);
															glEnableClientState(GL_VERTEX_ARRAY);
															glVertexPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, (const void *)(uintptr_t)v->attribs[k].offset);
														} else {
															if (GLES1_CONFIG->support_vbo) {
																glBindBuffer(GL_ARRAY_BUFFER, 0);
															}
															glEnableClientState(GL_VERTEX_ARRAY);
															ERR_FAIL_COND_V(s->vertex_buffer_fallback.is_empty(), false);
															glVertexPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, s->vertex_buffer_fallback.ptr() + v->attribs[k].offset);
														}
													}
												} else if (k == RS::ARRAY_COLOR) {
													surface_has_colors = true;
													if (GLES1_CONFIG->support_vbo && use_attr_vbo) {
														// Colors live in the attribute buffer
														glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
														glEnableClientState(GL_COLOR_ARRAY);
														glColorPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, (const void *)(uintptr_t)v->attribs[k].offset);
													} else {
														if (GLES1_CONFIG->support_vbo) {
															glBindBuffer(GL_ARRAY_BUFFER, 0);
														}
														glEnableClientState(GL_COLOR_ARRAY);
														ERR_FAIL_COND_V(s->attribute_buffer_fallback.is_empty(), false);
														glColorPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, s->attribute_buffer_fallback.ptr() + v->attribs[k].offset);
													}
												} else if (k == RS::ARRAY_TEX_UV) {
													if (GLES1_CONFIG->support_vbo && use_attr_vbo) {
														// UVs live in the attribute buffer
														glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
														glEnableClientState(GL_TEXTURE_COORD_ARRAY);
														glTexCoordPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, (const void *)(uintptr_t)v->attribs[k].offset);
													} else {
														if (GLES1_CONFIG->support_vbo) {
															glBindBuffer(GL_ARRAY_BUFFER, 0);
														}
														glEnableClientState(GL_TEXTURE_COORD_ARRAY);
														ERR_FAIL_COND_V(s->attribute_buffer_fallback.is_empty(), false);
														glTexCoordPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, s->attribute_buffer_fallback.ptr() + v->attribs[k].offset);
													}
												}
											} else {
												if (k == RS::ARRAY_VERTEX) {
													glDisableClientState(GL_VERTEX_ARRAY);
												} else if (k == RS::ARRAY_COLOR) {
													glDisableClientState(GL_COLOR_ARRAY);
													Color c = state.uniforms.final_modulate;
													GLES1::Router::color4(c.r, c.g, c.b, c.a);
												} else if (k == RS::ARRAY_TEX_UV) {
													glDisableClientState(GL_TEXTURE_COORD_ARRAY);
												}
											}
										}
										GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MESH setup client pointers");
									}

									// Setup TU1 specifically for this surface
									if (apply_tu1) {
										glActiveTexture(GL_TEXTURE1);
										if (surface_has_colors) {
											glEnable(GL_TEXTURE_2D);
										} else {
											glDisable(GL_TEXTURE_2D);
										}
										glActiveTexture(GL_TEXTURE0);
									}

									// Draw call using the correct index count and vertex count
									GLenum gl_primitive = _gl_get_primitive_type(s->primitive);
									if (s->index_count > 0) {
										bool needs_32_bit = s->vertex_count > 65536;

										if (unlikely(needs_32_bit && !GLES1_CONFIG->support_32_bits_indices)) {
											ERR_PRINT_ONCE("GLES1: Device does not support 32-bit indices for large 2D meshes. Skipping draw.");
										} else {
											GLenum index_type = needs_32_bit ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
											if (use_index_vbo) {
												glDrawElements(gl_primitive, s->index_count, index_type, nullptr);
												record_render_info(gl_primitive, s->index_count);
											} else {
												ERR_FAIL_COND_V(s->index_buffer_fallback.is_empty(), false);
												glDrawElements(gl_primitive, s->index_count, index_type, s->index_buffer_fallback.ptr());
												record_render_info(gl_primitive, s->index_count);
											}
											GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MESH glDrawElements");
										}
									} else {
										glDrawArrays(gl_primitive, 0, s->vertex_count);
										record_render_info(gl_primitive, s->vertex_count);
										GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MESH glDrawArrays");
									}

									// Clean up attributes
									glDisableClientState(GL_VERTEX_ARRAY);
									glDisableClientState(GL_TEXTURE_COORD_ARRAY);
									glDisableClientState(GL_COLOR_ARRAY);
								}

								// Clean up texture trick
								if (apply_tu1) {
									glActiveTexture(GL_TEXTURE1);
									GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
									glDisable(GL_TEXTURE_2D);
									glActiveTexture(GL_TEXTURE0);
								}
							}

							// Restore state
							state.uniforms.extra_matrix = prev_transform_extra;
							state.uniforms.final_modulate = prev_colour_module;

							if (GLES1_CONFIG->support_vbo) {
								glBindBuffer(GL_ARRAY_BUFFER, 0);
								glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
							}
							glDisable(GL_TEXTURE_2D);
						} break;

						case Item::Command::TYPE_MULTIMESH: {
							Item::CommandMultiMesh *mmesh = static_cast<Item::CommandMultiMesh *>(command);

							GLES1::MultiMesh *multi_mesh = GLES1::MeshStorage::get_singleton()->get_multimesh(mmesh->multimesh);
							if (!multi_mesh || multi_mesh->data_cache.is_empty()) {
								break;
							}

							GLES1::Mesh *mesh_data = GLES1::MeshStorage::get_singleton()->get_mesh(multi_mesh->mesh);
							if (!mesh_data) {
								break;
							}

							_set_texture_rect_mode(false);

							state.specialization |= CanvasShaderGLES1::USE_INSTANCING;
							if (multi_mesh->uses_custom_data) {
								state.specialization |= CanvasShaderGLES1::USE_INSTANCE_CUSTOM;
							}

							bool rebind = state.canvas_shader->version_bind_shader(state.shader_version, state.mode_variant, state.specialization);

							RS::CanvasItemTextureRepeat repeat = state.default_repeat;
							if (batch.item && batch.item->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = batch.item->texture_repeat;
							} else if (p_current_clip && p_current_clip->texture_repeat != RS::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT) {
								repeat = p_current_clip->texture_repeat;
							}

							RS::CanvasItemTextureFilter filter = state.default_filter;
							if (batch.item && batch.item->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = batch.item->texture_filter;
							} else if (p_current_clip && p_current_clip->texture_filter != RS::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT) {
								filter = p_current_clip->texture_filter;
							}

							_bind_canvas_texture(mmesh->texture, filter, repeat);
							glEnable(GL_TEXTURE_2D);

							if (state.texpixel_size != Size2(0.0, 0.0)) {
								state.canvas_shader->version_set_uniform(CanvasShaderGLES1::COLOR_TEXTURE_PIXEL_SIZE, state.texpixel_size, state.shader_version, state.mode_variant, state.specialization);
							}

							int amount = multi_mesh->visible_instances;
							if (amount == -1) {
								amount = multi_mesh->instances;
							}

							if (amount <= 0) {
								break;
							}

							uint32_t stride = multi_mesh->stride_cache;
							uint32_t color_ofs = multi_mesh->color_offset_cache;
							uint32_t custom_data_ofs = multi_mesh->custom_data_offset_cache;

							const float *base_buffer = multi_mesh->data_cache.ptr();
							ERR_FAIL_NULL_V(base_buffer, false);

							Transform2D mesh_base_extra = state.uniforms.extra_matrix;
							Color base_modulate = state.uniforms.final_modulate;

							if (rebind && p_material) {
								p_material->bind_uniforms();
							}

							bool apply_tu1 = (
								!state.using_light &&
								GLES1_CONFIG->max_texture_units >= 2 &&
								GLES1_CONFIG->support_texture_env_combine
							);
							if (apply_tu1) {
								RID white_tex_rid = GLES1::TextureStorage::get_singleton()->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_WHITE);
								GLES1::TextureStorage::get_singleton()->texture_bind_and_validate(
									white_tex_rid,
									GL_TEXTURE1,
									state.default_filter,
									state.default_repeat
								);

								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_CONSTANT);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_CONSTANT);
								GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIMESH tu1 glTexEnvi");
								glActiveTexture(GL_TEXTURE0);
							}

							for (uint32_t j = 0; j < mesh_data->surface_count; j++) {
								GLES1::Mesh::Surface *s = mesh_data->surfaces[j];
								uint32_t context_generation = GLES1_CONFIG->context_generation;
								if (unlikely(!s)) {
									continue;
								}

								// Context loss detection
								if (unlikely(s->context_generation != context_generation)) {
									s->vertex_buffer = 0;
									s->attribute_buffer = 0;
									s->index_buffer = 0;

									if (s->versions) {
										for (uint32_t v = 0; v < s->version_count; v++) {
											s->versions[v].vertex_array = 0;
										}
									}

									s->context_generation = context_generation;
								}

								bool use_vertex_vbo = s->vertex_buffer != 0;
								bool use_attr_vbo = s->attribute_buffer != 0;
								bool use_index_vbo = s->index_buffer != 0;

								if (GLES1_CONFIG->support_vbo) {
									if (s->index_count > 0 && use_index_vbo) {
										glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s->index_buffer);
									} else {
										glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
									}
									GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIMESH bind IBO");
								}

								bool surface_has_colors = false;

								// Set up client pointers
								if (likely(s->version_count > 0 && s->versions)) {
									GLES1::Mesh::Surface::Version *v = &s->versions[0];

									if (unlikely(!v)) {
										continue;
									}

									for (int k = 0; k < maximum_attributes; k++) {
										if (v->attribs[k].enabled) {
											if (k == RS::ARRAY_VERTEX) {
												if (GLES1_CONFIG->support_vbo && use_vertex_vbo) {
													glBindBuffer(GL_ARRAY_BUFFER, s->vertex_buffer);
													glEnableClientState(GL_VERTEX_ARRAY);
													glVertexPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, (const void *)(uintptr_t)v->attribs[k].offset);
												} else {
													if (GLES1_CONFIG->support_vbo) {
														glBindBuffer(GL_ARRAY_BUFFER, 0);
													}
													glEnableClientState(GL_VERTEX_ARRAY);
													ERR_FAIL_COND_V(s->vertex_buffer_fallback.is_empty(), false);
													glVertexPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, s->vertex_buffer_fallback.ptr() + v->attribs[k].offset);
												}
											} else if (k == RS::ARRAY_COLOR) {
												// If the MultiMesh drives the color, we must suppress
												// the mesh's innate vertex colors
												// so glColor4f takes priority over the pipeline.
												if (multi_mesh->uses_colors) {
													glDisableClientState(GL_COLOR_ARRAY);
												} else {
													surface_has_colors = true;
													if (GLES1_CONFIG->support_vbo && use_attr_vbo) {
														glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
														glEnableClientState(GL_COLOR_ARRAY);
														glColorPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, (const void *)(uintptr_t)v->attribs[k].offset);
													} else {
														if (GLES1_CONFIG->support_vbo) {
															glBindBuffer(GL_ARRAY_BUFFER, 0);
														}
														glEnableClientState(GL_COLOR_ARRAY);
														ERR_FAIL_COND_V(s->attribute_buffer_fallback.is_empty(), false);
														glColorPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, s->attribute_buffer_fallback.ptr() + v->attribs[k].offset);
													}
												}
											} else if (k == RS::ARRAY_TEX_UV) {
												if (GLES1_CONFIG->support_vbo && use_attr_vbo) {
													glBindBuffer(GL_ARRAY_BUFFER, s->attribute_buffer);
													glEnableClientState(GL_TEXTURE_COORD_ARRAY);
													glTexCoordPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, (const void *)(uintptr_t)v->attribs[k].offset);
												} else {
													if (GLES1_CONFIG->support_vbo) {
														glBindBuffer(GL_ARRAY_BUFFER, 0);
													}
													glEnableClientState(GL_TEXTURE_COORD_ARRAY);
													ERR_FAIL_COND_V(s->attribute_buffer_fallback.is_empty(), false);
													glTexCoordPointer(v->attribs[k].size, v->attribs[k].type, v->attribs[k].stride, s->attribute_buffer_fallback.ptr() + v->attribs[k].offset);
												}
											}
										} else {
											if (k == RS::ARRAY_VERTEX) {
												glDisableClientState(GL_VERTEX_ARRAY);
											} else if (k == RS::ARRAY_COLOR) {
												glDisableClientState(GL_COLOR_ARRAY);
											} else if (k == RS::ARRAY_TEX_UV) {
												glDisableClientState(GL_TEXTURE_COORD_ARRAY);
											}
										}
									}
									GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIMESH setup client pointers");
								}

								// Setup TU1 specifically for this surface
								if (apply_tu1) {
									glActiveTexture(GL_TEXTURE1);
									if (surface_has_colors) {
										glEnable(GL_TEXTURE_2D);
									} else {
										glDisable(GL_TEXTURE_2D);
									}
									glActiveTexture(GL_TEXTURE0);
								}

								GLenum gl_primitive = _gl_get_primitive_type(s->primitive);
								bool needs_32_bit = s->vertex_count > 65536;
								GLenum index_type = needs_32_bit ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;

								// Instancing
								for (int k = 0; k < amount; k++) {
									const float *buffer = base_buffer + k * stride;

									if (unlikely(!buffer)) {
										continue;
									}

									// Transform matrix
									Transform2D instance_xform;
									instance_xform.columns[0][0] = buffer[0]; // X.x
									instance_xform.columns[1][0] = buffer[1]; // Y.x
									instance_xform.columns[2][0] = buffer[3]; // Origin.x
									instance_xform.columns[0][1] = buffer[4]; // X.y
									instance_xform.columns[1][1] = buffer[5]; // Y.y
									instance_xform.columns[2][1] = buffer[7]; // Origin.y

									// Modulate / Color
									if (multi_mesh->uses_colors) {
										const float *color_data = buffer + color_ofs;

										if (unlikely(!color_data)) {
											continue;
										}

										Color instance_color(color_data[0], color_data[1], color_data[2], color_data[3]);
										state.uniforms.final_modulate = base_modulate * instance_color;
									} else {
										state.uniforms.final_modulate = base_modulate;
									}

									// Custom data (particles animation UV slicing)
									if (multi_mesh->uses_custom_data && p_material) {
										int h_frames = MAX(1, p_material->particles_anim_h_frames);
										int v_frames = MAX(1, p_material->particles_anim_v_frames);

										if (h_frames * v_frames > 1) {
											const float *custom_data = buffer + custom_data_ofs;

											if (unlikely(!custom_data)) {
												continue;
											}

											// CPUParticles2D packs the animation phase (0.0 to 1.0) into custom.z (index 2)
											float anim_phase = custom_data[2];

											bool loop = p_material->particles_anim_loop;

											float total_frames = (float)(h_frames * v_frames);
											float particle_frame = Math::floor(anim_phase * total_frames);

											if (!loop) {
												particle_frame = CLAMP(particle_frame, 0.0f, total_frames - 1.0f);
											} else {
												particle_frame = Math::fmod(particle_frame, total_frames);
											}

											float offset_x = Math::fmod(particle_frame, (float)h_frames) / (float)h_frames;
											float offset_y = Math::floor((particle_frame + 0.5f) / (float)h_frames) / (float)v_frames;

											// Hijack the texture matrix to slice the sprite sheet per instance
											glMatrixMode(GL_TEXTURE);
											glLoadIdentity();
											GLES1::Router::translate(offset_x, offset_y, 0.0f);
											GLES1::Router::scale(1.0f / (float)h_frames, 1.0f / (float)v_frames, 1.0f);
											glMatrixMode(GL_MODELVIEW);

											// The base MultiMesh quad is sized for the full atlas.
											// So, it needs to physically scale down the instance matrix
											// so the quad matches a single frame's size.
											instance_xform.columns[0][0] /= (float)h_frames;
											instance_xform.columns[0][1] /= (float)h_frames;
											instance_xform.columns[1][0] /= (float)v_frames;
											instance_xform.columns[1][1] /= (float)v_frames;
										}
									}

									state.uniforms.extra_matrix = mesh_base_extra * instance_xform;

									// Re upload uniforms per instance to route the new matrices
									_set_canvas_uniforms();

									// Update TU1's color only if it's active
									if (apply_tu1 && surface_has_colors) {
										glActiveTexture(GL_TEXTURE1);
										float env_color[4] = {
											state.uniforms.final_modulate.r,
											state.uniforms.final_modulate.g,
											state.uniforms.final_modulate.b,
											state.uniforms.final_modulate.a
										};
										GLES1::Router::tex_envfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env_color);
										GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIMESH tu1 glTexEnvfv");
										glActiveTexture(GL_TEXTURE0);
									}

									// Always issue the modulate fallback so it pushes glColor4f
									GLES1::Router::color4(state.uniforms.final_modulate.r, state.uniforms.final_modulate.g, state.uniforms.final_modulate.b, state.uniforms.final_modulate.a);

									if (s->index_count > 0) {
										if (unlikely(needs_32_bit && !GLES1_CONFIG->support_32_bits_indices)) {
											ERR_PRINT_ONCE("GLES1: Device does not support 32-bit indices for large MultiMeshes.");
										} else {
											if (use_index_vbo) {
												glDrawElements(gl_primitive, s->index_count, index_type, nullptr);
												record_render_info(gl_primitive, s->index_count);
											} else {
												ERR_FAIL_COND_V(s->index_buffer_fallback.is_empty(), false);
												glDrawElements(gl_primitive, s->index_count, index_type, s->index_buffer_fallback.ptr());
												record_render_info(gl_primitive, s->index_count);
											}
											GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIMESH glDrawElements");
										}
									} else {
										glDrawArrays(gl_primitive, 0, s->vertex_count);
										record_render_info(gl_primitive, s->vertex_count);
										GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::render_batches: TYPE_MULTIMESH glDrawArrays");
									}
								}

								// Clean up attributes
								glDisableClientState(GL_VERTEX_ARRAY);
								glDisableClientState(GL_TEXTURE_COORD_ARRAY);
								glDisableClientState(GL_COLOR_ARRAY);
							}

							state.specialization &= ~CanvasShaderGLES1::USE_INSTANCING;
							state.specialization &= ~CanvasShaderGLES1::USE_INSTANCE_CUSTOM;

							// Restore matrices/colors
							state.uniforms.extra_matrix = mesh_base_extra;
							state.uniforms.final_modulate = base_modulate;

							_set_canvas_uniforms();

							// Reset the texture matrix
							glMatrixMode(GL_TEXTURE);
							glLoadIdentity();
							glMatrixMode(GL_MODELVIEW);

							// Clean up tu1
							if (apply_tu1) {
								glActiveTexture(GL_TEXTURE1);
								GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
								glDisable(GL_TEXTURE_2D);
								glActiveTexture(GL_TEXTURE0);
							}

							if (GLES1_CONFIG->support_vbo) {
								glBindBuffer(GL_ARRAY_BUFFER, 0);
								glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
							}
							glDisable(GL_TEXTURE_2D);
						} break;

						case Item::Command::TYPE_TRANSFORM: {
							Item::CommandTransform *transform = static_cast<Item::CommandTransform *>(command);
							state.uniforms.extra_matrix = transform->xform;

							// Reload the base modelview matrix so glMultMatrixf
							// doesn't stack onto previous extra_matrix states
							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::MODELVIEW_MATRIX, state.uniforms.modelview_matrix, state.shader_version, state.mode_variant, state.specialization);
							state.canvas_shader->version_set_uniform(CanvasShaderGLES1::EXTRA_MATRIX, state.uniforms.extra_matrix, state.shader_version, state.mode_variant, state.specialization);
						} break;

						case Item::Command::TYPE_ANIMATION_SLICE: {
							const Item::CommandAnimationSlice *as = static_cast<const Item::CommandAnimationSlice *>(command);

							double current_time = RSG::rasterizer->get_total_time();
							double local_time = Math::fposmod(current_time - as->offset, as->animation_length);
							skipping = !(local_time >= as->slice_begin && local_time < as->slice_end);

							RenderingServerDefault::redraw_request(); // animation visible means redraw request
						} break;

						case Item::Command::TYPE_PARTICLES:
						case Item::Command::TYPE_CALLBACK:
						default: {
							// Not supported
						} break;
					}
				}
				
				state.uniforms.modelview_matrix = prev_matrix;
				state.uniforms.extra_matrix = base_extra;
				state.uniforms.final_modulate = prev_modulate;
				state.using_canvas_group = false;
				state.canvas_group_mode = RS::CANVAS_GROUP_MODE_DISABLED;
				state.using_skeleton = prev_using_skeleton;
				if (!prev_using_skeleton) {
					state.specialization &= ~CanvasShaderGLES1::USE_SKELETON;
				}
			} break;

			case BatcherEnums::BT_RECT:
			case BatcherEnums::BT_POLY: {
				if (unlikely(!_batch_render_generic(batch, p_material))) {
					return false;
				}
			} break;

			default:
				break;
		}
	}
	return true;
}

void RasterizerCanvasGLES1::_set_texture_rect_mode(bool p_texture_rect, bool p_light_angle, bool p_modulate, bool p_large_vertex) {
	// Switch the shader variant between Quad and Texture Rect
	state.mode_variant = p_texture_rect ? CanvasShaderGLES1::ShaderVariant::MODE_TEXTURE_RECT : CanvasShaderGLES1::ShaderVariant::MODE_QUAD;

	if (!p_texture_rect) {
		// Reset the texture matrix
		glMatrixMode(GL_TEXTURE);
		glLoadIdentity();
		glMatrixMode(GL_MODELVIEW);
	}

	uint64_t spec = 0;
	if (p_light_angle) {
		spec |= CanvasShaderGLES1::USE_ATTRIB_LIGHT_ANGLE;
	}
	if (p_modulate) {
		spec |= CanvasShaderGLES1::USE_ATTRIB_MODULATE;
	}
	if (p_large_vertex) {
		spec |= CanvasShaderGLES1::USE_ATTRIB_LARGE_VERTEX;
	}
	if (state.using_skeleton) {
		spec |= CanvasShaderGLES1::USE_SKELETON;
	}

	if (state.using_light) {
		spec |= CanvasShaderGLES1::USE_LIGHTING;

		if (state.using_light->mode == RS::CANVAS_LIGHT_MODE_DIRECTIONAL) {
			state.specialization |= CanvasShaderGLES1::USE_DIRECTIONAL_LIGHT;
		}
	}

	state.specialization = spec;
}

RendererCanvasRender::PolygonID RasterizerCanvasGLES1::request_polygon(const Vector<int> &p_indices, const Vector<Point2> &p_points, const Vector<Color> &p_colors, const Vector<Point2> &p_uvs, const Vector<int> &p_bones, const Vector<float> &p_weights) {
	PolygonBuffers pb;
	Vector<uint8_t> polygon_buffer;
	Vector<uint8_t> index_buffer;
	if (!CanvasBatcher2D::_pack_polygon_buffers(p_indices, p_points, p_colors, p_uvs, p_bones, p_weights, pb, polygon_buffer, index_buffer)) {
		return 0;
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	if (GLES1_CONFIG->support_vbo) {
		glGenBuffers(1, &pb.vertex_buffer);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::request_polygon: glGenBuffers(pb.vertex_buffer)");
		if (pb.vertex_buffer != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, pb.vertex_buffer);
			if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, pb.vertex_buffer, polygon_buffer.size(), polygon_buffer.ptr(), GL_STATIC_DRAW, "Polygon 2D vertex buffer", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glDeleteBuffers(1, &pb.vertex_buffer);
				pb.vertex_buffer = 0;
			}
		}

		if (!index_buffer.is_empty()) {
			glGenBuffers(1, &pb.index_buffer);
			GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::request_polygon: glGenBuffers(pb.index_buffer)");
			if (pb.index_buffer != 0) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pb.index_buffer);
				GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::request_polygon: glBindBuffer(pb.index_buffer)");
				if (!utils->buffer_allocate_data(GL_ELEMENT_ARRAY_BUFFER, pb.index_buffer, index_buffer.size(), index_buffer.ptr(), GL_STATIC_DRAW, "Polygon 2D index buffer", VRAM_DOMAIN_CANVAS_PERSISTENT)) {
					glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
					glDeleteBuffers(1, &pb.index_buffer);
					pb.index_buffer = 0;
				}
			}
		}

		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerCanvasGLES1::request_polygon: glBindBuffer(GL_ELEMENT_ARRAY_BUFFER)");
	}

	PolygonID id = polygon_buffers.last_id++;
	polygon_buffers.polygons[id] = pb;

	PolyData pd;
	pd.indices = p_indices;
	pd.points = p_points;
	pd.colors = p_colors;
	pd.uvs = p_uvs;
	pd.bones = p_bones;
	pd.weights = p_weights;

	polygon_cache[id] = pd;

	return id;
}

void RasterizerCanvasGLES1::free_polygon(PolygonID p_polygon) {
	PolygonBuffers *pb_ptr = polygon_buffers.polygons.getptr(p_polygon);
	ERR_FAIL_NULL(pb_ptr);

	PolygonBuffers &pb = *pb_ptr;

	if (pb.index_buffer != 0) {
		GLES1::Utilities::get_singleton()->buffer_free_data(pb.index_buffer);
	}
	GLES1::Utilities::get_singleton()->buffer_free_data(pb.vertex_buffer);

	polygon_buffers.polygons.erase(p_polygon);
	polygon_cache.erase(p_polygon);
}

void RasterizerCanvasGLES1::set_time(double p_time) {
	state.time = p_time;
}

bool RasterizerCanvasGLES1::is_context_lost() const {
	if (!GLES1_CONFIG->support_vbo) {
		return false;
	}

	if (data.canvas_quad_vertices != 0) {
		// Honest drivers will flag this immediately.
		if (glIsBuffer(data.canvas_quad_vertices) == GL_FALSE) {
			return true;
		}

		// Liar drivers lie about glIsBuffer after silent context loss.
		// We perform a single deliberate bind and check for GL_INVALID_OPERATION.
		// Since this only runs at frame/canvas start,
		// the pipeline sync cost is negligible.
		while (glGetError() != GL_NO_ERROR); // Clear stale errors

		glBindBuffer(GL_ARRAY_BUFFER, data.canvas_quad_vertices);
		bool is_zombie = (glGetError() == GL_INVALID_OPERATION);
		glBindBuffer(GL_ARRAY_BUFFER, 0);

		return is_zombie;
	}

	// If it's 0, it hasn't been initialized yet.
	return false;
}

void RasterizerCanvasGLES1::force_context_recovery() {
	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	// Purge dead handles tracking and governor accounting.
	utils->buffer_forget_data(data.canvas_quad_vertices);
	utils->buffer_forget_data(data.polygon_buffer);
	utils->buffer_forget_data(data.polygon_index_buffer);
	utils->buffer_forget_data(data.ninepatch_vertices);
	utils->buffer_forget_data(data.ninepatch_elements);
	utils->texture_forget_data(data.light_vector_tex);
	utils->buffer_forget_data(bdata.gl_vertex_buffer);
	utils->buffer_forget_data(bdata.gl_index_buffer);

	// Wipe dead handles to 0 so glGenBuffers doesn't complain,
	// then re-initialize the core VBOs.
	data.canvas_quad_vertices = 0;
	data.polygon_buffer = 0;
	data.polygon_index_buffer = 0;
	data.ninepatch_vertices = 0;
	data.ninepatch_elements = 0;
	data.light_vector_tex = 0;

	// Sterilize the batching buffers
	bdata.gl_vertex_buffer = 0;
	bdata.gl_index_buffer = 0;

	initialize();
	reset_canvas();

	// Broadcast the death of the context globally.
	GLES1_CONFIG->context_generation++;
}

RasterizerCanvasGLES1 *RasterizerCanvasGLES1::singleton = nullptr;

RasterizerCanvasGLES1 *RasterizerCanvasGLES1::get_singleton() {
	return singleton;
}

RasterizerCanvasGLES1::RasterizerCanvasGLES1() {
	singleton = this;

	initialize();

	batch_constructor();
}

RasterizerCanvasGLES1::~RasterizerCanvasGLES1() {
	singleton = nullptr;

	// Singletons
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	GLES1::Utilities *utilities = GLES1::Utilities::get_singleton();

	texture_storage->canvas_texture_free(default_canvas_texture);

	// Shaders
	material_storage->shaders.canvas_shader.version_free(data.canvas_shader_default_version);
	if (shadow_render.shader_version.is_valid()) {
		shadow_render.shader.version_free(shadow_render.shader_version);
	}

	if (default_canvas_group_material.is_valid()) {
		material_storage->material_free(default_canvas_group_material);
	}
	if (default_canvas_group_shader.is_valid()) {
		material_storage->shader_free(default_canvas_group_shader);
	}
	if (default_clip_children_material.is_valid()) {
		material_storage->material_free(default_clip_children_material);
	}
	if (default_clip_children_shader.is_valid()) {
		material_storage->shader_free(default_clip_children_shader);
	}

	// Free buffers
	utilities->buffer_free_data(data.canvas_quad_vertices);
	utilities->buffer_free_data(data.ninepatch_vertices);
	utilities->buffer_free_data(data.ninepatch_elements);
	utilities->buffer_free_data(data.polygon_buffer);
	utilities->buffer_free_data(data.polygon_index_buffer);

	for (const KeyValue<PolygonID, PolygonBuffers> &P : polygon_buffers.polygons) {
		const PolygonBuffers &pb = P.value;
		if (pb.index_buffer != 0) {
			utilities->buffer_free_data(pb.index_buffer);
		}
		if (pb.vertex_buffer != 0) {
			utilities->buffer_free_data(pb.vertex_buffer);
		}
	}

	polygon_buffers.polygons.clear();
	polygon_cache.clear();

	// Free light vector map texture
	if (data.light_vector_tex != 0) {
		if (utilities->has_texture_data(data.light_vector_tex)) {
			utilities->texture_free_data(data.light_vector_tex);
		} else {
			glDeleteTextures(1, &data.light_vector_tex);
		}
		data.light_vector_tex = 0;
	}

	// Free batcher buffers
	if (bdata.gl_vertex_buffer != 0) {
		utilities->buffer_free_data(bdata.gl_vertex_buffer);
		bdata.gl_vertex_buffer = 0;
	}
	if (bdata.gl_index_buffer != 0) {
		utilities->buffer_free_data(bdata.gl_index_buffer);
		bdata.gl_index_buffer = 0;
	}
}

#endif // GLES1_ENABLED
