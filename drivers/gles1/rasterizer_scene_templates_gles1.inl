/**************************************************************************/
/*  rasterizer_scene_templates_gles1.inl                                  */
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

#ifndef RASTERIZER_SCENE_TEMPLATES_GLES1_INL
#define RASTERIZER_SCENE_TEMPLATES_GLES1_INL

#ifdef GLES1_ENABLED

#include "servers/rendering/rendering_server_default.h"
#include "storage/config.h"
#include "storage/light_storage.h"

template <RasterizerSceneGLES1::PassMode p_pass_mode>
void RasterizerSceneGLES1::_render_list_template(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_from_element, uint32_t p_to_element, bool p_alpha_pass, bool p_replay) {
	if (p_from_element >= p_to_element) {
		return;
	}

	int count = p_to_element - p_from_element;
	GeometryInstanceSurface **surfaces = &p_params->elements[p_from_element];

	glFrontFace(p_params->reverse_cull ? GL_CW : GL_CCW);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_list_template: glFrontFace");

	// Save the spec constant, uv_offset, wireframe flag, and render_info
	scene_state.current_spec_constants = p_params->spec_constant_base_flags;
	scene_state.current_uv_offset = p_params->uv_offset;
	scene_state.current_force_wireframe = p_params->force_wireframe;
	scene_state.current_render_info = p_render_data->render_info;

	// Record objects and check redraw requirements before batching
	bool should_request_redraw = false;
	for (int i = 0; i < count; i++) {
		if (surfaces[i]->shader && surfaces[i]->shader->uses_time) {
			should_request_redraw = true;
			break;
		}
	}

	// Record info
	if constexpr (p_pass_mode != PASS_MODE_DEPTH) {
		// Don't count elements during depth pre-pass to match the RD renderers.
		if (p_render_data->render_info && !p_replay) {
			RS::ViewportRenderInfoType info_type;
			if constexpr (p_pass_mode == PASS_MODE_SHADOW) {
				info_type = RS::VIEWPORT_RENDER_INFO_TYPE_SHADOW;
			} else {
				info_type = RS::VIEWPORT_RENDER_INFO_TYPE_VISIBLE;
			}
			p_render_data->render_info->info[info_type][RS::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] += count;
		}
	}

	// For client-side memory management, we always
	// want to reset the offsets so that.
	if (!p_replay && !GLES1_CONFIG->support_vbo) {
		bdata.current_vbo_byte_offset = 0;
		bdata.current_ibo_byte_offset = 0;
	}

	// Dispatch batch processor or immediate drawer

	// When wireframe debug draw is forced, we must bypass batching and
	// binds its static wireframe IBO (or client-memory fallback).
	// Keep PASS_MODE_MATERIAL routed through the batcher so UV2-to-position remapping runs.
	if (unlikely(p_params->force_wireframe && p_pass_mode != PASS_MODE_MATERIAL)) {
		bdata.pass_mode = p_pass_mode;
		_render_item_state.reset();
		batch_debugger_record_immediate_pass<p_pass_mode>(surfaces, count, p_replay);
		scene_render_items_implementation(surfaces, count, p_render_data->cam_transform, p_alpha_pass);
	} else {
		batch_scene_render_items<p_pass_mode>(surfaces, count, p_render_data->cam_transform, p_alpha_pass, p_replay);
	}

	scene_state.current_force_wireframe = false;
	scene_state.current_render_info = nullptr;

	if (should_request_redraw) {
		RenderingServerDefault::redraw_request();
	}

	// Clean-up
	glFrontFace(GL_CCW);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_list_template: glFrontFace restore");
}

template <RasterizerSceneGLES1::PassMode p_pass_mode>
void RasterizerSceneGLES1::_execute_scene_additive_light_pass(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass) {
	scene_state.is_additive_pass = true;
	if (scene_state.ubo.directional_light_count == 0 && scene_state.omni_light_count == 0 && scene_state.spot_light_count == 0) {
		return;
	}

	scene_state.enable_gl_blend(true);
	if (GLES1_CONFIG->support_blend_func_separate) {
		if (p_alpha_pass) {
			// Pre-multiplied alpha blend for lighting over transparent
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		} else {
			glBlendFuncSeparateOES(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
		}
	} else {
		glBlendFunc(p_alpha_pass ? GL_SRC_ALPHA : GL_ONE, GL_ONE);
	}
	if (GLES1_CONFIG->support_blend_subtract) {
		glBlendEquationOES(GL_FUNC_ADD_OES);
	}

	glDepthFunc(GL_GEQUAL);
	glEnable(GL_POLYGON_OFFSET_FILL);
	GLES1::Router::polygon_offset(1.0f, 1.0f);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_execute_scene_additive_light_pass: setup additive blend");

	{
		// The state machine will be automatically cleaned after
		// we escape this scope.
		GLMatrixScope mod_scope(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

		_render_additive_light_passes<p_pass_mode>(p_params, p_render_data, p_element_count, p_alpha_pass);
	}

	glDisable(GL_POLYGON_OFFSET_FILL);
	glDepthFunc(GL_GEQUAL); // Restore depth test for following passes
	scene_state.enable_gl_blend(false);
	scene_state.enable_gl_depth_draw(true);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_execute_scene_additive_light_pass: additive pass complete");
}

template <RasterizerSceneGLES1::PassMode p_pass_mode>
void RasterizerSceneGLES1::_render_active_light_chunks(const LocalVector<GlActiveLight> &p_lights, int p_chunk_capacity, RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass) {
	const int light_count = static_cast<int>(p_lights.size());
	if (p_chunk_capacity <= 0 || light_count <= 0) {
		return;
	}

	// Process unshadowed lights in chunks
	for (int chunk_start = 0; chunk_start < light_count; chunk_start += p_chunk_capacity) {
		if (unlikely(_budget_is_enabled() && _budget_exceeded())) {
			break;
		}
		int chunk_count = MIN(p_chunk_capacity, light_count - chunk_start);

		// Capture the current chunk mask
		scene_state.active_chunk_light_count = static_cast<uint32_t>(chunk_count);
		scene_state.active_chunk_directional_mask = 0;
		scene_state.active_chunk_positional_mask = 0;
		scene_state.active_chunk_static_mask = 0;
		_gl_set_light_chunk_state(chunk_count);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_active_light_chunks: chunk boundary begin");

		glMatrixMode(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

		bool chunk_has_directional = false;
		bool chunk_bounds_init = false;
		AABB chunk_bounds;

		for (int i = 0; i < chunk_count; i++) {
			_gl_setup_active_light_and_bounds(p_lights[chunk_start + i], i, chunk_has_directional, chunk_bounds_init, chunk_bounds);
		}

		scene_state.has_active_light_bounds = !chunk_has_directional && chunk_bounds_init;
		scene_state.active_light_bounds = chunk_bounds;

		// We flag this as a replay pass so the batcher bypasses geometry repacking
		// and uses the VBO offsets calculated during the base pass.
		_render_list_template<p_pass_mode>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);
		scene_state.has_active_light_bounds = false;

		// Reset current chunk
		scene_state.active_chunk_light_count = 0;
		scene_state.active_chunk_directional_mask = 0;
		scene_state.active_chunk_positional_mask = 0;
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_active_light_chunks: chunk boundary end");
	}
}

template <RasterizerSceneGLES1::PassMode p_pass_mode>
void RasterizerSceneGLES1::_render_additive_light_passes(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass) {
	_gl_setup_light(false);
	_gl_setup_ambient_model(Color(0, 0, 0, 1));
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_additive_light_passes: zero global ambient");

	int max_lights = GLES1_CONFIG->max_lights;
	glDisable(GL_LIGHT0 + (max_lights - 1));

	int chunk_capacity = _get_light_chunk_capacity(); // 0 to max_lights - 2 are available
	int total_lights = (
		scene_state.ubo.directional_light_count +
		scene_state.omni_light_count +
		scene_state.spot_light_count
	);

	// Resolve hardware tier for positional lighting, falling back to Low Tier if LUTs are unavailable.
	PositionalLightTier light_tier = _get_positional_light_tier();
	if (
		light_tier != LIGHT_TIER_LOW &&
		(scene_state.projective_light.lut_radial_xy == 0 || scene_state.projective_light.lut_z_ramp == 0)
	) {
		light_tier = LIGHT_TIER_LOW;
	}

	// Keep directional and positional queues separate so trailing directional lights
	// never disable chunk wide AABB culling for positional light chunks.
	LocalVector<GlActiveLight> directional_active_lights;
	LocalVector<GlActiveLight> positional_active_lights;
	LocalVector<GlActiveLight> shadow_lights;

	directional_active_lights.reserve(scene_state.ubo.directional_light_count);
	positional_active_lights.reserve(scene_state.omni_light_count + scene_state.spot_light_count);
	shadow_lights.reserve(total_lights);

	int shadow_light_idx = 0;

	// Split active lights into chunkable (unshadowed) and isolated (shadowed) queues
	for (uint32_t i = 0; i < scene_state.ubo.directional_light_count; i++) {
		if (scene_state.directional_lights[i].shadow_opacity <= 0.0f) {
			// Skip unshadowed directional lights already evaluated in the base pass.
			if (i < SceneState::MAX_CHUNK_LIGHTS && (scene_state.base_pass_directional_light_mask & (1U << i)) != 0U) {
				continue;
			}
			directional_active_lights.push_back({ RS::LIGHT_DIRECTIONAL, i });
		} else {
			shadow_lights.push_back({ RS::LIGHT_DIRECTIONAL, i });
			shadow_light_idx++;
		}
	}
	for (uint32_t i = 0; i < scene_state.omni_light_count; i++) {
		const GlActiveLight omni_light = { RS::LIGHT_OMNI, i };
		GLES1::LightInstance *omni_li = nullptr;
		if (light_tier != LIGHT_TIER_LOW) {
			// Mid and High tiers handle both unshadowed and 6-face shadowed
			// omni lights in the isolated projective pass.
			positional_active_lights.push_back(omni_light);
		} else if (_can_use_omni_6face_shadow(omni_light, p_render_data, omni_li)) {
			shadow_lights.push_back(omni_light);
			shadow_light_idx++;
		} else {
			positional_active_lights.push_back(omni_light);
		}
	}
	for (uint32_t i = 0; i < scene_state.spot_light_count; i++) {
		if (light_tier != LIGHT_TIER_LOW) {
			// Mid and High tiers handle both unshadowed and shadowed
			// spot lights in the isolated projective pass.
			positional_active_lights.push_back({ RS::LIGHT_SPOT, i });
		} else if (scene_state.spot_lights[i].shadow_opacity <= 0.0f) {
			positional_active_lights.push_back({ RS::LIGHT_SPOT, i });
		} else {
			shadow_lights.push_back({ RS::LIGHT_SPOT, i });
			shadow_light_idx++;
		}
	}

	// Render unshadowed directional lights first,
	_render_active_light_chunks<p_pass_mode>(directional_active_lights, chunk_capacity, p_params, p_render_data, p_element_count, p_alpha_pass);

	// dispatch positional lights according to hardware tier,
	if (light_tier == LIGHT_TIER_LOW) {
		// minimise merged chunk AABBs,
		_cluster_positional_lights(positional_active_lights);
		// then render,
		_render_active_light_chunks<p_pass_mode>(positional_active_lights, chunk_capacity, p_params, p_render_data, p_element_count, p_alpha_pass);
	} else {
		_render_positional_lights_projective(p_params, p_render_data, p_element_count, p_alpha_pass, positional_active_lights);
	}

	// then clean them up,
	scene_state.has_active_light_bounds = false;
	_gl_set_light_chunk_state(0);

	// finally, process shadowed lights.
	// Shadows must be done sequentially and cannot be chunked
	for (int i = 0; i < shadow_light_idx; i++) {
		_render_light_shadows<PASS_MODE_SHADOW_PROJECTION>(p_params, p_render_data, p_element_count, p_alpha_pass, shadow_lights[i]);
	}

	glDisable(GL_LIGHTING);
}

template <RasterizerSceneGLES1::PassMode p_pass_mode>
void RasterizerSceneGLES1::_render_light_shadows(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass, const GlActiveLight &p_light) {
	constexpr int MAX_CHUNK_SHADOWS = 16;
	float shadow_opacity = 0.0f;
	int shadow_idx = 0;
	int num_splits = 1;

	if (p_light.type == RS::LIGHT_DIRECTIONAL) {
		shadow_opacity = scene_state.directional_lights[p_light.index].shadow_opacity;
		if (shadow_opacity > 0.0f) {
			// Match the direction vector to find the correct shadow data index dynamically
			for (uint32_t i = 0; i < MAX_DIRECTIONAL_LIGHTS; i++) {
				if (scene_state.directional_shadows[i].direction[0] == scene_state.directional_lights[p_light.index].direction[0] &&
						scene_state.directional_shadows[i].direction[1] == scene_state.directional_lights[p_light.index].direction[1] &&
						scene_state.directional_shadows[i].direction[2] == scene_state.directional_lights[p_light.index].direction[2]) {
					shadow_idx = i;
					break;
				}
			}

			if (GLES1_CONFIG->support_clip_planes && GLES1_CONFIG->max_clip_planes > 1) {
				// Determine active splits by checking offset uniqueness.
				if (scene_state.directional_shadows[shadow_idx].shadow_split_offsets[1] != scene_state.directional_shadows[shadow_idx].shadow_split_offsets[0]) {
					num_splits = 2;
					if (scene_state.directional_shadows[shadow_idx].shadow_split_offsets[3] != scene_state.directional_shadows[shadow_idx].shadow_split_offsets[1]) {
						num_splits = 4;
					}
				}
			}
		}
	} else {
		LightData *ld = (p_light.type == RS::LIGHT_OMNI) ? &scene_state.omni_lights[p_light.index] : &scene_state.spot_lights[p_light.index];
		shadow_opacity = ld->shadow_opacity;

		GLES1::LightInstance *li = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_light_sort[p_light.index].instance : scene_state.spot_light_sort[p_light.index].instance;
		if (shadow_opacity > 0.0f && li && li->shadow_id >= 0) {
			shadow_idx = li->shadow_id;
		}
		if (p_light.type == RS::LIGHT_OMNI) {
			GLES1::LightInstance *omni_li = nullptr;
			if (!_can_use_omni_6face_shadow(p_light, p_render_data, omni_li)) {
				return;
			}
			num_splits = 6;
		}
	}

	if (shadow_opacity <= 0.0f) {
		return;
	}

	// Capture and fill the shadows and light chunks
	scene_state.active_chunk_light_count = 1;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;
	scene_state.active_chunk_static_mask = 0;
	_gl_set_light_chunk_state(1); // Enable GL_LIGHT0 only
	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

	bool has_directional = false;
	bool bounds_init = false;
	AABB light_bounds;
	_gl_setup_active_light_and_bounds(p_light, 0, has_directional, bounds_init, light_bounds);
	scene_state.has_active_light_bounds = !has_directional && bounds_init;
	scene_state.active_light_bounds = light_bounds;

	// Begin the splits
	for (int split = 0; split < num_splits; split++) {
		GLuint shadow_texture = 0;
		float shadow_matrix[MAX_CHUNK_SHADOWS] = {};

		if (p_light.type == RS::LIGHT_DIRECTIONAL) {
			shadow_texture = GLES1::LightStorage::get_singleton()->directional_shadow_get_texture();
			memcpy(shadow_matrix, scene_state.directional_shadows[shadow_idx].shadow_matrices[split], sizeof(float) * MAX_CHUNK_SHADOWS);
		} else if (p_light.type == RS::LIGHT_OMNI) {
			GLES1::LightInstance *li = scene_state.omni_light_sort[p_light.index].instance;
			shadow_texture = GLES1::LightStorage::get_singleton()->light_instance_get_omni_shadow_texture(li->self, p_render_data->shadow_atlas, split);
			memcpy(shadow_matrix, scene_state.omni_shadows[p_light.index].shadow_matrices[split], sizeof(float) * MAX_CHUNK_SHADOWS);
		} else {
			GLES1::LightInstance *li = scene_state.spot_light_sort[p_light.index].instance;
			shadow_texture = GLES1::LightStorage::get_singleton()->light_instance_get_shadow_texture(li->self, p_render_data->shadow_atlas);
			memcpy(shadow_matrix, scene_state.positional_shadows[shadow_idx].shadow_matrix, sizeof(float) * MAX_CHUNK_SHADOWS);
		}

		if (shadow_texture == 0) {
			continue;
		}

		scene_state.current_shadow_texture = shadow_texture;
		memcpy(scene_state.current_shadow_matrix, shadow_matrix, sizeof(float) * MAX_CHUNK_SHADOWS);

		bool use_proj_tex = GLES1_CONFIG->max_texture_units > 2;

		// TU1: FBO silhouette
		GLProjectiveTextureScope tu1_scope(use_proj_tex, GL_TEXTURE1);
		if (use_proj_tex) {
			glBindTexture(GL_TEXTURE_2D, shadow_texture);

			if (GLES1_CONFIG->support_shadow) {
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
			}

			// Project the vertex positions via the texture matrix.
			GLES1::Router::load_matrix(shadow_matrix);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}

		// TU2: Z-Bound gradient
		GLProjectiveTextureScope tu2_scope(use_proj_tex, GL_TEXTURE2);
		if (use_proj_tex) {
			glBindTexture(GL_TEXTURE_2D, scene_state.z_bound_texture);

			constexpr float Z_TO_T_MAT[MAX_CHUNK_SHADOWS] = {
				1.0f, 0.0f, 0.0f, 0.0f,
				0.0f, 0.0f, 1.0f, 0.0f,
				0.0f, 1.0f, 0.0f, 0.0f,
				0.0f, 0.0f, 0.0f, 1.0f
			};
			GLES1::Router::load_matrix(Z_TO_T_MAT);
			GLES1::Router::mult_matrix(shadow_matrix);

			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

			glMatrixMode(GL_MODELVIEW); // Return to standard
			glActiveTexture(GL_TEXTURE0);
			glClientActiveTexture(GL_TEXTURE0);
		}

		int max_clip_planes = GLES1_CONFIG->max_clip_planes;
		bool use_clip_planes = p_light.type == RS::LIGHT_DIRECTIONAL && GLES1_CONFIG->support_clip_planes && max_clip_planes > 1;

		GLfloat plane_near[4] = { 0.0f, 0.0f, -1.0f, 0.0f };
		GLfloat plane_far[4] = { 0.0f, 0.0f, 1.0f, 0.0f };

		if (use_clip_planes) {
			const float split_near = split == 0 ? p_render_data->z_near : scene_state.directional_shadows[shadow_idx].shadow_split_offsets[split - 1];
			const float split_far = scene_state.directional_shadows[shadow_idx].shadow_split_offsets[split];

			plane_near[3] = -split_near;
			plane_far[3] = split_far;

			scene_state.has_active_split_z_slab = true;
			scene_state.active_split_z_has_far = true;
			scene_state.active_split_z_near = split_near;
			scene_state.active_split_z_far = split_far;
			scene_state.active_split_view_matrix = p_render_data->inv_cam_transform;
		} else {
			scene_state.has_active_split_z_slab = false;
		}

		GLClipPlaneScope clip_scope(false, plane_near, plane_far);
		if (use_clip_planes) {
			// Split [split_near, split_far] corresponds to eye_z in [-split_far, -split_near]:
			//   Near clip plane: -eye_z - split_near >= 0  -> (0, 0, -1, -split_near)
			//   Far clip plane:   eye_z + split_far  >= 0  -> (0, 0,  1,  split_far)
			GLMatrixScope mod_scope(GL_MODELVIEW, true);
			glLoadIdentity();
			clip_scope.enable(plane_near, plane_far);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_light_shadows: glClipPlanef bound splits");
		}

		glMatrixMode(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

		GLfloat omni_planes[4][4] = {};
		const bool use_omni_clip = (p_light.type == RS::LIGHT_OMNI && GLES1_CONFIG->support_clip_planes && GLES1_CONFIG->max_clip_planes >= 4);
		if (use_omni_clip) {
			GLES1::LightInstance *li = scene_state.omni_light_sort[p_light.index].instance;
			_compute_omni_face_clip_planes(li->shadow_transform[split].transform, omni_planes);
			scene_state.has_active_omni_face_planes = true;
			memcpy(scene_state.active_omni_face_planes, omni_planes, sizeof(omni_planes));
		} else {
			scene_state.has_active_omni_face_planes = false;
		}
		GLOmniClipPlaneScope omni_clip_scope(use_omni_clip, omni_planes);

		_render_list_template<p_pass_mode>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);

		scene_state.has_active_split_z_slab = false;
		scene_state.has_active_omni_face_planes = false;

		if (use_proj_tex) {
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_light_shadows: projective texturing execution");
		}
	}

	// Render unshadowed directional light beyond the final shadow split far distance
	// so geometry past shadow max_distance remains lit instead of dropping to ambient.
	if (p_light.type == RS::LIGHT_DIRECTIONAL && GLES1_CONFIG->support_clip_planes && GLES1_CONFIG->max_clip_planes > 1) {
		const float last_split_far = scene_state.directional_shadows[shadow_idx].shadow_split_offsets[num_splits - 1];
		const GLfloat far_plane_near[4] = { 0.0f, 0.0f, -1.0f, -last_split_far };

		{
			GLMatrixScope mod_scope(GL_MODELVIEW, true);
			glLoadIdentity();
			glEnable(GL_CLIP_PLANE0);
			GLES1::Router::clip_plane(GL_CLIP_PLANE0, far_plane_near);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_light_shadows: glClipPlanef far unshadowed pass");
		}

		glMatrixMode(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

		scene_state.has_active_split_z_slab = true;
		scene_state.active_split_z_has_far = false;
		scene_state.active_split_z_near = last_split_far;
		scene_state.active_split_view_matrix = p_render_data->inv_cam_transform;

		if (p_alpha_pass) {
			_render_list_template<PASS_MODE_COLOR_TRANSPARENT>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);
		} else {
			_render_list_template<PASS_MODE_COLOR>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);
		}

		scene_state.has_active_split_z_slab = false;

		glDisable(GL_CLIP_PLANE0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_light_shadows: glDisable GL_CLIP_PLANE0 far unshadowed pass");
	}

	// Clean up
	scene_state.has_active_light_bounds = false;
	scene_state.has_active_omni_face_planes = false;
	scene_state.has_active_split_z_slab = false;
	scene_state.active_chunk_light_count = 0;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;
	glMatrixMode(GL_MODELVIEW);

	_gl_set_light_chunk_state(0);
}

#endif // GLES1_ENABLED

#endif // RASTERIZER_SCENE_TEMPLATES_GLES1_INL
