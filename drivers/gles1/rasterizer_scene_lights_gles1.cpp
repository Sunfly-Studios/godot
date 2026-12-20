/**************************************************************************/
/*  rasterizer_scene_lights_gles1.cpp                                     */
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

#include "rasterizer_scene_gles1.h"

#include "storage/config.h"
#include "storage/light_storage.h"
#include "storage/texture_storage.h"
#include "storage/utilities.h"
#include "rasterizer_scene_templates_gles1.inl"

#ifdef GLES1_ENABLED

/* GLES1 3D LIGHT API */

RasterizerSceneGLES1::PositionalLightTier RasterizerSceneGLES1::_get_positional_light_tier() const {
	if (
		GLES1_CONFIG->max_texture_units >= 4 &&
		GLES1_CONFIG->support_texture_env_combine &&
		GLES1_CONFIG->support_texture_env_dot3 &&
		GLES1_CONFIG->support_cubemap
	) {
		return LIGHT_TIER_HIGH;
	}

	if (
		GLES1_CONFIG->max_texture_units >= 3 &&
		GLES1_CONFIG->support_texture_env_combine
	) {
		return LIGHT_TIER_MID;
	}

	return LIGHT_TIER_LOW;
}

void RasterizerSceneGLES1::_init_projective_light_luts() {
	if (_get_positional_light_tier() == LIGHT_TIER_LOW) {
		return;
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	if (!utils) {
		return;
	}

	GLint prev_active_tex = GL_TEXTURE0;
	GLint prev_tex_2d = 0;
	GLint prev_tex_cube = 0;
	if (GLES1_CONFIG->support_state_queries) {
		if (GLES1_CONFIG->max_texture_units > 1) {
			glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
		}
		if (GLES1_CONFIG->max_texture_units > 1) {
			glActiveTexture(GL_TEXTURE0);
		}
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex_2d);
		if (GLES1_CONFIG->support_cubemap) {
			glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP_OES, &prev_tex_cube);
		}
	} else if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}

	// 2D Radial / Spot Falloff LUT (64x64 RGBA8) with zeroed border texels.
	{
		constexpr int LUT_XY_SIZE = 64;
		const int size = (GLES1_CONFIG->max_texture_size > 0) ? MIN(LUT_XY_SIZE, (int)GLES1_CONFIG->max_texture_size) : LUT_XY_SIZE;
		const uint64_t tex_bytes = static_cast<uint64_t>(size) * static_cast<uint64_t>(size) * 4ULL;

		if (size > 0 && utils->vram_gov_can_allocate(VRAM_DOMAIN_SCENE_PERSISTENT, tex_bytes)) {
			Vector<uint8_t> pixels;
			pixels.resize(size * size * 4);
			uint8_t *ptr = pixels.ptrw();

			const float inv_size = 1.0f / static_cast<float>(size);
			for (int y = 0; y < size; y++) {
				const float ny = ((static_cast<float>(y) + 0.5f) * inv_size) * 2.0f - 1.0f;
				const bool is_border_y = (y == 0 || y == size - 1);
				for (int x = 0; x < size; x++) {
					const float nx = ((static_cast<float>(x) + 0.5f) * inv_size) * 2.0f - 1.0f;
					const bool is_border_x = (x == 0 || x == size - 1);

					uint8_t val = 0;
					if (!is_border_x && !is_border_y) {
						const float r_sq = (nx * nx) + (ny * ny);
						if (r_sq < 1.0f) {
							const float atten = 1.0f - r_sq;
							const float smooth = atten * atten;
							val = static_cast<uint8_t>(CLAMP(smooth * 255.0f + 0.5f, 0.0f, 255.0f));
						}
					}

					const int idx = (y * size + x) * 4;
					ptr[idx + 0] = val;
					ptr[idx + 1] = val;
					ptr[idx + 2] = val;
					ptr[idx + 3] = 255;
				}
			}

			GLuint tex_id = 0;
			glGenTextures(1, &tex_id);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: glGenTextures lut_radial_xy");
			if (tex_id != 0) {
				glBindTexture(GL_TEXTURE_2D, tex_id);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
				const GLenum err = glGetError();
				if (unlikely(err == GL_OUT_OF_MEMORY)) {
					utils->vram_gov_report_oom(tex_bytes, tex_bytes);
					glBindTexture(GL_TEXTURE_2D, 0);
					glDeleteTextures(1, &tex_id);
				} else if (unlikely(err != GL_NO_ERROR)) {
					ERR_PRINT(vformat("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: glTexImage2D lut_radial_xy error 0x%x", static_cast<uint32_t>(err)));
					glBindTexture(GL_TEXTURE_2D, 0);
					glDeleteTextures(1, &tex_id);
				} else {
					scene_state.projective_light.lut_radial_xy = tex_id;
					utils->texture_allocated_data(tex_id, static_cast<uint32_t>(tex_bytes), "Projective light radial XY LUT", VRAM_DOMAIN_SCENE_PERSISTENT);
				}
			}
		}
	}

	// 1D Z-Distance Ramp LUT (1x256 RGBA8) with zeroed endpoints.
	{
		constexpr int LUT_Z_HEIGHT = 256;
		const int height = (GLES1_CONFIG->max_texture_size > 0) ? MIN(LUT_Z_HEIGHT, (int)GLES1_CONFIG->max_texture_size) : LUT_Z_HEIGHT;
		const uint64_t tex_bytes = static_cast<uint64_t>(height) * 4ULL;

		if (height > 0 && utils->vram_gov_can_allocate(VRAM_DOMAIN_SCENE_PERSISTENT, tex_bytes)) {
			Vector<uint8_t> pixels;
			pixels.resize(height * 4);
			uint8_t *ptr = pixels.ptrw();

			const float inv_h = 1.0f / static_cast<float>(height);
			for (int i = 0; i < height; i++) {
				uint8_t val = 0;
				if (i > 0 && i < height - 1) {
					const float t = (static_cast<float>(i) + 0.5f) * inv_h;
					const float nz = t * 2.0f - 1.0f;
					const float atten = MAX(0.0f, 1.0f - (nz * nz));
					val = static_cast<uint8_t>(CLAMP(atten * 255.0f + 0.5f, 0.0f, 255.0f));
				}
				ptr[i * 4 + 0] = val;
				ptr[i * 4 + 1] = val;
				ptr[i * 4 + 2] = val;
				ptr[i * 4 + 3] = 255;
			}

			GLuint tex_id = 0;
			glGenTextures(1, &tex_id);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: glGenTextures lut_z_ramp");
			if (tex_id != 0) {
				glBindTexture(GL_TEXTURE_2D, tex_id);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
				const GLenum err = glGetError();
				if (unlikely(err == GL_OUT_OF_MEMORY)) {
					utils->vram_gov_report_oom(tex_bytes, tex_bytes);
					glBindTexture(GL_TEXTURE_2D, 0);
					glDeleteTextures(1, &tex_id);
				} else if (unlikely(err != GL_NO_ERROR)) {
					ERR_PRINT(vformat("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: glTexImage2D lut_z_ramp error 0x%x", static_cast<uint32_t>(err)));
					glBindTexture(GL_TEXTURE_2D, 0);
					glDeleteTextures(1, &tex_id);
				} else {
					scene_state.projective_light.lut_z_ramp = tex_id;
					utils->texture_allocated_data(tex_id, static_cast<uint32_t>(tex_bytes), "Projective light Z-ramp LUT", VRAM_DOMAIN_SCENE_PERSISTENT);
				}
			}
		}
	}

	// Normalization Cubemap (32x32x6 RGBA8) for High Tier per-pixel DOT3 lighting.
	if (GLES1_CONFIG->support_cubemap && GLES1_CONFIG->support_texture_env_dot3) {
		constexpr int CUBE_SIZE = 32;
		const int size = (GLES1_CONFIG->max_texture_size > 0) ? MIN(CUBE_SIZE, (int)GLES1_CONFIG->max_texture_size) : CUBE_SIZE;
		const uint64_t tex_bytes = static_cast<uint64_t>(size) * static_cast<uint64_t>(size) * 4ULL * 6ULL;

		if (size > 0 && utils->vram_gov_can_allocate(VRAM_DOMAIN_SCENE_PERSISTENT, tex_bytes)) {
			GLuint cube_id = 0;
			glGenTextures(1, &cube_id);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: glGenTextures lut_norm_cubemap");

			if (cube_id != 0) {
				glBindTexture(GL_TEXTURE_CUBE_MAP, cube_id);
				GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

				Vector<uint8_t> face_pixels;
				face_pixels.resize(size * size * 4);
				uint8_t *ptr = face_pixels.ptrw();

				const float inv_size = 1.0f / static_cast<float>(size);
				bool upload_ok = true;

				for (int face = 0; face < 6 && upload_ok; face++) {
					for (int y = 0; y < size; y++) {
						const float t = ((static_cast<float>(y) + 0.5f) * inv_size) * 2.0f - 1.0f;
						for (int x = 0; x < size; x++) {
							const float s = ((static_cast<float>(x) + 0.5f) * inv_size) * 2.0f - 1.0f;
							Vector3 dir;
							switch (face) {
								case 0: // +X
									dir = Vector3(1.0f, -t, -s);
									break;
								case 1: // -X
									dir = Vector3(-1.0f, -t, s);
									break;
								case 2: // +Y
									dir = Vector3(s, 1.0f, t);
									break;
								case 3: // -Y
									dir = Vector3(s, -1.0f, -t);
									break;
								case 4: // +Z
									dir = Vector3(s, -t, 1.0f);
									break;
								case 5: // -Z
								default:
									dir = Vector3(-s, -t, -1.0f);
									break;
							}
							dir.normalize();

							const int idx = (y * size + x) * 4;
							ptr[idx + 0] = static_cast<uint8_t>(CLAMP((dir.x * 0.5f + 0.5f) * 255.0f + 0.5f, 0.0f, 255.0f));
							ptr[idx + 1] = static_cast<uint8_t>(CLAMP((dir.y * 0.5f + 0.5f) * 255.0f + 0.5f, 0.0f, 255.0f));
							ptr[idx + 2] = static_cast<uint8_t>(CLAMP((dir.z * 0.5f + 0.5f) * 255.0f + 0.5f, 0.0f, 255.0f));
							ptr[idx + 3] = 255;
						}
					}

					glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
					const GLenum err = glGetError();
					if (unlikely(err == GL_OUT_OF_MEMORY)) {
						utils->vram_gov_report_oom(tex_bytes, tex_bytes);
						upload_ok = false;
					} else if (unlikely(err != GL_NO_ERROR)) {
						ERR_PRINT(vformat("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: glTexImage2D lut_norm_cubemap face %d error 0x%x", face, static_cast<uint32_t>(err)));
						upload_ok = false;
					}
				}

				if (upload_ok) {
					scene_state.projective_light.lut_norm_cubemap = cube_id;
					utils->texture_allocated_data(cube_id, static_cast<uint32_t>(tex_bytes), "Projective light normalization cubemap", VRAM_DOMAIN_SCENE_PERSISTENT);
				} else {
					glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
					glDeleteTextures(1, &cube_id);
				}
			}
		}
	}

	// Restore texture bindings.
	glBindTexture(GL_TEXTURE_2D, prev_tex_2d);
	if (GLES1_CONFIG->support_cubemap) {
		glBindTexture(GL_TEXTURE_CUBE_MAP, prev_tex_cube);
	}
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(prev_active_tex);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_init_projective_light_luts: restore bindings");
}

void RasterizerSceneGLES1::_free_projective_light_luts() {
	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	if (scene_state.projective_light.lut_radial_xy != 0) {
		if (utils->has_texture_data(scene_state.projective_light.lut_radial_xy)) {
			utils->texture_free_data(scene_state.projective_light.lut_radial_xy);
		} else {
			glDeleteTextures(1, &scene_state.projective_light.lut_radial_xy);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_free_projective_light_luts: glDeleteTextures lut_radial_xy");
		}
		scene_state.projective_light.lut_radial_xy = 0;
	}

	if (scene_state.projective_light.lut_z_ramp != 0) {
		if (utils->has_texture_data(scene_state.projective_light.lut_z_ramp)) {
			utils->texture_free_data(scene_state.projective_light.lut_z_ramp);
		} else {
			glDeleteTextures(1, &scene_state.projective_light.lut_z_ramp);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_free_projective_light_luts: glDeleteTextures lut_z_ramp");
		}
		scene_state.projective_light.lut_z_ramp = 0;
	}

	if (scene_state.projective_light.lut_norm_cubemap != 0) {
		if (utils->has_texture_data(scene_state.projective_light.lut_norm_cubemap)) {
			utils->texture_free_data(scene_state.projective_light.lut_norm_cubemap);
		} else {
			glDeleteTextures(1, &scene_state.projective_light.lut_norm_cubemap);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_free_projective_light_luts: glDeleteTextures lut_norm_cubemap");
		}
		scene_state.projective_light.lut_norm_cubemap = 0;
	}
}

void RasterizerSceneGLES1::_setup_base_lighting_pass(const RenderDataGLES1 *p_render_data) {
	scene_state.is_additive_pass = false;
	_gl_setup_light(false);
	_gl_setup_ambient_model(scene_state.ground_bottom_color);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_setup_base_lighting_pass: glLightModelfv");

	// Ensure the camera view matrix is loaded on GL_MODELVIEW before specifying
	// world-space light directions so GL transforms them into eye space.
	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

	// Fold the first chunk of unshadowed directional lights directly into the base pass
	// to avoid a full additive replay when directional lighting fits in available slots.
	scene_state.base_pass_directional_light_mask = 0;
	scene_state.active_chunk_light_count = 0;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;

	const int chunk_capacity = _get_light_chunk_capacity();
	int folded_count = 0;
	for (uint32_t i = 0; i < scene_state.ubo.directional_light_count && i < SceneState::MAX_CHUNK_LIGHTS && folded_count < chunk_capacity; i++) {
		if (scene_state.directional_lights[i].shadow_opacity <= 0.0f) {
			_gl_setup_directional_light(scene_state.directional_lights[i], folded_count);
			scene_state.base_pass_directional_light_mask |= (1U << i);
			folded_count++;
		}
	}

	// Enable folded directional light slots and disable all remaining standard slots (0 to max_lights - 2) for the base pass.
	_gl_set_light_chunk_state(folded_count);
	_gl_setup_sky_fill_light(scene_state.sky_top_color, scene_state.ground_bottom_color);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_setup_base_lighting_pass: setup folded base lights and sky fill");
}

void RasterizerSceneGLES1::_compute_projective_light_energy_scale(const float p_color[3], float r_scaled_color[4], float &r_rgb_scale) const {
	// Preserve hue for high-energy colored lights (e.g., energy = 4.0) by dividing out the peak channel
	// and offloading the boost to GL_RGB_SCALE (2.0 or 4.0) when GL_COMBINE is supported.
	const float r = MAX(0.0f, p_color[0]);
	const float g = MAX(0.0f, p_color[1]);
	const float b = MAX(0.0f, p_color[2]);
	const float peak = MAX(r, MAX(g, b));

	r_rgb_scale = 1.0f;
	if (peak <= 1.0f) {
		r_scaled_color[0] = r;
		r_scaled_color[1] = g;
		r_scaled_color[2] = b;
		r_scaled_color[3] = 1.0f;
		return;
	}

	float divisor = peak;
	if (GLES1_CONFIG->support_texture_env_combine) {
		if (peak <= 2.0f) {
			r_rgb_scale = 2.0f;
			divisor = 2.0f;
		} else {
			r_rgb_scale = 4.0f;
			divisor = MAX(4.0f, peak);
		}
	}

	const float inv_div = 1.0f / divisor;
	r_scaled_color[0] = CLAMP(r * inv_div, 0.0f, 1.0f);
	r_scaled_color[1] = CLAMP(g * inv_div, 0.0f, 1.0f);
	r_scaled_color[2] = CLAMP(b * inv_div, 0.0f, 1.0f);
	r_scaled_color[3] = 1.0f;
}

void RasterizerSceneGLES1::_gl_bind_light_projective_material(GLES1::SceneMaterialData *p_material_data, const Transform3D &p_world_transform, bool p_transparent) {
	// Dedicated minimal material binder for PASS_MODE_LIGHT_PROJECTIVE.
	// Touches only TU0 (albedo), culling, depth test, alpha scissor, additive black fog, and diffuse/specular material terms.
	// Never mutates TU1..TU3 projective light textures or combiner states.
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}

	RS::CullMode resolved_cull = RS::CULL_MODE_BACK;
	if (p_material_data && p_material_data->shader_data) {
		resolved_cull = p_material_data->shader_data->cull_mode;
	}
	if (_render_item_state.curr_batch && _render_item_state.curr_batch->first_item_ref < (uint32_t)bdata.item_refs.size()) {
		const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(bdata.item_refs[_render_item_state.curr_batch->first_item_ref].surface);
		if (first_surf) {
			resolved_cull = _batch_resolve_pass_surface_state(first_surf).cull_mode;
		}
	}

	scene_state.set_gl_cull_mode(resolved_cull);
	if (p_material_data && p_material_data->shader_data) {
		scene_state.enable_gl_depth_test(p_material_data->shader_data->depth_test == GLES1::SceneShaderData::DEPTH_TEST_ENABLED);
	} else {
		scene_state.enable_gl_depth_test(true);
	}
	// Additive light passes never write depth.
	scene_state.enable_gl_depth_draw(false);

	// Bind TU0 albedo texture via SceneMaterialData without mutating TU1..TU3.
	if (p_material_data) {
		p_material_data->bind_albedo_only();
	} else {
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
	}

	_gl_setup_alpha_scissor(p_material_data);

	float alpha_fade = scene_state.immediate_distance_fade_alpha;
	if (_render_item_state.curr_batch && _render_item_state.curr_batch->first_item_ref < (uint32_t)bdata.item_refs.size()) {
		const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(bdata.item_refs[_render_item_state.curr_batch->first_item_ref].surface);
		if (first_surf) {
			alpha_fade = first_surf->distance_fade_alpha;
		}
	}

	constexpr GLfloat mat_zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const bool has_approx = p_material_data && (p_material_data->approx_type != GLES1::SceneMaterialData::APPROX_NONE) && p_material_data->approx_data;

	glDisable(GL_COLOR_MATERIAL);

	if (!has_approx) {
		const GLfloat default_albedo[4] = { 0.6f, 0.6f, 0.6f, CLAMP(alpha_fade, 0.0f, 1.0f) };
		GLES1::Router::color4(default_albedo[0], default_albedo[1], default_albedo[2], default_albedo[3]);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_DIFFUSE, default_albedo);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_SPECULAR, mat_zero);
		GLES1::Router::material(GL_FRONT_AND_BACK, GL_SHININESS, 0.0f);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, mat_zero);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_EMISSION, mat_zero);
	} else {
		const GLES1::StandardMaterialState *state = static_cast<const GLES1::StandardMaterialState *>(p_material_data->approx_data);
		const GLfloat faded_albedo[4] = { state->albedo[0], state->albedo[1], state->albedo[2], CLAMP(state->albedo[3] * alpha_fade, 0.0f, 1.0f) };
		GLES1::Router::color4(faded_albedo[0], faded_albedo[1], faded_albedo[2], faded_albedo[3]);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_DIFFUSE, faded_albedo);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_SPECULAR, state->specular);
		GLES1::Router::material(GL_FRONT_AND_BACK, GL_SHININESS, state->shininess);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, mat_zero);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_EMISSION, mat_zero);
	}

	_gl_setup_fog(p_material_data);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_bind_light_projective_material: bind material");
}

void RasterizerSceneGLES1::_gl_push_light_projective_matrices(const Transform3D &p_world_xform) {
	if (bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE || !scene_state.projective_light.active) {
		return;
	}
	if (GLES1_CONFIG->max_texture_units <= 1) {
		return;
	}

	const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
	const float *world_mat = _gl_mult_transform(p_world_xform);

	for (uint32_t tu = 1; tu <= max_proj_tu && tu <= 3U; tu++) {
		glActiveTexture(GL_TEXTURE0 + tu);
		glMatrixMode(GL_TEXTURE);
		glPushMatrix();
		GLES1::Router::mult_matrix(world_mat);
	}

	glActiveTexture(GL_TEXTURE0);
	glMatrixMode(GL_MODELVIEW);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_push_light_projective_matrices: push texture matrices");
}

void RasterizerSceneGLES1::_gl_pop_light_projective_matrices() {
	if (bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE || !scene_state.projective_light.active) {
		return;
	}
	if (GLES1_CONFIG->max_texture_units <= 1) {
		return;
	}

	const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
	for (uint32_t tu = 1; tu <= max_proj_tu && tu <= 3U; tu++) {
		glActiveTexture(GL_TEXTURE0 + tu);
		glMatrixMode(GL_TEXTURE);
		glPopMatrix();
	}

	glActiveTexture(GL_TEXTURE0);
	glMatrixMode(GL_MODELVIEW);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_pop_light_projective_matrices: pop texture matrices");
}

void RasterizerSceneGLES1::_gl_rsii_setup_light_projective_texcoords(const GeometryInstanceSurface *p_surface, uint64_t p_input_mask, bool p_use_deformed_instance, uint32_t p_vertex_offset) {
	if (GLES1_CONFIG->max_texture_units <= 1 || !scene_state.projective_light.active) {
		return;
	}

	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();
	GLuint dummy_vao = 0;
	GLES1::Mesh::Surface::Version *ver = nullptr;
	GLuint proj_vbo = 0;
	const uint8_t *proj_ptr = nullptr;

	if (p_use_deformed_instance) {
		GLES1::MeshInstance *mi = mesh_storage->get_mesh_instance(p_surface->owner->mesh_instance);
		if (mi && p_surface->surface_index < mi->surfaces.size()) {
			const GLES1::MeshInstance::Surface &mis = mi->surfaces[p_surface->surface_index];
			if (mis.vertex_buffer != 0 || !mis.vertex_buffer_fallback.is_empty()) {
				ver = mesh_storage->mesh_instance_surface_get_vertex_arrays_and_format(p_surface->owner->mesh_instance, p_surface->surface_index, p_input_mask, dummy_vao);
				proj_vbo = GLES1_CONFIG->support_vbo ? mis.vertex_buffer : 0;
				proj_ptr = (proj_vbo == 0) ? mis.vertex_buffer_fallback.ptr() : nullptr;
			}
		}
	}

	if (!ver) {
		ver = mesh_storage->mesh_surface_get_vertex_arrays_and_format(p_surface->surface, p_input_mask, dummy_vao);
		proj_vbo = GLES1_CONFIG->support_vbo ? mesh_storage->mesh_surface_get_vertex_buffer(p_surface->surface) : 0;
		proj_ptr = (proj_vbo == 0) ? mesh_storage->mesh_surface_get_vertex_array(p_surface->surface) : nullptr;
	}

	if (!ver || (proj_vbo == 0 && proj_ptr == nullptr)) {
		return;
	}

	if (proj_vbo != 0) {
		glBindBuffer(GL_ARRAY_BUFFER, proj_vbo);
	} else if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	const GLES1::Mesh::Surface::Attrib &v_attrib = ver->attribs[RS::ARRAY_VERTEX];
	const size_t byte_offset = (
		static_cast<size_t>(v_attrib.offset) +
		(static_cast<size_t>(p_vertex_offset) * static_cast<size_t>(v_attrib.stride))
	);
	const void *v_ofs_ptr = (proj_vbo != 0)
		? reinterpret_cast<const void *>(static_cast<uintptr_t>(byte_offset))
		: reinterpret_cast<const void *>(proj_ptr + byte_offset);

	const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
	for (uint32_t tu = 1; tu < static_cast<uint32_t>(GLES1_CONFIG->max_texture_units) && tu <= 3U; tu++) {
		glClientActiveTexture(GL_TEXTURE0 + tu);
		if (tu <= max_proj_tu) {
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glTexCoordPointer(v_attrib.size, v_attrib.type, v_attrib.stride, v_ofs_ptr);
		} else {
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
	}

	glClientActiveTexture(GL_TEXTURE0);

	if (proj_vbo != 0) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_rsii_setup_light_projective_texcoords: bind projective texcoords");
}

void RasterizerSceneGLES1::_build_projective_light_matrices(const GlActiveLight &p_light, const RenderDataGLES1 *p_render_data, bool &r_has_shadow, GLuint &r_shadow_tex, float r_xy_mat[16], float r_z_mat[16], float r_shadow_mat[16]) const {
	r_has_shadow = false;
	r_shadow_tex = 0;

	const LightData &ld = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_lights[p_light.index] : scene_state.spot_lights[p_light.index];
	const float radius = (ld.inv_radius > 0.0f) ? (1.0f / ld.inv_radius) : 1.0f;
	const float inv_2r = 0.5f / radius;

	if (p_light.type == RS::LIGHT_OMNI) {
		// Map world XZ into [0, 1] for the 2D radial LUT on TU1,
		// and world Y into [0, 1] for the 1D Z-ramp on TU2.
		const float px = ld.position[0];
		const float py = ld.position[1];
		const float pz = ld.position[2];

		const float xy[16] = {
			inv_2r, 0.0f, 0.0f, 0.0f,
			0.0f, 0.0f, 0.0f, 0.0f,
			0.0f, inv_2r, 0.0f, 0.0f,
			0.5f - px * inv_2r, 0.5f - pz * inv_2r, 0.0f, 1.0f
		};
		memcpy(r_xy_mat, xy, sizeof(float) * 16);

		const float z[16] = {
			0.0f, 0.0f, 0.0f, 0.0f,
			0.0f, inv_2r, 0.0f, 0.0f,
			0.0f, 0.0f, 0.0f, 0.0f,
			0.5f, 0.5f - py * inv_2r, 0.0f, 1.0f
		};
		memcpy(r_z_mat, z, sizeof(float) * 16);
		return;
	}

	// Spot light: project into light frustum space.
	GLES1::LightInstance *li = scene_state.spot_light_sort[p_light.index].instance;
	const Transform3D inv_light = li ? li->transform.affine_inverse() : Transform3D();

	if (ld.shadow_opacity > 0.0f && li && li->shadow_id >= 0 && GLES1_CONFIG->support_shadow) {
		const GLuint shadow_tex = GLES1::LightStorage::get_singleton()->light_instance_get_shadow_texture(li->self, p_render_data->shadow_atlas);
		if (shadow_tex != 0) {
			r_has_shadow = true;
			r_shadow_tex = shadow_tex;
			memcpy(r_shadow_mat, scene_state.positional_shadows[li->shadow_id].shadow_matrix, sizeof(float) * 16);
			memcpy(r_xy_mat, r_shadow_mat, sizeof(float) * 16);
		}
	}

	if (!r_has_shadow) {
		// Build a perspective spot projection matrix matching the spot cone angle and range.
		const float clamped_cos = CLAMP(ld.cos_spot_angle, 0.01f, 0.9999f);
		const float fov_deg = CLAMP(Math::rad_to_deg(Math::acos(clamped_cos)) * 2.0f, 1.0f, 178.0f);
		Projection spot_proj;
		spot_proj.set_perspective(fov_deg, 1.0f, MAX(0.01f, radius * 0.005f), radius);

		Projection bias;
		bias.set_light_bias();

		Projection correction;
		correction.set_depth_correction(false, true, false);

		const Projection proj_mtx = bias * correction * spot_proj * inv_light;
		GLES1::MaterialStorage::store_camera(proj_mtx, r_xy_mat);
	}

	// Map light-space -Z in [0, radius] into [0.5, 1.0] of the symmetric Z-ramp LUT (so z <= 0 evaluates to 0).
	const float z_scale = -0.5f * ld.inv_radius;
	const float z_m[16] = {
		0.0f, static_cast<float>(inv_light.basis.rows[2][0]) * z_scale, 0.0f, 0.0f,
		0.0f, static_cast<float>(inv_light.basis.rows[2][1]) * z_scale, 0.0f, 0.0f,
		0.0f, static_cast<float>(inv_light.basis.rows[2][2]) * z_scale, 0.0f, 0.0f,
		0.5f, 0.5f + static_cast<float>(inv_light.origin.z) * z_scale, 0.0f, 1.0f
	};
	memcpy(r_z_mat, z_m, sizeof(float) * 16);
}

bool RasterizerSceneGLES1::_can_use_omni_6face_shadow(const GlActiveLight &p_light, const RenderDataGLES1 *p_render_data, GLES1::LightInstance *&r_omni_li) const {
	r_omni_li = nullptr;
	if (
		p_light.type != RS::LIGHT_OMNI ||
		!GLES1_CONFIG->support_shadow ||
		!GLES1_CONFIG->support_clip_planes ||
		GLES1_CONFIG->max_clip_planes < 4 ||
		p_light.index >= static_cast<uint32_t>(GLES1_CONFIG->max_renderable_lights) ||
		scene_state.omni_lights[p_light.index].shadow_opacity <= 0.0f
	) {
		return false;
	}

	GLES1::LightInstance *li = scene_state.omni_light_sort[p_light.index].instance;
	if (!li || li->shadow_id < 0) {
		return false;
	}
	if (GLES1::LightStorage::get_singleton()->light_instance_get_omni_shadow_texture(li->self, p_render_data->shadow_atlas, 0) == 0) {
		return false;
	}

	r_omni_li = li;
	return true;
}

void RasterizerSceneGLES1::_compute_omni_face_clip_planes(const Transform3D &p_face_transform, GLfloat r_planes[4][4]) const {
	// 4 diagonal pyramid boundary planes in face-camera local space
	// (right-handed, -Z forward, 90-degree FOV).
	static const Vector3 LOCAL_NORMALS[4] = {
		Vector3(1.0f, 0.0f, -1.0f),
		Vector3(-1.0f, 0.0f, -1.0f),
		Vector3(0.0f, 1.0f, -1.0f),
		Vector3(0.0f, -1.0f, -1.0f),
	};

	const Vector3 origin = p_face_transform.origin;
	for (int i = 0; i < 4; i++) {
		Vector3 world_n = p_face_transform.basis.xform(LOCAL_NORMALS[i]);
		const float len_sq = world_n.length_squared();
		if (len_sq > 1e-8f) {
			world_n *= (1.0f / Math::sqrt(len_sq));
		}
		r_planes[i][0] = static_cast<GLfloat>(world_n.x);
		r_planes[i][1] = static_cast<GLfloat>(world_n.y);
		r_planes[i][2] = static_cast<GLfloat>(world_n.z);
		r_planes[i][3] = static_cast<GLfloat>(-world_n.dot(origin));
	}
}

void RasterizerSceneGLES1::_render_omni_6face_projective_passes(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass, uint32_t p_light_index, const GLES1::LightInstance *p_omni_li, GLenum p_shadow_tu) {
	GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();

	for (int face = 0; face < 6; face++) {
		const GLuint face_tex = light_storage->light_instance_get_omni_shadow_texture(p_omni_li->self, p_render_data->shadow_atlas, face);
		if (face_tex == 0) {
			continue;
		}

		GLProjectiveTextureScope face_shadow_scope(true, p_shadow_tu);
		glBindTexture(GL_TEXTURE_2D, face_tex);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
		GLES1::Router::load_matrix(scene_state.omni_shadows[p_light_index].shadow_matrices[face]);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

		glMatrixMode(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);

		GLfloat face_planes[4][4] = {};
		_compute_omni_face_clip_planes(p_omni_li->shadow_transform[face].transform, face_planes);
		GLOmniClipPlaneScope clip_scope(true, face_planes);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_omni_6face_projective_passes: setup omni face pass");

		_render_list_template<PASS_MODE_LIGHT_PROJECTIVE>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);
	}
}

void RasterizerSceneGLES1::_render_positional_light_mid_tier(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass, const GlActiveLight &p_light) {
	const LightData &ld = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_lights[p_light.index] : scene_state.spot_lights[p_light.index];
	const AABB light_bounds = _compute_positional_light_aabb(ld);

	// Populate single-light chunk bounds so all 5 batcher lanes cull non-intersecting AABBs.
	scene_state.active_chunk_light_count = 1;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 1U;
	scene_state.active_chunk_light_bounds[0] = light_bounds;
	{
		const bool is_spot = (p_light.type == RS::LIGHT_SPOT);
		const Vector3 light_pos(ld.position[0], ld.position[1], ld.position[2]);
		const Vector3 forward_dir(-ld.direction[0], -ld.direction[1], -ld.direction[2]);
		const float sin_angle = is_spot ? Math::sqrt(MAX(0.0f, 1.0f - (ld.cos_spot_angle * ld.cos_spot_angle))) : 0.0f;
		scene_state.active_chunk_light_cull[0] = BatchType::_make_positional_light_cull_data(light_pos, forward_dir, ld.inv_radius, ld.cos_spot_angle, sin_angle, is_spot);
	}
	scene_state.has_active_light_bounds = true;
	scene_state.active_light_bounds = light_bounds;

	// Hue-preserving energy scaling for high-energy colored lights.
	float scaled_color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	float rgb_scale = 1.0f;
	_compute_projective_light_energy_scale(ld.color, scaled_color, rgb_scale);

	// Configure GL_LIGHT0 as a zero-attenuation directional light so large low-tessellation quads
	// retain full incidence while curved meshes (cones, toruses) preserve 3D N.L shading.
	_gl_set_light_chunk_state(1);
	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

	const float light_dir[4] = {
		(p_light.type == RS::LIGHT_SPOT) ? ld.direction[0] : 0.0f,
		(p_light.type == RS::LIGHT_SPOT) ? ld.direction[1] : 1.0f,
		(p_light.type == RS::LIGHT_SPOT) ? ld.direction[2] : 0.0f,
		0.0f
	};
	_gl_setup_common_light_params(GL_LIGHT0, light_dir, scaled_color, 0.0f, 0.0f, 180.0f, 0.0f);

	bool has_shadow = false;
	GLuint shadow_tex = 0;
	float xy_mat[16] = {};
	float z_mat[16] = {};
	float shadow_mat[16] = {};
	_build_projective_light_matrices(p_light, p_render_data, has_shadow, shadow_tex, xy_mat, z_mat, shadow_mat);

	GLES1::LightInstance *omni_li = nullptr;
	const bool use_omni_6face_shadow = _can_use_omni_6face_shadow(p_light, p_render_data, omni_li);
	if (use_omni_6face_shadow) {
		has_shadow = true;
	}

	const bool use_tu3_shadow = (has_shadow && GLES1_CONFIG->max_texture_units >= 4);
	const bool use_tu2_shadow = (has_shadow && !use_tu3_shadow);

	scene_state.projective_light.active = true;
	scene_state.projective_light.tier = LIGHT_TIER_MID;
	scene_state.projective_light.light_type = p_light.type;
	scene_state.projective_light.has_shadow = has_shadow;
	scene_state.projective_light.active_tu_count = use_tu3_shadow ? 3U : 2U;
	scene_state.projective_light.rgb_scale = rgb_scale;

	// TU1: 2D Radial / Spot Falloff LUT + optional GL_RGB_SCALE energy boost.
	GLProjectiveTextureScope tu1_scope(true, GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, scene_state.projective_light.lut_radial_xy);
	GLES1::Router::load_matrix(xy_mat);
	if (rgb_scale > 1.0f && GLES1_CONFIG->support_texture_env_combine) {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, rgb_scale);
	} else {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	}

	if (use_omni_6face_shadow) {
		// TU2: 1D Z-Distance Ramp LUT when 4+ texture units are available.
		GLProjectiveTextureScope tu2_z_scope(use_tu3_shadow, GL_TEXTURE2);
		if (use_tu3_shadow) {
			glBindTexture(GL_TEXTURE_2D, scene_state.projective_light.lut_z_ramp);
			GLES1::Router::load_matrix(z_mat);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}

		const GLenum shadow_tu = use_tu3_shadow ? GL_TEXTURE3 : GL_TEXTURE2;
		_render_omni_6face_projective_passes(p_params, p_render_data, p_element_count, p_alpha_pass, p_light.index, omni_li, shadow_tu);
	} else {
		// TU2: 1D Z-Distance Ramp LUT (or Reverse-Z shadow map when limited to 3 texture units).
		GLProjectiveTextureScope tu2_scope(true, GL_TEXTURE2);
		if (use_tu2_shadow) {
			glBindTexture(GL_TEXTURE_2D, shadow_tex);
			if (GLES1_CONFIG->support_shadow) {
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
			}
			GLES1::Router::load_matrix(shadow_mat);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		} else {
			glBindTexture(GL_TEXTURE_2D, scene_state.projective_light.lut_z_ramp);
			GLES1::Router::load_matrix(z_mat);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}

		// TU3: Reverse-Z shadow map when 4+ texture units are available.
		GLProjectiveTextureScope tu3_scope(use_tu3_shadow, GL_TEXTURE3);
		if (use_tu3_shadow) {
			glBindTexture(GL_TEXTURE_2D, shadow_tex);
			if (GLES1_CONFIG->support_shadow) {
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
			}
			GLES1::Router::load_matrix(shadow_mat);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}

		glMatrixMode(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_positional_light_mid_tier: setup projective pass");

		_render_list_template<PASS_MODE_LIGHT_PROJECTIVE>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);
	}

	// Reset combiner scaling on TU1 before scopes pop.
	if (rgb_scale > 1.0f && GLES1_CONFIG->support_texture_env_combine) {
		glActiveTexture(GL_TEXTURE1);
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		glActiveTexture(GL_TEXTURE0);
	}

	scene_state.projective_light.active = false;
	scene_state.projective_light.active_tu_count = 0;
	scene_state.has_active_light_bounds = false;
	scene_state.active_chunk_light_count = 0;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;
	_gl_set_light_chunk_state(0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_positional_light_mid_tier: teardown");
}

void RasterizerSceneGLES1::_render_positional_light_high_tier(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass, const GlActiveLight &p_light) {
	const LightData &ld = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_lights[p_light.index] : scene_state.spot_lights[p_light.index];
	const AABB light_bounds = _compute_positional_light_aabb(ld);

	// Populate single-light chunk bounds so all 5 batcher lanes cull non-intersecting AABBs.
	scene_state.active_chunk_light_count = 1;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 1U;
	scene_state.active_chunk_light_bounds[0] = light_bounds;
	{
		const bool is_spot = (p_light.type == RS::LIGHT_SPOT);
		const Vector3 light_pos(ld.position[0], ld.position[1], ld.position[2]);
		const Vector3 forward_dir(-ld.direction[0], -ld.direction[1], -ld.direction[2]);
		const float sin_angle = is_spot ? Math::sqrt(MAX(0.0f, 1.0f - (ld.cos_spot_angle * ld.cos_spot_angle))) : 0.0f;
		scene_state.active_chunk_light_cull[0] = BatchType::_make_positional_light_cull_data(light_pos, forward_dir, ld.inv_radius, ld.cos_spot_angle, sin_angle, is_spot);
	}
	scene_state.has_active_light_bounds = true;
	scene_state.active_light_bounds = light_bounds;

	// Hue-preserving energy scaling for high-energy colored lights (e.g. SpotLightWithProjector at energy = 4.0).
	float scaled_color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	float rgb_scale = 1.0f;
	_compute_projective_light_energy_scale(ld.color, scaled_color, rgb_scale);

	// Configure GL_LIGHT0 as a zero-attenuation directional light aligned to the light axis
	// so large low-tessellation quads receive full incidence while curved meshes preserve 3D N.L shading.
	_gl_set_light_chunk_state(1);
	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));

	const float light_dir[4] = {
		(p_light.type == RS::LIGHT_SPOT) ? ld.direction[0] : 0.0f,
		(p_light.type == RS::LIGHT_SPOT) ? ld.direction[1] : 1.0f,
		(p_light.type == RS::LIGHT_SPOT) ? ld.direction[2] : 0.0f,
		0.0f
	};
	_gl_setup_common_light_params(GL_LIGHT0, light_dir, scaled_color, 0.0f, 0.0f, 180.0f, 0.0f);

	bool has_shadow = false;
	GLuint shadow_tex = 0;
	float xy_mat[16] = {};
	float z_mat[16] = {};
	float shadow_mat[16] = {};
	_build_projective_light_matrices(p_light, p_render_data, has_shadow, shadow_tex, xy_mat, z_mat, shadow_mat);

	GLES1::LightInstance *omni_li = nullptr;
	const bool use_omni_6face_shadow = _can_use_omni_6face_shadow(p_light, p_render_data, omni_li);
	if (use_omni_6face_shadow) {
		has_shadow = true;
	}

	// Resolve optional SpotLight3D projector texture.
	RID projector_rid;
	bool has_projector = false;
	if (p_light.type == RS::LIGHT_SPOT) {
		GLES1::LightInstance *li = scene_state.spot_light_sort[p_light.index].instance;
		GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();
		if (li && light_storage->light_has_projector(li->light)) {
			projector_rid = light_storage->light_get_projector(li->light);
			has_projector = projector_rid.is_valid();
		}
	}

	scene_state.projective_light.active = true;
	scene_state.projective_light.tier = LIGHT_TIER_HIGH;
	scene_state.projective_light.light_type = p_light.type;
	scene_state.projective_light.has_shadow = has_shadow;
	scene_state.projective_light.has_projector = has_projector;
	scene_state.projective_light.active_tu_count = has_shadow ? 3U : 2U;
	scene_state.projective_light.rgb_scale = rgb_scale;

	// TU1: SpotLight3D Projector texture (when present) or 2D Radial/Spot Falloff LUT + GL_RGB_SCALE energy boost.
	GLProjectiveTextureScope tu1_scope(true, GL_TEXTURE1);
	bool used_projector_border_clamp = false;
	if (has_projector) {
		GLES1::TextureStorage::get_singleton()->texture_bind_and_validate(
			projector_rid,
			GL_TEXTURE1,
			RS::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
			RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED
		);
		if (GLES1_CONFIG->support_texture_border_clamp) {
			// Clamp fragments outside the projector frustum to black instead of stretching edge texels.
			constexpr GLfloat border_black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
			glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border_black);
			used_projector_border_clamp = true;
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_positional_light_high_tier: projector GL_CLAMP_TO_BORDER");
		}
		glMatrixMode(GL_TEXTURE);

		// Flip V in projective texture space (v' = q - v)
		// so top-down 2D projector textures match light clip-space +Y.
		constexpr float FLIP_V_MAT[16] = {
			1.0f, 0.0f, 0.0f, 0.0f,
			0.0f, -1.0f, 0.0f, 0.0f,
			0.0f, 0.0f, 1.0f, 0.0f,
			0.0f, 1.0f, 0.0f, 1.0f
		};
		GLES1::Router::load_matrix(FLIP_V_MAT);
		GLES1::Router::mult_matrix(xy_mat);
	} else {
		glBindTexture(GL_TEXTURE_2D, scene_state.projective_light.lut_radial_xy);
		GLES1::Router::load_matrix(xy_mat);
	}

	if (rgb_scale > 1.0f && GLES1_CONFIG->support_texture_env_combine) {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);
		GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, rgb_scale);
	} else {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	}

	// TU2: 1D Z-Distance Ramp LUT.
	GLProjectiveTextureScope tu2_scope(true, GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, scene_state.projective_light.lut_z_ramp);
	GLES1::Router::load_matrix(z_mat);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	if (use_omni_6face_shadow) {
		// TU3: Per-face Reverse-Z Shadow Map.
		_render_omni_6face_projective_passes(p_params, p_render_data, p_element_count, p_alpha_pass, p_light.index, omni_li, GL_TEXTURE3);
	} else {
		// TU3: Reverse-Z Shadow Map when the light casts shadows.
		GLProjectiveTextureScope tu3_scope(has_shadow, GL_TEXTURE3);
		if (has_shadow) {
			glBindTexture(GL_TEXTURE_2D, shadow_tex);
			if (GLES1_CONFIG->support_shadow) {
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
				GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_GEQUAL);
			}
			GLES1::Router::load_matrix(shadow_mat);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}

		glMatrixMode(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(p_render_data->inv_cam_transform));
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_positional_light_high_tier: setup projective pass");

		_render_list_template<PASS_MODE_LIGHT_PROJECTIVE>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);
	}

	// Restore projector wrap mode and reset combiner scaling and env mode on TU1 before scopes pop.
	if (used_projector_border_clamp || (rgb_scale > 1.0f && GLES1_CONFIG->support_texture_env_combine)) {
		glActiveTexture(GL_TEXTURE1);
		if (used_projector_border_clamp) {
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		if (rgb_scale > 1.0f && GLES1_CONFIG->support_texture_env_combine) {
			GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}
		glActiveTexture(GL_TEXTURE0);
	}

	scene_state.projective_light.active = false;
	scene_state.projective_light.has_projector = false;
	scene_state.projective_light.active_tu_count = 0;
	scene_state.has_active_light_bounds = false;
	scene_state.active_chunk_light_count = 0;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;
	_gl_set_light_chunk_state(0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_positional_light_high_tier: teardown");
}

void RasterizerSceneGLES1::_render_positional_lights_projective(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_element_count, bool p_alpha_pass, const LocalVector<GlActiveLight> &p_positional_lights) {
	const PositionalLightTier tier = _get_positional_light_tier();
	const uint32_t light_count = p_positional_lights.size();
	for (uint32_t i = 0; i < light_count; i++) {
		if (unlikely(_budget_is_enabled() && _budget_exceeded())) {
			break;
		}
		if (tier == LIGHT_TIER_HIGH) {
			_render_positional_light_high_tier(p_params, p_render_data, p_element_count, p_alpha_pass, p_positional_lights[i]);
		} else {
			_render_positional_light_mid_tier(p_params, p_render_data, p_element_count, p_alpha_pass, p_positional_lights[i]);
		}
	}
}

#endif // GLES1_ENABLED
