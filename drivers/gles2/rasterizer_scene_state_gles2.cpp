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

uint64_t RasterizerSceneGLES2::_resolve_effective_vertex_input_mask(const GLES2::SceneShaderData *p_shader, bool p_is_depth_only, bool p_is_depth_alpha, bool p_uses_lightmap) const {
	uint64_t input_mask = p_shader ? p_shader->vertex_input_mask : 0xFFFFFFFFULL;
	if (bdata.pass_mode == PASS_MODE_MATERIAL || p_uses_lightmap) {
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
	const bool is_color_pass = (bdata.pass_mode == PASS_MODE_COLOR || bdata.pass_mode == PASS_MODE_COLOR_TRANSPARENT);

	if (use_shadow_override) {
		state.material = p_surface->material_shadow ? p_surface->material_shadow : p_surface->material;
		state.shader = p_surface->shader_shadow ? p_surface->shader_shadow : p_surface->shader;
	} else if (is_color_pass && unlikely(get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_OVERDRAW) && overdraw_material_data_ptr) {
		// Override all color surfaces with the additive unshaded overdraw material.
		state.material = overdraw_material_data_ptr;
		state.shader = overdraw_material_data_ptr->shader_data;
	} else if (is_color_pass && unlikely(get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_LIGHTING) && default_material_data_ptr) {
		// Override all color surfaces with the neutral default lighting material.
		state.material = default_material_data_ptr;
		state.shader = default_material_data_ptr->shader_data;
	} else {
		state.material = p_surface->material;
		state.shader = p_surface->shader;
	}

	if (bdata.pass_mode == PASS_MODE_MATERIAL || (use_shadow_override && (p_surface->flags & GeometryInstanceSurface::FLAG_USES_DOUBLE_SIDED_SHADOWS))) {
		// Disable backface culling during UV2 material baking so mirrored/inverted UV2 islands are not discarded.
		state.cull_mode = RS::CULL_MODE_DISABLED;
	} else if (state.shader) {
		state.cull_mode = state.shader->cull_mode;
	} else if (p_surface->shader) {
		state.cull_mode = p_surface->shader->cull_mode;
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

uint64_t RasterizerSceneGLES2::_get_pass_spec_constants(const GeometryInstanceSurface *p_surface) const {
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

	// Resolve per-surface lightmap specialization constants during color passes.
	const bool is_color_pass = (bdata.pass_mode == PASS_MODE_COLOR || bdata.pass_mode == PASS_MODE_COLOR_TRANSPARENT);
	if (is_color_pass && p_surface && p_surface->owner && !(spec_constants & SceneShaderGLES2::DISABLE_LIGHTMAP)) {
		const GeometryInstanceGLES2 *owner = p_surface->owner;
		if (owner->lightmap_instance.is_valid()) {
			GLES2::LightStorage *light_storage = GLES2::LightStorage::get_singleton();
			GLES2::LightmapInstance *li = light_storage->get_lightmap_instance(owner->lightmap_instance);
			GLES2::Lightmap *lm = li ? light_storage->get_lightmap(li->lightmap) : nullptr;
			if (lm && lm->light_texture.is_valid()) {
				spec_constants |= SceneShaderGLES2::USE_LIGHTMAP;
				if (lm->uses_spherical_harmonics) {
					spec_constants |= SceneShaderGLES2::USE_SH_LIGHTMAP;
				}
				if (lightmap_bicubic_upscale) {
					spec_constants |= SceneShaderGLES2::LIGHTMAP_BICUBIC_FILTER;
				}
			}
		} else if (owner->lightmap_sh != nullptr) {
			spec_constants |= SceneShaderGLES2::USE_LIGHTMAP_CAPTURE;
		}
	}

	return spec_constants;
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
	current_positional_shadow_tex = 0;
	current_positional_shadow_target = 0;
	current_spot_projector_tex = 0;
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

#endif // GLES2_ENABLED
