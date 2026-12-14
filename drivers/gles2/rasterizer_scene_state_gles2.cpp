/**************************************************************************/
/*  rasterizer_scene_state_gles2.cpp                                      */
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

#include "rasterizer_scene_gles2.h"

#include "servers/rendering/rendering_server_globals.h"
#include "storage/config.h"
#include "storage/utilities.h"

#include <cstdio>

#ifdef GLES2_ENABLED

/* GL TEXTURE & ATTRIBUTE HELPERS */

void RasterizerSceneGLES2::_gl_setup_bake_uv2_tex_params() {
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_gl_setup_bake_uv2_tex_params: glTexParameteri");
}

void RasterizerSceneGLES2::_gl_reset_instancing_attributes() {
	if (!scene_state.instancing_attribs_dirty) {
		return;
	}
	const GLint max_attribs = GLES2_CONFIG->max_vertex_attribs;
	if (max_attribs > 12) {
		glDisableVertexAttribArray(12);
		glVertexAttrib4f(12, 1.0f, 0.0f, 0.0f, 0.0f);
	}
	if (max_attribs > 13) {
		glDisableVertexAttribArray(13);
		glVertexAttrib4f(13, 0.0f, 1.0f, 0.0f, 0.0f);
	}
	if (max_attribs > 14) {
		glDisableVertexAttribArray(14);
		glVertexAttrib4f(14, 0.0f, 0.0f, 1.0f, 0.0f);
	}
	if (max_attribs > 15) {
		glDisableVertexAttribArray(15);
		glVertexAttrib4f(15, 1.0f, 1.0f, 1.0f, 1.0f);
	}
	scene_state.instancing_attribs_dirty = false;
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_gl_reset_instancing_attributes: reset slots 12-15");
}

/* POSITIONAL LIGHT CULLING HELPERS */

AABB RasterizerSceneGLES2::_compute_positional_light_aabb(const LightData &p_light) const {
	const float radius = (p_light.inv_radius > 0.0f) ? (1.0f / p_light.inv_radius) : 0.0f;
	const Vector3 pos(p_light.world_position[0], p_light.world_position[1], p_light.world_position[2]);
	const Vector3 ext(radius, radius, radius);
	return AABB(pos - ext, ext * 2.0f);
}

bool RasterizerSceneGLES2::_is_aabb_culled_by_positional_light(const AABB &p_aabb, const LightData &p_light, bool p_is_spot) const {
	// Reject using exact world-space sphere-vs-AABB and (for spotlights) cone-vs-bounding-sphere checks.
	const Vector3 light_pos(p_light.world_position[0], p_light.world_position[1], p_light.world_position[2]);
	const Vector3 forward_dir(p_light.world_direction[0], p_light.world_direction[1], p_light.world_direction[2]);
	const BatchType::PositionalLightCullData cull = BatchType::_make_positional_light_cull_data(light_pos, forward_dir, p_light.inv_radius, p_light.cos_spot_angle, p_light.sin_spot_angle, p_is_spot);
	return !BatchType::_positional_light_intersects_aabb(cull, p_aabb);
}

bool RasterizerSceneGLES2::_is_aabb_culled_by_positional_light_chunk(const AABB &p_aabb, const LightData *p_lights, const uint32_t *p_chunk_ids, uint32_t p_chunk_count, bool p_is_spot) const {
	for (uint32_t i = 0; i < p_chunk_count; i++) {
		if (!_is_aabb_culled_by_positional_light(p_aabb, p_lights[p_chunk_ids[i]], p_is_spot)) {
			return false;
		}
	}
	return true;
}

bool RasterizerSceneGLES2::_light_cache_has_any_in_chunk(const LocalVector<uint32_t> &p_light_cache, const uint32_t *p_chunk_ids, uint32_t p_chunk_count) const {
	for (uint32_t i = 0; i < p_chunk_count; i++) {
		if (p_light_cache.has(p_chunk_ids[i])) {
			return true;
		}
	}
	return false;
}

/* SHADER VARIANT & PASS STATE HELPERS */

uint64_t RasterizerSceneGLES2::_resolve_effective_vertex_input_mask(const GLES2::SceneShaderData *p_shader, bool p_is_depth_only, bool p_is_depth_alpha) const {
	uint64_t input_mask = p_shader ? p_shader->vertex_input_mask : 0xFFFFFFFFULL;
	if (bdata.pass_mode == PASS_MODE_MATERIAL) {
		input_mask |= (1ULL << RS::ARRAY_TEX_UV2);
	}
	if (p_is_depth_only) {
		input_mask &= (1ULL << RS::ARRAY_VERTEX);
	} else if (p_is_depth_alpha) {
		input_mask &= (
			(1ULL << RS::ARRAY_VERTEX) |
			(1ULL << RS::ARRAY_TEX_UV) |
			(1ULL << RS::ARRAY_COLOR)
		);
	}
	return input_mask;
}

RasterizerSceneGLES2::PassSurfaceState RasterizerSceneGLES2::_batch_resolve_pass_surface_state(const GeometryInstanceSurface *p_surface) const {
	PassSurfaceState state;
	if (!p_surface) {
		return state;
	}

	const bool use_shadow_override = (bdata.pass_mode == PASS_MODE_SHADOW);
	state.material = (use_shadow_override && p_surface->material_shadow) ? p_surface->material_shadow : p_surface->material;
	state.shader = (use_shadow_override && p_surface->shader_shadow) ? p_surface->shader_shadow : p_surface->shader;

	if (use_shadow_override && (p_surface->flags & GeometryInstanceSurface::FLAG_USES_DOUBLE_SIDED_SHADOWS)) {
		state.cull_mode = RS::CULL_MODE_DISABLED;
	} else if (p_surface->shader) {
		state.cull_mode = p_surface->shader->cull_mode;
	} else if (state.shader) {
		state.cull_mode = state.shader->cull_mode;
	}

	return state;
}

SceneShaderGLES2::ShaderVariant RasterizerSceneGLES2::_get_shader_variant(bool p_promote_to_instancing) const {
	if (_batch_util_is_depth_pass()) {
		return p_promote_to_instancing ? SceneShaderGLES2::MODE_DEPTH_INSTANCING : SceneShaderGLES2::MODE_DEPTH;
	} else if (scene_state.is_directional_additive_replay) {
		return p_promote_to_instancing ? SceneShaderGLES2::MODE_ADDITIVE_DIRECTIONAL_INSTANCING : SceneShaderGLES2::MODE_ADDITIVE_DIRECTIONAL;
	} else if (scene_state.is_positional_additive_replay) {
		return p_promote_to_instancing ? SceneShaderGLES2::MODE_ADDITIVE_INSTANCING : SceneShaderGLES2::MODE_ADDITIVE;
	}
	return p_promote_to_instancing ? SceneShaderGLES2::MODE_COLOR_INSTANCING : SceneShaderGLES2::MODE_COLOR;
}

SceneShaderGLES2::ShaderVariant RasterizerSceneGLES2::_get_batch_shader_variant() const {
	const uint32_t batch_flags = _render_item_state.curr_batch ? _render_item_state.curr_batch->flags : 0U;
	return _get_shader_variant(_batch_util_promote_to_instancing(bdata.fvf, batch_flags));
}

uint64_t RasterizerSceneGLES2::_get_pass_spec_constants() const {
	uint64_t spec_constants = scene_state.current_spec_constants;
	if (bdata.pass_mode == PASS_MODE_MATERIAL) {
		spec_constants |= SceneShaderGLES2::RENDER_MATERIAL;
	} else if (scene_state.is_directional_additive_replay) {
		spec_constants = ((spec_constants & ~SceneShaderGLES2::BASE_PASS) & ~SceneShaderGLES2::DISABLE_LIGHT_DIRECTIONAL) | SceneShaderGLES2::USE_ADDITIVE_LIGHTING;
	} else if (scene_state.is_positional_additive_replay) {
		const uint64_t light_spec_flag = (scene_state.current_positional_additive_type == ADDITIVE_LIGHT_OMNI)
				? SceneShaderGLES2::ADDITIVE_OMNI
				: SceneShaderGLES2::ADDITIVE_SPOT;
		spec_constants = (spec_constants & ~SceneShaderGLES2::BASE_PASS) | SceneShaderGLES2::USE_ADDITIVE_LIGHTING | light_spec_flag;
	}
	return spec_constants;
}

SceneShaderGLES2::ShaderVariant RasterizerSceneGLES2::_batch_util_get_batch_shader_variant() {
	return _get_batch_shader_variant();
}

void RasterizerSceneGLES2::_batch_util_begin_additive_light_gl_state(bool &r_was_blend, GLES2::SceneShaderData::BlendMode &r_was_blend_mode, bool &r_was_depth_draw) {
	r_was_blend = scene_state.current_blend_enabled;
	r_was_blend_mode = scene_state.current_blend_mode;
	r_was_depth_draw = scene_state.current_depth_draw_enabled;

	scene_state.enable_gl_blend(true);
	glBlendEquation(GL_FUNC_ADD);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_begin_additive_light_gl_state: glBlendFuncSeparate additive");
	scene_state.enable_gl_depth_draw(false);
	glDepthFunc(GL_GEQUAL);
}

void RasterizerSceneGLES2::_batch_util_end_additive_light_gl_state(bool p_was_blend, GLES2::SceneShaderData::BlendMode p_was_blend_mode, bool p_was_depth_draw) {
	scene_state.enable_gl_blend(p_was_blend);
	if (p_was_blend) {
		scene_state.current_blend_mode = GLES2::SceneShaderData::BLEND_MODE_ADD;
		scene_state.set_gl_blend_mode(p_was_blend_mode);
	}
	scene_state.enable_gl_depth_draw(p_was_depth_draw);
	glDepthFunc(GL_GREATER);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_end_additive_light_gl_state: restore blend and depth state");
}

/* BATCH VBO POOL LIFECYCLE */

void RasterizerSceneGLES2::_batch_util_cleanup_transient_pools() {
	if (!bdata.transient_overflow_pools.is_empty()) {
		GLES2::Utilities *utils = GLES2::Utilities::get_singleton();
		const uint64_t slab_bytes = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
		for (uint32_t i = 0; i < bdata.transient_overflow_pools.size(); i++) {
			const bool had_buffers = (
				bdata.transient_overflow_pools[i].gl_vertex_buffer != 0 ||
				bdata.transient_overflow_pools[i].gl_index_buffer != 0
			);
			if (bdata.transient_overflow_pools[i].gl_vertex_buffer != 0) {
				glDeleteBuffers(1, &bdata.transient_overflow_pools[i].gl_vertex_buffer);
			}
			if (bdata.transient_overflow_pools[i].gl_index_buffer != 0) {
				glDeleteBuffers(1, &bdata.transient_overflow_pools[i].gl_index_buffer);
			}
			if (had_buffers) {
				utils->vram_gov_record_free(VRAM_DOMAIN_SCENE_TRANSIENT, slab_bytes);
			}
		}
		bdata.transient_overflow_pools.clear();
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_cleanup_transient_pools: glDeleteBuffers");
	}
}

bool RasterizerSceneGLES2::_batch_util_allocate_vbo_pool(BatchType::VBOPool &r_pool, uint32_t p_vbo_bytes, uint32_t p_ibo_bytes, VRAMDomain p_domain) {
	const uint64_t slab_bytes = static_cast<uint64_t>(p_vbo_bytes) + static_cast<uint64_t>(p_ibo_bytes);
	GLES2::Utilities *utils = GLES2::Utilities::get_singleton();

	// Ensure no half-allocated buffer handles leak before generating a fresh pair.
	if (r_pool.gl_vertex_buffer != 0) {
		glDeleteBuffers(1, &r_pool.gl_vertex_buffer);
		r_pool.gl_vertex_buffer = 0;
	}
	if (r_pool.gl_index_buffer != 0) {
		glDeleteBuffers(1, &r_pool.gl_index_buffer);
		r_pool.gl_index_buffer = 0;
	}

	glGenBuffers(1, &r_pool.gl_vertex_buffer);
	glGenBuffers(1, &r_pool.gl_index_buffer);

	bool alloc_ok = (r_pool.gl_vertex_buffer != 0 && r_pool.gl_index_buffer != 0);
	bool hit_oom = false;
	if (alloc_ok) {
		scene_state.bind_gl_array_buffer(r_pool.gl_vertex_buffer);
		glBufferData(GL_ARRAY_BUFFER, p_vbo_bytes, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			alloc_ok = false;
			hit_oom = true;
		}
	}
	if (alloc_ok) {
		scene_state.bind_gl_element_array_buffer(r_pool.gl_index_buffer);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, p_ibo_bytes, nullptr, GL_DYNAMIC_DRAW);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			alloc_ok = false;
			hit_oom = true;
		}
	}

	scene_state.bind_gl_array_buffer(0);
	scene_state.bind_gl_element_array_buffer(0);

	if (unlikely(!alloc_ok)) {
		if (r_pool.gl_vertex_buffer != 0) {
			glDeleteBuffers(1, &r_pool.gl_vertex_buffer);
			r_pool.gl_vertex_buffer = 0;
		}
		if (r_pool.gl_index_buffer != 0) {
			glDeleteBuffers(1, &r_pool.gl_index_buffer);
			r_pool.gl_index_buffer = 0;
		}
		if (hit_oom) {
			utils->vram_gov_report_oom(slab_bytes, slab_bytes);
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_allocate_vbo_pool: OOM cleanup");
		return false;
	}

	utils->vram_gov_record_alloc(p_domain, slab_bytes);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_allocate_vbo_pool: pool allocation");
	return true;
}

void RasterizerSceneGLES2::_batch_util_reset_vbo_pools() {
	// Reset VBO index and sub-allocation cursors. We require this to
	// preserve full-scene VBO caching for our multi-pass lighting replays
	// while retaining cached_slots for frame N+1.
	if (bdata.vbo_pool.size() > BatchType::BatchData3D::SOFT_PERSISTENT_VBO_POOLS) {
		GLES2::Utilities *utils = GLES2::Utilities::get_singleton();
		const uint64_t slab_bytes = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
		const uint64_t current_frame = RSG::rasterizer->get_frame_number();
		uint32_t live_pools = bdata.vbo_pool.size();
		for (uint32_t i = 0; i < bdata.vbo_pool.size() && live_pools > BatchType::BatchData3D::SOFT_PERSISTENT_VBO_POOLS; i++) {
			BatchType::VBOPool &pool = bdata.vbo_pool[i];
			if (
				pool.gl_vertex_buffer != 0 &&
				current_frame > pool.last_used_frame &&
				(current_frame - pool.last_used_frame) >= BatchType::BatchData3D::PERSISTENT_POOL_EVICT_AGE_FRAMES
			) {
				bdata.clear_pool_cached_slots(i);
				glDeleteBuffers(1, &pool.gl_vertex_buffer);
				pool.gl_vertex_buffer = 0;
				if (pool.gl_index_buffer != 0) {
					glDeleteBuffers(1, &pool.gl_index_buffer);
					pool.gl_index_buffer = 0;
				}
				utils->vram_gov_record_free(VRAM_DOMAIN_SCENE_PERSISTENT, slab_bytes);
				live_pools--;
			}
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_reset_vbo_pools: stale persistent VBO pool shrink");
	}

	bdata.advance_persistent_admission_frame();
	bdata.advance_transient_ring();
	bdata.current_vbo_index = 0;
	bdata.current_vbo_byte_offset = 0;
	bdata.current_ibo_byte_offset = 0;
	bdata.current_vbo_slot_index = 0;
}

/* SCENE STATE HELPERS */

void RasterizerSceneGLES2::SceneState::_query_additive_light_array_locations(GLuint p_program, const char *p_array_name, AdditiveLightSlotLocations r_slots[MAX_ADDITIVE_BATCH_LIGHTS]) {
	char name_buf[96] = {};
	for (uint32_t i = 0; i < MAX_ADDITIVE_BATCH_LIGHTS; i++) {
		// Format the uniform names
		snprintf(name_buf, sizeof(name_buf), "%s.data[%u].position_inv_radius", p_array_name, i);
		r_slots[i].position_inv_radius = glGetUniformLocation(p_program, name_buf);

		snprintf(name_buf, sizeof(name_buf), "%s.data[%u].direction_size", p_array_name, i);
		r_slots[i].direction_size = glGetUniformLocation(p_program, name_buf);

		snprintf(name_buf, sizeof(name_buf), "%s.data[%u].color_attenuation", p_array_name, i);
		r_slots[i].color_attenuation = glGetUniformLocation(p_program, name_buf);

		snprintf(name_buf, sizeof(name_buf), "%s.data[%u].cone_attenuation_angle_specular_shadow", p_array_name, i);
		r_slots[i].cone_attenuation_angle_specular_shadow = glGetUniformLocation(p_program, name_buf);
	}
}

const RasterizerSceneGLES2::SceneState::ProgramAdditiveLightLocations &RasterizerSceneGLES2::SceneState::get_or_query_additive_light_locations(GLuint p_program) {
	const uint32_t count = program_additive_light_loc_cache.size();
	ProgramAdditiveLightLocations *entries = program_additive_light_loc_cache.ptr();
	for (uint32_t i = 0; i < count; i++) {
		if (entries[i].program == p_program) {
			return entries[i];
		}
	}

	ProgramAdditiveLightLocations entry;
	entry.program = p_program;
	_query_additive_light_array_locations(p_program, "omni_lights", entry.omni);
	_query_additive_light_array_locations(p_program, "spot_lights", entry.spot);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::get_or_query_additive_light_locations: glGetUniformLocation");
	program_additive_light_loc_cache.push_back(entry);
	return program_additive_light_loc_cache[count];
}

void RasterizerSceneGLES2::SceneState::set_gl_vertex_attrib_mask(uint32_t p_mask) {
	const uint32_t valid_bits = (GLES2_CONFIG->max_attrib_limit >= 32U) ? 0xFFFFFFFFU : ((1U << GLES2_CONFIG->max_attrib_limit) - 1U);
	const uint32_t clamped_mask = p_mask & valid_bits;
	uint32_t diff = enabled_vertex_attrib_mask ^ clamped_mask;
	if (diff == 0) {
		return;
	}
	for (uint32_t i = 0; i < GLES2_CONFIG->max_attrib_limit; i++) {
		const uint32_t bit = (1U << i);
		if (diff & bit) {
			if (clamped_mask & bit) {
				glEnableVertexAttribArray(i);
			} else {
				glDisableVertexAttribArray(i);
			}
		}
	}
	enabled_vertex_attrib_mask = clamped_mask;
}

void RasterizerSceneGLES2::SceneState::reset_gl_vertex_buffer_state() {
	if (GLES2_CONFIG->support_vao) {
		glBindVertexArray(0);
	}
	for (uint32_t i = 0; i < GLES2_CONFIG->max_attrib_limit; i++) {
		glDisableVertexAttribArray(i);
	}
	enabled_vertex_attrib_mask = 0;
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	current_array_buffer = 0;
	current_element_array_buffer = 0;
	instancing_attribs_dirty = true;
	glVertexAttrib4f(RS::ARRAY_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::reset_gl_vertex_buffer_state: reset vertex buffer state");
}

void RasterizerSceneGLES2::SceneState::reset_gl_state() {
	glDisable(GL_BLEND);
	current_blend_enabled = false;
	current_blend_mode = GLES2::SceneShaderData::BLEND_MODE_MIX;

	glBlendEquation(GL_FUNC_ADD);
	if (transparent_bg) {
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	}

	glDisable(GL_SCISSOR_TEST);
	current_scissor_test_enabled = false;

	glCullFace(GL_BACK);
	glEnable(GL_CULL_FACE);
	cull_mode = RS::CULL_MODE_BACK;

	glDepthMask(GL_FALSE);
	current_depth_draw_enabled = false;
	glDisable(GL_DEPTH_TEST);
	current_depth_test_enabled = false;

	current_array_buffer = 0;
	current_element_array_buffer = 0;
	enabled_vertex_attrib_mask = 0;
	instancing_attribs_dirty = true;
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::reset_gl_state: reset scene GL state");
}

void RasterizerSceneGLES2::SceneState::set_gl_blend_mode(GLES2::SceneShaderData::BlendMode p_mode) {
	if (current_blend_mode == p_mode) {
		return;
	}
	switch (p_mode) {
		case GLES2::SceneShaderData::BLEND_MODE_MIX:
		case GLES2::SceneShaderData::BLEND_MODE_ALPHA_TO_COVERAGE: {
			glBlendEquation(GL_FUNC_ADD);
			if (transparent_bg) {
				glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			} else {
				glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
			}
		} break;
		case GLES2::SceneShaderData::BLEND_MODE_ADD: {
			glBlendEquation(GL_FUNC_ADD);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_SRC_ALPHA, GL_ONE);
		} break;
		case GLES2::SceneShaderData::BLEND_MODE_SUB: {
			glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		} break;
		case GLES2::SceneShaderData::BLEND_MODE_MUL: {
			glBlendEquation(GL_FUNC_ADD);
			glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
		} break;
		case GLES2::SceneShaderData::BLEND_MODE_PREMULT_ALPHA: {
			glBlendEquation(GL_FUNC_ADD);
			if (transparent_bg) {
				glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			} else {
				glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
			}
		} break;
	}
	current_blend_mode = p_mode;
}

void RasterizerSceneGLES2::SceneState::set_gl_cull_mode(RS::CullMode p_mode) {
	if (cull_mode != p_mode) {
		if (p_mode == RS::CULL_MODE_DISABLED) {
			glDisable(GL_CULL_FACE);
		} else {
			if (cull_mode == RS::CULL_MODE_DISABLED) {
				// Last time was disabled, so enable and set proper face.
				glEnable(GL_CULL_FACE);
			}
			glCullFace(p_mode == RS::CULL_MODE_FRONT ? GL_FRONT : GL_BACK);
		}
		cull_mode = p_mode;
	}
}

bool RasterizerSceneGLES2::SceneState::check_and_mark_program_camera_bound(RID p_version, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants) {
	// Verify that this pass actually requires uniforms to be
	// binded.
	//
	// Improves performance by not rebinding all of the 30+ uniforms
	// in every single pass.
	const uint64_t ver_id = p_version.get_id();
	const uint32_t var_id = static_cast<uint32_t>(p_variant);
	ProgramCameraStateKey *keys = program_camera_state_cache.ptr();
	const uint32_t count = program_camera_state_cache.size();

	for (uint32_t i = 0; i < count; i++) {
		if (
			keys[i].version_id == ver_id &&
			keys[i].variant == var_id &&
			keys[i].spec_constants == p_spec_constants
		) {
			if (keys[i].generation == camera_pass_generation) {
				return true;
			}
			keys[i].generation = camera_pass_generation;
			return false;
		}
	}

	ProgramCameraStateKey new_key;
	new_key.version_id = ver_id;
	new_key.spec_constants = p_spec_constants;
	new_key.variant = var_id;
	new_key.generation = camera_pass_generation;
	program_camera_state_cache.push_back(new_key);
	return false;
}

/* BATCH */

bool RasterizerSceneGLES2::_batch_util_is_depth_pass() const {
    return bdata.pass_mode == PASS_MODE_SHADOW || bdata.pass_mode == PASS_MODE_DEPTH;
}

bool RasterizerSceneGLES2::_batch_util_is_depth_only_flags(uint32_t p_flags) const {
    return _batch_util_is_depth_pass() && !(p_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP);
}

bool RasterizerSceneGLES2::_batch_util_is_depth_alpha_flags(uint32_t p_flags) const {
    return _batch_util_is_depth_pass() && (p_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) != 0;
}

bool RasterizerSceneGLES2::_batch_util_is_depth_only_fvf(BatcherEnums::FVF p_fvf) {
    return p_fvf == BatcherEnums::FVF_3D_DEPTH_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ONLY;
}

bool RasterizerSceneGLES2::_batch_util_is_depth_alpha_fvf(BatcherEnums::FVF p_fvf) {
    return p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ALPHA;
}

bool RasterizerSceneGLES2::_batch_util_has_vertex_colors(BatcherEnums::FVF p_fvf, uint32_t p_batch_flags) {
    return (
        ((p_fvf == BatcherEnums::FVF_UNBATCHED || p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL || p_fvf == BatcherEnums::FVF_DEPTH_ALPHA) &&
         (p_batch_flags & BatcherEnums::BTF_3D_USES_COLORS) != 0) ||
        p_fvf == BatcherEnums::FVF_3D_TIER2_COLOR ||
        p_fvf == BatcherEnums::FVF_3D_TIER3_TANGENT ||
        p_fvf == BatcherEnums::FVF_3D_TIER4_PALETTE ||
        p_fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED ||
        p_fvf == BatcherEnums::FVF_REGULAR ||
        p_fvf == BatcherEnums::FVF_INSTANCED
    );
}

bool RasterizerSceneGLES2::_batch_util_promote_to_instancing(BatcherEnums::FVF p_fvf, uint32_t p_flags) const {
	if (GLES2_CONFIG->max_vertex_attribs < 16) {
		return false;
	}
	if (p_fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED || p_fvf == BatcherEnums::FVF_INSTANCED) {
		return true;
	}
	if (p_fvf == BatcherEnums::FVF_3D_DEPTH_MINIMAL || p_fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL) {
		return _render_item_state.curr_batch && _render_item_state.curr_batch->mpi_palette_capacity >= 2;
	}
	return false;
}

template <RasterizerSceneGLES2::AdditiveLightType p_additive_light_type>
void RasterizerSceneGLES2::_batch_util_collect_surface_unique_lights(const GeometryInstanceGLES2 *p_owner, const AABB &p_cull_aabb, LocalVector<uint32_t> &r_unique_lights) const {
    const LocalVector<uint32_t> &cache = (p_additive_light_type == ADDITIVE_LIGHT_OMNI) ? p_owner->omni_light_gl_cache : p_owner->spot_light_gl_cache;
    const LightData *lights = (p_additive_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
    const uint32_t max_count = (p_additive_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_light_count : scene_state.spot_light_count;

    const uint32_t count = cache.size();
    for (uint32_t l = 0; l < count; l++) {
        const uint32_t gl_id = cache[l];
        constexpr bool is_spot = (p_additive_light_type == ADDITIVE_LIGHT_SPOT);
        if (
            gl_id < max_count &&
            !r_unique_lights.has(gl_id) &&
            !_is_aabb_culled_by_positional_light(p_cull_aabb, lights[gl_id], is_spot)
        ) {
            r_unique_lights.push_back(gl_id);
        }
    }
}

template <RasterizerSceneGLES2::AdditiveLightType p_additive_light_type, bool p_is_batch>
void RasterizerSceneGLES2::_batch_util_get_unique_light_vector(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf) {
    r_unique_lights.clear();

    if constexpr (p_is_batch) {
        if (_render_item_state.curr_batch) {
            const BatchType::Batch3D &batch = *_render_item_state.curr_batch;
            for (uint32_t r = 0; r < batch.num_item_refs; r++) {
                const BatchType::BItemRef3D &ref = bdata.item_refs[batch.first_item_ref + r];
                const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(ref.surface);
                if (!surf || !surf->owner || ref.instance_count == 0) {
                    continue;
                }
                _batch_util_collect_surface_unique_lights<p_additive_light_type>(surf->owner, batch.bounding_aabb, r_unique_lights);
            }
        }
    } else if (p_surf && p_surf->owner) {
        _batch_util_collect_surface_unique_lights<p_additive_light_type>(p_surf->owner, p_surf->owner->transformed_aabb, r_unique_lights);
    }
}

// HACK:
// Explicit instantiations for cross-TU calls from the main scene rasteriser
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_OMNI, true>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_SPOT, true>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_OMNI, false>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);
template void RasterizerSceneGLES2::_batch_util_get_unique_light_vector<RasterizerSceneGLES2::ADDITIVE_LIGHT_SPOT, false>(LocalVector<uint32_t> &r_unique_lights, const GeometryInstanceSurface *p_surf);

#endif // GLES2_ENABLED
