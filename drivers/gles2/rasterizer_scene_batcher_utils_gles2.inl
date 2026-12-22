/**************************************************************************/
/*  rasterizer_scene_batcher_utils_gles2.inl                              */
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

#ifndef RASTERIZER_SCENE_BATCHER_UTILS_GLES2_INL
#define RASTERIZER_SCENE_BATCHER_UTILS_GLES2_INL

#ifdef GLES2_ENABLED

#include "storage/config.h"
#include "storage/light_storage.h"
#include "storage/material_storage.h"
#include "storage/mesh_storage.h"
#include "storage/texture_storage.h"

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane>
void RasterizerSceneGLES2::_batch_util_draw_surface_ranges(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants, const uint32_t *p_cull_chunk_ids, uint32_t p_cull_chunk_count, AdditiveLightType p_light_type) {
	if constexpr (p_lane == LANE_BRI_SMDD) {
		if (!p_ctx.bound_state || !p_ctx.bound_state->valid) {
			return;
		}
	} else if constexpr (p_lane == LANE_SMSG) {
		if (!p_ctx.batch || !p_ctx.shader || !p_ctx.surface) {
			return;
		}
	} else if constexpr (p_lane == LANE_RSII) {
		if (!p_ctx.surface || !p_ctx.shader) {
			return;
		}
	}

	GLES2::MeshStorage *mesh_storage = GLES2::MeshStorage::get_singleton();
	uint32_t range_count = 0U;
	if (p_ctx.surface && p_ctx.surface->surface && p_ctx.surface->lod_index == 0) {
		range_count = mesh_storage->mesh_surface_get_draw_range_count(p_ctx.surface->surface);
	}
	const bool use_ranges = (range_count > 1U) && (p_lane != LANE_BRI_SMDD || p_ctx.bound_state->is_single_mesh);
	const uint32_t loop_count = use_ranges ? range_count : 1U;

	for (uint32_t dr = 0; dr < loop_count; dr++) {
		const GLES2::Mesh::Surface::DrawRange *range = nullptr;
		if (use_ranges) {
			range = mesh_storage->mesh_surface_get_draw_range(p_ctx.surface->surface, dr);
			if (!range) {
				continue;
			}
		}

		if constexpr (p_lane == LANE_BRI_SMDD) {
			if (use_ranges) {
				BatchBoundGeometryStateGLES2 range_state = *p_ctx.bound_state;
				if (!_batch_bind_single_mesh_draw_buffers(p_ctx.has_vertex_colors, range_state, range->vertex_offset)) {
					continue;
				}
				const uint32_t draw_cnt = (range->index_count > 0) ? range->index_count : range->vertex_count;
				const uint32_t draw_ofs = range_state.use_index_buffer ? range->index_offset : 0U;
				_batch_util_batch_draw_bound_buffers(p_ctx.primitive, draw_ofs, draw_cnt, range_state);
			} else {
				_batch_util_batch_draw_bound_buffers(p_ctx.primitive, 0, p_ctx.draw_count, *p_ctx.bound_state);
			}
		} else {
			bool use_ibo = p_ctx.use_index_buffer;
			int draw_cnt = p_ctx.drawn_count;
			GLenum idx_type = p_ctx.index_type;
			uint32_t i_offset = 0;

			if (use_ranges) {
				const bool use_wireframe = (p_ctx.primitive_gl == GL_LINES && p_ctx.primitive == RS::PRIMITIVE_TRIANGLES);
				_batch_util_bind_surface_static_arrays_and_ibo(p_ctx.surface, p_ctx.input_mask, p_lane == LANE_RSII, range->vertex_offset, use_wireframe, use_ibo, draw_cnt, idx_type);
				if (use_wireframe) {
					// Wireframe IBO stores 2 line indices per triangle index (or per unindexed vertex).
					i_offset = (range->index_count > 0) ? (range->index_offset * 2U) : (range->vertex_offset * 2U);
					draw_cnt = static_cast<int>((range->index_count > 0 ? range->index_count : range->vertex_count) * 2U);
				} else {
					i_offset = range->index_offset;
					draw_cnt = (range->index_count > 0) ? static_cast<int>(range->index_count) : static_cast<int>(range->vertex_count);
				}
			}

			if constexpr (p_lane == LANE_SMSG) {
				const LightData *cull_lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
				for (uint32_t r = 0; r < p_ctx.batch->num_item_refs; r++) {
					const BatchType::BItemRef3D &ref = bdata.item_refs[p_ctx.batch->first_item_ref + r];
					if (p_cull_chunk_ids && p_cull_chunk_count > 0) {
						const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(ref.surface);
						if (!surf || !surf->owner || ref.instance_count == 0) {
							continue;
						}
						const LocalVector<uint32_t> &light_cache = (p_light_type == ADDITIVE_LIGHT_OMNI) ? surf->owner->omni_light_gl_cache : surf->owner->spot_light_gl_cache;
						if (!_light_cache_has_any_in_chunk(light_cache, p_cull_chunk_ids, p_cull_chunk_count) || _is_aabb_culled_by_positional_light_chunk(surf->owner->transformed_aabb, cull_lights, p_cull_chunk_ids, p_cull_chunk_count, p_light_type == ADDITIVE_LIGHT_SPOT)) {
							continue;
						}
					}
					_batch_util_draw_item_ref_instances(ref, p_ctx.shader->version, p_variant, p_spec_constants, p_ctx.promote_to_instancing, use_ibo, p_ctx.primitive_gl, draw_cnt, idx_type, i_offset);
				}
			} else if constexpr (p_lane == LANE_RSII) {
				_batch_util_draw_surface_instances(p_ctx.surface, p_ctx.world_xform, p_ctx.instances, p_ctx.mm, p_ctx.shader->version, p_variant, p_spec_constants, p_ctx.promote_to_instancing, use_ibo, p_ctx.primitive_gl, draw_cnt, idx_type, i_offset);
			}
		}
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane, RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_dispatch_lane_draw(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants, GLint p_palette_loc, GLint p_color_palette_loc, const uint32_t *p_cull_chunk_ids, uint32_t p_cull_chunk_count) {
	if constexpr (p_lane == LANE_MPI) {
		if (p_ctx.batch && p_ctx.bound_state && p_ctx.bound_state->valid) {
			const LightData *cull_lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
			_batch_dispatch_mpi_chunks(*p_ctx.batch, p_ctx.primitive, *p_ctx.bound_state, p_palette_loc, p_color_palette_loc, cull_lights, p_cull_chunk_ids, p_cull_chunk_count, p_light_type == ADDITIVE_LIGHT_SPOT);
		}
	} else {
		_batch_util_draw_surface_ranges<p_lane>(p_ctx, p_variant, p_spec_constants, p_cull_chunk_ids, p_cull_chunk_count, p_light_type);
	}
}

template <RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms(const uint32_t *p_light_ids, uint32_t p_count, RID p_version, SceneShaderGLES2::ShaderVariant p_variant, uint64_t p_spec_constants) {
	if constexpr (p_light_type == ADDITIVE_LIGHT_OMNI || p_light_type == ADDITIVE_LIGHT_SPOT) {
		GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();
		const LightData *lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
		constexpr SceneShaderGLES2::Uniforms count_uniform = (p_light_type == ADDITIVE_LIGHT_OMNI) ? SceneShaderGLES2::OMNI_LIGHT_COUNT : SceneShaderGLES2::SPOT_LIGHT_COUNT;

		material_storage->shaders.scene_shader.version_set_uniform(count_uniform, static_cast<int>(p_count), p_version, p_variant, p_spec_constants);
		// Vertex-stage shadow coordinate is only valid for single-light shadowed draws.
		bool pos_shadow_active = (p_count == 1U && lights[p_light_ids[0]].shadow_opacity > 0.001f);
		if (pos_shadow_active) {
			const uint32_t light_id = p_light_ids[0];
			GLES2::LightInstance *li = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_light_sort[light_id].instance : scene_state.spot_light_sort[light_id].instance;

			if (li && li->shadow_id >= 0 && scene_state.current_shadow_atlas.is_valid()) {
				const ShadowData &shadow_data = scene_state.positional_shadows[li->shadow_id];
				const Projection shadow_mtx = _gl_array_to_projection(shadow_data.shadow_matrix);
				const Vector3 light_pos(shadow_data.light_position[0], shadow_data.light_position[1], shadow_data.light_position[2]);

				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_MATRIX, shadow_mtx, p_version, p_variant, p_spec_constants);
				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_LIGHT_POSITION, light_pos, p_version, p_variant, p_spec_constants);
				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_NORMAL_BIAS, shadow_data.shadow_normal_bias, p_version, p_variant, p_spec_constants);
				material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_ATLAS_PIXEL_SIZE, shadow_data.shadow_atlas_pixel_size, p_version, p_variant, p_spec_constants);

				// Bind positional shadow map to texunit:-3 only when the texture or target changes,
				// and immediately restore active texture unit to GL_TEXTURE0.
				const GLuint shadow_tex = GLES2::LightStorage::get_singleton()->light_instance_get_shadow_texture(li->self, scene_state.current_shadow_atlas);
				constexpr GLenum shadow_target = (p_light_type == ADDITIVE_LIGHT_OMNI) ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
				if (scene_state.current_positional_shadow_tex != shadow_tex || scene_state.current_positional_shadow_target != shadow_target) {
					glActiveTexture(GL_TEXTURE0 + GLES2_CONFIG->max_texture_image_units - 3);
					if (scene_state.current_positional_shadow_tex != 0 && scene_state.current_positional_shadow_target != 0 && scene_state.current_positional_shadow_target != shadow_target) {
						glBindTexture(scene_state.current_positional_shadow_target, 0);
					}
					glBindTexture(shadow_target, shadow_tex);
					glActiveTexture(GL_TEXTURE0);
					scene_state.current_positional_shadow_tex = shadow_tex;
					scene_state.current_positional_shadow_target = shadow_target;
					GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms: bind positional shadow texture");
				}
			} else {
				pos_shadow_active = false;
			}
		}
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::POSITIONAL_SHADOW_ENABLED, pos_shadow_active, p_version, p_variant, p_spec_constants);

		if constexpr (p_light_type == ADDITIVE_LIGHT_SPOT) {
			bool spot_projector_active = (
				p_count == 1U &&
				scene_state.spot_projectors != nullptr &&
				scene_state.spot_projectors[p_light_ids[0]].active
			);
			if (spot_projector_active) {
				const SpotProjectorData &proj_data = scene_state.spot_projectors[p_light_ids[0]];
				const GLuint proj_tex = GLES2::TextureStorage::get_singleton()->texture_get_texid(proj_data.texture);
				if (proj_tex != 0) {
					const Projection proj_mtx = _gl_array_to_projection(proj_data.matrix);
					material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::SPOT_PROJECTOR_MATRIX, proj_mtx, p_version, p_variant, p_spec_constants);

					// Bind spot projector texture to texunit:-7 only when the texture changes,
					// and immediately restore GL_TEXTURE0.
					if (scene_state.current_spot_projector_tex != proj_tex) {
						glActiveTexture(GL_TEXTURE0 + GLES2_CONFIG->max_texture_image_units - 7);
						glBindTexture(GL_TEXTURE_2D, proj_tex);
						glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
						glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
						glActiveTexture(GL_TEXTURE0);
						scene_state.current_spot_projector_tex = proj_tex;
						GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms: bind spot projector texture");
					}
				} else {
					spot_projector_active = false;
				}
			}
			material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::SPOT_PROJECTOR_ENABLED, spot_projector_active, p_version, p_variant, p_spec_constants);
		}

		const GLuint current_program = material_storage->shaders.scene_shader.get_current_program();
		if (unlikely(current_program == 0)) {
			return;
		}
		const SceneState::ProgramAdditiveLightLocations &locs = scene_state.get_or_query_additive_light_locations(current_program);
		const SceneState::AdditiveLightSlotLocations *slots = (p_light_type == ADDITIVE_LIGHT_OMNI) ? locs.omni : locs.spot;

		for (uint32_t slot = 0; slot < p_count; slot++) {
			const LightData &light = lights[p_light_ids[slot]];
			if (slots[slot].position_inv_radius != -1) {
				glUniform4f(slots[slot].position_inv_radius, light.position[0], light.position[1], light.position[2], light.inv_radius);
			}
			if (slots[slot].direction_size != -1) {
				glUniform4f(slots[slot].direction_size, light.direction[0], light.direction[1], light.direction[2], light.size);
			}
			if (slots[slot].color_attenuation != -1) {
				glUniform4f(slots[slot].color_attenuation, light.color[0], light.color[1], light.color[2], light.attenuation);
			}
			if (slots[slot].cone_attenuation_angle_specular_shadow != -1) {
				glUniform4f(slots[slot].cone_attenuation_angle_specular_shadow, light.inv_spot_attenuation, light.cos_spot_angle, light.specular_amount, light.shadow_opacity);
			}
		}
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_upload_additive_light_chunk_uniforms: glUniform4f");
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane, RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_dispatch_positional_light_chunks(const LocalVector<uint32_t> &p_unique_lights, const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_additive_variant, uint64_t p_pass_spec, GLint p_palette_loc, GLint p_color_palette_loc) {
	const uint32_t light_count = p_unique_lights.size();
	if (light_count == 0) {
		return;
	}
	const LightData *lights = (p_light_type == ADDITIVE_LIGHT_OMNI) ? scene_state.omni_lights : scene_state.spot_lights;
	const uint32_t max_chunk = MAX(1U, MIN(SceneState::MAX_ADDITIVE_BATCH_LIGHTS, static_cast<uint32_t>(GLES2_CONFIG->max_lights_per_object)));
	const uint32_t *ids_ptr = p_unique_lights.ptr();

	// Pack unshadowed lights into multi-light chunks and dispatch shadowed or projector lights individually
	// so slot 0 shadow coord, texunit:-3 shadow maps, and texunit:-7 spot projectors stay isolated per light.
	uint32_t unshadowed_chunk[SceneState::MAX_ADDITIVE_BATCH_LIGHTS] = {};
	uint32_t unshadowed_count = 0;

	for (uint32_t i = 0; i < light_count; i++) {
		const uint32_t light_id = ids_ptr[i];
		const bool has_shadow = (lights[light_id].shadow_opacity > 0.001f);
		const bool has_projector = (
			p_light_type == ADDITIVE_LIGHT_SPOT &&
			scene_state.spot_projectors != nullptr &&
			scene_state.spot_projectors[light_id].active
		);
		if (has_shadow || has_projector) {
			_batch_util_upload_additive_light_chunk_uniforms<p_light_type>(&light_id, 1U, p_ctx.shader->version, p_additive_variant, p_pass_spec);
			_batch_util_dispatch_lane_draw<p_lane, p_light_type>(p_ctx, p_additive_variant, p_pass_spec, p_palette_loc, p_color_palette_loc, &light_id, 1U);
		} else {
			unshadowed_chunk[unshadowed_count++] = light_id;
			if (unshadowed_count == max_chunk) {
				_batch_util_upload_additive_light_chunk_uniforms<p_light_type>(unshadowed_chunk, unshadowed_count, p_ctx.shader->version, p_additive_variant, p_pass_spec);
				_batch_util_dispatch_lane_draw<p_lane, p_light_type>(p_ctx, p_additive_variant, p_pass_spec, p_palette_loc, p_color_palette_loc, unshadowed_chunk, unshadowed_count);
				unshadowed_count = 0;
			}
		}
	}

	if (unshadowed_count > 0) {
		_batch_util_upload_additive_light_chunk_uniforms<p_light_type>(unshadowed_chunk, unshadowed_count, p_ctx.shader->version, p_additive_variant, p_pass_spec);
		_batch_util_dispatch_lane_draw<p_lane, p_light_type>(p_ctx, p_additive_variant, p_pass_spec, p_palette_loc, p_color_palette_loc, unshadowed_chunk, unshadowed_count);
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane, RasterizerSceneGLES2::AdditiveLightType p_light_type>
void RasterizerSceneGLES2::_batch_util_render_lane_additive_light_type(const LocalVector<uint32_t> &p_unique_lights, const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_additive_variant, uint64_t p_additive_base_spec) {
	const uint32_t light_count = p_unique_lights.size();
	if (light_count == 0) {
		return;
	}

	GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();
	constexpr uint64_t light_spec_flag = (p_light_type == ADDITIVE_LIGHT_OMNI) ? SceneShaderGLES2::ADDITIVE_OMNI : SceneShaderGLES2::ADDITIVE_SPOT;
	const uint64_t pass_spec = p_additive_base_spec | SceneShaderGLES2::USE_ADDITIVE_LIGHTING | light_spec_flag;

	if (!material_storage->shaders.scene_shader.version_bind_shader(p_ctx.shader->version, p_additive_variant, pass_spec)) {
		return;
	}

	p_ctx.material->bind_uniforms();
	_bind_scene_camera_uniforms(p_ctx.shader->version, p_additive_variant, pass_spec);

	GLint palette_loc = -1;
	GLint color_palette_loc = -1;
	if constexpr (p_lane == LANE_BRI_SMDD || p_lane == LANE_MPI) {
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES2::WORLD_TRANSFORM, p_ctx.world_xform, p_ctx.shader->version, p_additive_variant, pass_spec);
	}
	if constexpr (p_lane == LANE_MPI) {
		palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_PALETTE, p_ctx.shader->version, p_additive_variant, pass_spec);
		color_palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_COLOR_PALETTE, p_ctx.shader->version, p_additive_variant, pass_spec);
	}

	_batch_util_dispatch_positional_light_chunks<p_lane, p_light_type>(p_unique_lights, p_ctx, p_additive_variant, pass_spec, palette_loc, color_palette_loc);

	if constexpr (p_light_type == ADDITIVE_LIGHT_OMNI) {
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_render_lane_additive_light_type: OMNI");
	} else {
		GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_render_lane_additive_light_type: SPOT");
	}
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane>
void RasterizerSceneGLES2::_batch_util_execute_lane_additive_passes(const LaneDrawContextGLES2 &p_ctx, uint64_t p_spec_constants) {
	if (
		_is_any_additive_replay() ||
		bdata.pass_mode != PASS_MODE_COLOR_TRANSPARENT ||
		!p_ctx.material ||
		!p_ctx.shader ||
		p_ctx.shader->unshaded
	) {
		return;
	}
	constexpr bool IS_BATCH_LANE = (p_lane != LANE_RSII);

	LocalVector<uint32_t> &unique_omni = scene_state.group_omni_lights_scratch;
	LocalVector<uint32_t> &unique_spot = scene_state.group_spot_lights_scratch;
	_batch_util_get_unique_light_vector<ADDITIVE_LIGHT_OMNI, IS_BATCH_LANE>(unique_omni, p_ctx.surface);
	_batch_util_get_unique_light_vector<ADDITIVE_LIGHT_SPOT, IS_BATCH_LANE>(unique_spot, p_ctx.surface);

	if (unique_omni.is_empty() && unique_spot.is_empty()) {
		return;
	}

	scene_state.additive_pass_mutated_state = true;
	bool was_blend = false;
	GLES2::SceneShaderData::BlendMode was_blend_mode = GLES2::SceneShaderData::BLEND_MODE_MIX;
	bool was_depth_draw = false;

	// Save state
	_batch_util_begin_additive_light_gl_state(was_blend, was_blend_mode, was_depth_draw);

	const SceneShaderGLES2::ShaderVariant additive_variant = p_ctx.promote_to_instancing ? SceneShaderGLES2::MODE_ADDITIVE_INSTANCING : SceneShaderGLES2::MODE_ADDITIVE;
	const uint64_t additive_base_spec = p_spec_constants & ~SceneShaderGLES2::BASE_PASS;

	// Render lights
	_batch_util_render_lane_additive_light_type<p_lane, ADDITIVE_LIGHT_OMNI>(unique_omni, p_ctx, additive_variant, additive_base_spec);
	_batch_util_render_lane_additive_light_type<p_lane, ADDITIVE_LIGHT_SPOT>(unique_spot, p_ctx, additive_variant, additive_base_spec);

	// Unbind positional shadow and projector textures before returning to transparent base passes.
	_unbind_positional_light_textures();

	// Restore state
	_batch_util_end_additive_light_gl_state(was_blend, was_blend_mode, was_depth_draw);
}

template <RasterizerSceneGLES2::BatchLaneGLES2 p_lane>
void RasterizerSceneGLES2::_batch_util_execute_lane_passes(const LaneDrawContextGLES2 &p_ctx, SceneShaderGLES2::ShaderVariant p_base_variant, uint64_t p_spec_constants) {
	// =====================================
	// Base pass (directional, ambient, IBL)
	// =====================================
	GLint base_palette_loc = -1;
	GLint base_color_palette_loc = -1;
	if constexpr (p_lane == LANE_MPI) {
		GLES2::MaterialStorage *material_storage = GLES2::MaterialStorage::get_singleton();

		if (p_ctx.shader) {
			base_palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_PALETTE, p_ctx.shader->version, p_base_variant, p_spec_constants);
			base_color_palette_loc = material_storage->shaders.scene_shader.version_get_uniform(SceneShaderGLES2::MULTIMESH_COLOR_PALETTE, p_ctx.shader->version, p_base_variant, p_spec_constants);
		}
	}
	if (scene_state.is_positional_additive_replay) {
		// Dispatch packed positional light chunks using the already-bound
		// additive program and material state.
		if (scene_state.current_positional_additive_type == ADDITIVE_LIGHT_OMNI) {
			_batch_util_dispatch_positional_light_chunks<p_lane, ADDITIVE_LIGHT_OMNI>(scene_state.group_omni_lights_scratch, p_ctx, p_base_variant, p_spec_constants, base_palette_loc, base_color_palette_loc);
			GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_execute_lane_passes: POSITIONAL_REPLAY_OMNI");
		} else {
			_batch_util_dispatch_positional_light_chunks<p_lane, ADDITIVE_LIGHT_SPOT>(scene_state.group_spot_lights_scratch, p_ctx, p_base_variant, p_spec_constants, base_palette_loc, base_color_palette_loc);
			GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_execute_lane_passes: POSITIONAL_REPLAY_SPOT");
		}
		return;
	}
	_batch_util_dispatch_lane_draw<p_lane>(p_ctx, p_base_variant, p_spec_constants, base_palette_loc, base_color_palette_loc);
	GL_CHECK_ERROR("GLES2::RasterizerSceneGLES2::_batch_util_execute_lane_passes: BASE_PASS");

	// =====================================
	// Additive passes (omni & spot lights)
	// =====================================
	_batch_util_execute_lane_additive_passes<p_lane>(p_ctx, p_spec_constants);
	_invalidate_state_if_additive_mutated();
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
			const bool is_bri_or_smdd = (
				batch.fvf != BatcherEnums::FVF_3D_SAME_MESH_LOOP &&
				batch.fvf != BatcherEnums::FVF_3D_PALETTE_INSTANCED &&
				batch.mpi_palette_capacity < 2
			);
			if (is_bri_or_smdd && batch.num_item_refs > 0) {
				// BRI batches share an identical hashes across all refs,
				// so an unlit first owner means the entire batch has no paired lights.
				const BatchType::BItemRef3D &first_ref = bdata.item_refs[batch.first_item_ref];
				const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(first_ref.surface);
				if (first_surf && first_surf->owner && first_surf->owner->omni_light_gl_cache.is_empty() && first_surf->owner->spot_light_gl_cache.is_empty()) {
					return;
				}
			}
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

#endif // GLES2_ENABLED

#endif // RASTERIZER_SCENE_BATCHER_UTILS_GLES2_INL
