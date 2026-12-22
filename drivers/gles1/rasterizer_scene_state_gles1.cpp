/**************************************************************************/
/*  rasterizer_scene_state_gles1.cpp                                      */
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

#include "core/templates/sort_array.h"
#include "servers/rendering/rendering_server_globals.h"
#include "storage/config.h"
#include "storage/mesh_storage.h"
#include "storage/utilities.h"

#ifdef GLES1_ENABLED

/* MATERIAL, FOG & IMMEDIATE-MODE GL STATE HELPERS */

void RasterizerSceneGLES1::_gl_setup_alpha_scissor(const GLES1::SceneMaterialData *p_material_data) {
	bool use_scissor = false;
	float threshold = 0.5f;

	if (p_material_data && p_material_data->shader_data) {
		if (p_material_data->shader_data->uses_alpha_clip) {
			use_scissor = true;

			if (
				p_material_data->approx_type != GLES1::SceneMaterialData::APPROX_NONE &&
				p_material_data->approx_data
			) {
				GLES1::StandardMaterialState *state = static_cast<GLES1::StandardMaterialState *>(p_material_data->approx_data);
				if (state->use_alpha_scissor) {
					threshold = state->alpha_scissor_threshold;
				}
			}
		} else if (p_material_data->shader_data->uses_depth_prepass_alpha) {
			use_scissor = true;
			if (bdata.pass_mode == PASS_MODE_SHADOW) {
				threshold = 0.5f;
			} else {
				threshold = ((bdata.pass_mode == PASS_MODE_COLOR_TRANSPARENT) ? 0.1f : 0.99f);
			}
		}
	}

	if (use_scissor && GLES1_CONFIG->support_alpha_test) {
		glEnable(GL_ALPHA_TEST);
		GLES1::Router::alpha_func(GL_GEQUAL, threshold);
	} else {
		glDisable(GL_ALPHA_TEST);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_alpha_scissor: alpha test setup");
}

void RasterizerSceneGLES1::_gl_setup_material_pass(const GLES1::SceneMaterialData *p_material_data, bool p_is_additive, float p_alpha_fade) {
	if (unlikely(get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_OVERDRAW)) {
		// Overdraw debug mode renders all geometry unshaded
		// with additive cyan-tinted alpha accumulation.
		glDisable(GL_LIGHTING);
		glDisable(GL_TEXTURE_2D);
		glDisable(GL_COLOR_MATERIAL);
		glDisable(GL_ALPHA_TEST);
		GLES1::Router::color4(0.4f, 0.8f, 0.8f, 0.2f);
		scene_state.enable_gl_blend(true);
		if (GLES1_CONFIG->support_blend_subtract) {
			glBlendEquationOES(GL_FUNC_ADD_OES);
		}
		if (GLES1_CONFIG->support_blend_func_separate) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		} else {
			glBlendFunc(GL_SRC_ALPHA, GL_ONE);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_material_pass: overdraw state");
		return;
	}

	const GLfloat mat_default_albedo[] = { 0.6f, 0.6f, 0.6f, CLAMP(p_alpha_fade, 0.0f, 1.0f) };
	constexpr GLfloat mat_specular[] = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr GLfloat mat_zero[] = { 0.0f, 0.0f, 0.0f, 1.0f };

	bool unshaded = (
		get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_UNSHADED ||
		(p_material_data &&
			p_material_data->shader_data &&
			p_material_data->shader_data->unshaded)
	);

	if (unshaded) {
		glDisable(GL_LIGHTING);
		scene_state.current_lighting_enabled = false;
	} else {
		glEnable(GL_LIGHTING);
		scene_state.current_lighting_enabled = true;
	}

	if (p_material_data && p_material_data->texture_cache.size() > 0) {
		glEnable(GL_TEXTURE_2D);
	} else {
		glDisable(GL_TEXTURE_2D);
	}

	bool has_approx = p_material_data && (
		p_material_data->approx_type != GLES1::SceneMaterialData::APPROX_NONE
	) && p_material_data->approx_data;

	glDisable(GL_COLOR_MATERIAL);

	_gl_setup_alpha_scissor(p_material_data);

	if (!has_approx) {
		GLES1::Router::color4(mat_default_albedo[0], mat_default_albedo[1], mat_default_albedo[2], mat_default_albedo[3]);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_DIFFUSE, mat_default_albedo);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_SPECULAR, mat_specular);
		GLES1::Router::material(GL_FRONT_AND_BACK, GL_SHININESS, 0.0f);

		if (p_is_additive) {
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, mat_zero);
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_EMISSION, mat_zero);
		} else {
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, mat_default_albedo);
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_EMISSION, mat_zero);
		}
	} else {
		const GLES1::StandardMaterialState *state = static_cast<const GLES1::StandardMaterialState *>(p_material_data->approx_data);
		const GLfloat faded_albedo[] = { state->albedo[0], state->albedo[1], state->albedo[2], CLAMP(state->albedo[3] * p_alpha_fade, 0.0f, 1.0f) };
		GLES1::Router::color4(faded_albedo[0], faded_albedo[1], faded_albedo[2], faded_albedo[3]);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_DIFFUSE, faded_albedo);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_SPECULAR, state->specular);
		GLES1::Router::material(GL_FRONT_AND_BACK, GL_SHININESS, state->shininess);

		if (p_is_additive) {
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, mat_zero);
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_EMISSION, mat_zero);
		} else {
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, faded_albedo);
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_EMISSION, state->emission);
		}
	}

	// For FVF_UNBATCHED and SMDDF, only enable GL_COLOR_MATERIAL if the batch actually
	// uses vertex colors AND the shader requests them. Otherwise, material albedo is
	// supplied directly via glColor4f and glMaterialfv below without a colour array bound.
	const bool is_immediate_draw = (_render_item_state.curr_batch == nullptr);
	const uint32_t batch_flags = _render_item_state.curr_batch ? _render_item_state.curr_batch->flags : 0;
	const bool unbatched_uses_color = (
		!is_immediate_draw &&
		(bdata.fvf == BatcherEnums::FVF_UNBATCHED || bdata.fvf == BatcherEnums::FVF_3D_SAME_MESH_LOOP) &&
		(batch_flags & BatcherEnums::BTF_3D_USES_COLORS) != 0 &&
		(
			(p_material_data && p_material_data->shader_data && p_material_data->shader_data->uses_color) ||
			(batch_flags & BatcherEnums::BTF_3D_USES_INSTANCING) != 0
		)
	);
	const bool immediate_uses_color = (
		is_immediate_draw &&
		scene_state.immediate_surface_has_colors &&
		p_material_data &&
		p_material_data->shader_data &&
		p_material_data->shader_data->uses_color
	);

	bool use_color_material = (
		immediate_uses_color ||
		unbatched_uses_color ||
		(!is_immediate_draw && _batch_util_is_colored_tier_fvf(bdata.fvf))
	);

	if (use_color_material) {
		// Reset glColor4f and diffuse/ambient material factors to white so the pipeline
		// does not double multiply the material albedo.
		constexpr GLfloat mat_white[] = { 1.0f, 1.0f, 1.0f, 1.0f };
		GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
		GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_DIFFUSE, mat_white);
		if (!p_is_additive) {
			GLES1::Router::materialv(GL_FRONT_AND_BACK, GL_AMBIENT, mat_white);
		}
		glEnable(GL_COLOR_MATERIAL);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_material_pass: material pass state");
}

void RasterizerSceneGLES1::_gl_setup_fog(const GLES1::SceneMaterialData *p_material_data) {
	const GLfloat fog_col[4] = {
		scene_state.is_additive_pass ? 0.0f : scene_state.ubo.fog_light_color[0],
		scene_state.is_additive_pass ? 0.0f : scene_state.ubo.fog_light_color[1],
		scene_state.is_additive_pass ? 0.0f : scene_state.ubo.fog_light_color[2],
		1.0f
	};

	if (
		scene_state.ubo.fog_enabled &&
		!(scene_state.current_spec_constants & SceneShaderGLES1::DISABLE_FOG) &&
		get_debug_draw_mode() != RS::VIEWPORT_DEBUG_DRAW_OVERDRAW
	) {
		glEnable(GL_FOG);
		if (scene_state.ubo.fog_mode == uint32_t(RS::ENV_FOG_MODE_DEPTH)) {
			GLES1::Router::fog(GL_FOG_MODE, static_cast<GLfloat>(GL_LINEAR));
			GLES1::Router::fog(GL_FOG_START, scene_state.ubo.fog_depth_begin);
			GLES1::Router::fog(GL_FOG_END, scene_state.ubo.fog_depth_end);
		} else {
			GLES1::Router::fog(GL_FOG_MODE, static_cast<GLfloat>(GL_EXP));
			GLES1::Router::fog(GL_FOG_DENSITY, scene_state.ubo.fog_density);
		}
		GLES1::Router::fogv(GL_FOG_COLOR, fog_col);
	} else {
		glDisable(GL_FOG);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_fog: fog state");
}

void RasterizerSceneGLES1::_gl_rsii_bind_position_texcoords(const GeometryInstanceSurface *p_surface, uint64_t p_input_mask, bool p_use_deformed_instance, uint32_t p_vertex_offset, uint32_t p_max_tu) {
	if (GLES1_CONFIG->max_texture_units <= 1 || p_max_tu == 0U) {
		return;
	}

	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();
	GLuint dummy_vao = 0;
	GLES1::Mesh::Surface::Version *ver = nullptr;
	GLuint proj_vbo = 0;
	const uint8_t *proj_ptr = nullptr;

	// Skinned or blend-shaped meshes store their deformed vertex positions in the
	// MeshInstance's surface buffer rather than the static base Mesh surface.
	// Resolve the deformed stream first so projected shadows and lights match animated poses.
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

	// Fallback to the static mesh surface if no instance deformation buffer is active.
	if (!ver) {
		ver = mesh_storage->mesh_surface_get_vertex_arrays_and_format(p_surface->surface, p_input_mask, dummy_vao);
		proj_vbo = GLES1_CONFIG->support_vbo ? mesh_storage->mesh_surface_get_vertex_buffer(p_surface->surface) : 0;
		proj_ptr = (proj_vbo == 0) ? mesh_storage->mesh_surface_get_vertex_array(p_surface->surface) : nullptr;
	}

	if (!ver || (proj_vbo == 0 && proj_ptr == nullptr)) {
		// Nothing to do if we find nothing...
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
	const void *v_ofs_ptr = nullptr;
	if (proj_vbo != 0) {
		v_ofs_ptr = reinterpret_cast<const void *>(static_cast<uintptr_t>(byte_offset));
	} else {
		v_ofs_ptr = reinterpret_cast<const void *>(proj_ptr + byte_offset);
	}

	// Route 3D vertex positions into TU1..p_max_tu so hardware GL_TEXTURE matrices
	// project local vertices into light/shadow clip-space.
	const uint32_t clamped_max_tu = MIN(p_max_tu, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
	for (uint32_t tu = 1; tu < static_cast<uint32_t>(GLES1_CONFIG->max_texture_units) && tu <= 3U; tu++) {
		glClientActiveTexture(GL_TEXTURE0 + tu);
		if (tu <= clamped_max_tu) {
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

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_rsii_bind_position_texcoords: bind projective texcoords");
}

void RasterizerSceneGLES1::_gl_rsii_apply_modulated_vertex_colors(const GeometryInstanceSurface *p_surface, const GLES1::SceneMaterialData *p_material_data, uint64_t p_input_mask, uint32_t p_vertex_offset) {
	// Depth, shadow projection, and UV2 material baking passes
	// do not modulate per-vertex colors by albedo.
	if (
		bdata.pass_mode == PASS_MODE_SHADOW ||
		bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION ||
		bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE ||
		bdata.pass_mode == PASS_MODE_MATERIAL
	) {
		return;
	}

	// Only needed when the surface binds a per-vertex color array.
	// Otherwise the colour functions carries albedo directly.
	if (
		!p_surface ||
		!p_material_data ||
		!(p_input_mask & (1ULL << RS::ARRAY_COLOR)) ||
		p_surface->color_cache.is_empty()
	) {
		return;
	}

	const float fade_alpha = CLAMP(p_surface->distance_fade_alpha, 0.0f, 1.0f);
	float ar = 1.0f;
	float ag = 1.0f;
	float ab = 1.0f;
	float aa = fade_alpha;

	if (
		p_material_data->approx_type != GLES1::SceneMaterialData::APPROX_NONE &&
		p_material_data->approx_data
	) {
		const GLES1::StandardMaterialState *st = static_cast<const GLES1::StandardMaterialState *>(p_material_data->approx_data);

		// Multiply alpha channel by the fade
		ar = st->albedo[0];
		ag = st->albedo[1];
		ab = st->albedo[2];
		aa = st->albedo[3] * fade_alpha;
	}

	if (
		// Don't count white
		ar == 1.0f &&
		ag == 1.0f &&
		ab == 1.0f &&
		aa == 1.0f
	) {
		return;
	}

	// Multiply per-vertex colors by the material albedo and distance fade into the reusable scratch buffer.
	// When GL_COLOR_ARRAY is enabled, the bound color array overrides glColor4f, so without CPU
	// modulation the material's albedo (including alpha) would be ignored.
	const uint32_t c_count = static_cast<uint32_t>(p_surface->color_cache.size());
	scene_state.immediate_modulated_colors.resize(c_count * 4U);

	const Color *src = p_surface->color_cache.ptr();
	uint8_t *dst = scene_state.immediate_modulated_colors.ptr();

	for (uint32_t i = 0; i < c_count; i++) {
		const uint32_t ofs = i * 4U;
		dst[ofs + 0] = static_cast<uint8_t>(CLAMP(src[i].r * ar * 255.0f, 0.0f, 255.0f));
		dst[ofs + 1] = static_cast<uint8_t>(CLAMP(src[i].g * ag * 255.0f, 0.0f, 255.0f));
		dst[ofs + 2] = static_cast<uint8_t>(CLAMP(src[i].b * ab * 255.0f, 0.0f, 255.0f));
		dst[ofs + 3] = static_cast<uint8_t>(CLAMP(src[i].a * aa * 255.0f, 0.0f, 255.0f));
	}

	// Unbind and apply the raw state
	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_rsii_apply_modulated_vertex_colors: glBindBuffer 0");
	}
	const uint32_t safe_offset = (p_vertex_offset < c_count) ? p_vertex_offset : 0U;
	glEnableClientState(GL_COLOR_ARRAY);
	glColorPointer(4, GL_UNSIGNED_BYTE, 0, dst + (static_cast<size_t>(safe_offset) * 4U));
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_rsii_apply_modulated_vertex_colors: glColorPointer");
}

void RasterizerSceneGLES1::_gl_setup_uv2_material_pass(GLES1::SceneMaterialData *p_material_data, uint64_t p_spec_constants) {
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_COLOR_MATERIAL);

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE1);
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		glActiveTexture(GL_TEXTURE0);
	}

	const bool has_approx = p_material_data && (p_material_data->approx_type != GLES1::SceneMaterialData::APPROX_NONE) && p_material_data->approx_data;
	const GLES1::StandardMaterialState *state = has_approx ? static_cast<const GLES1::StandardMaterialState *>(p_material_data->approx_data) : nullptr;

	if (p_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_ALBEDO) {
		if (p_material_data && p_material_data->texture_cache.size() > 0) {
			glEnable(GL_TEXTURE_2D);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		} else {
			glDisable(GL_TEXTURE_2D);
			glBindTexture(GL_TEXTURE_2D, 0);
		}
		if (state) {
			GLES1::Router::color4(state->albedo[0], state->albedo[1], state->albedo[2], state->albedo[3]);
		} else {
			GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
		}
	} else if (p_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_NORMAL) {
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		// Flat tangent-space normal (0.5, 0.5, 1.0, 1.0)
		GLES1::Router::color4(0.5f, 0.5f, 1.0f, 1.0f);
	} else if (p_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_ORM) {
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (state) {
			// Derive roughness and metallic from approximated shininess and specular reflectance.
			const float roughness = CLAMP(1.0f - (state->shininess / 128.0f), 0.0f, 1.0f);
			const float metallic = CLAMP((state->specular[0] + state->specular[1] + state->specular[2]) * (1.0f / 3.0f), 0.0f, 1.0f);
			GLES1::Router::color4(1.0f, roughness, metallic, 1.0f);
		} else {
			// Default ORM (AO = 1.0, Roughness = 0.8, Metallic = 0.2)
			GLES1::Router::color4(1.0f, 0.8f, 0.2f, 1.0f);
		}
	} else if (p_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_EMISSION) {
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (state) {
			GLES1::Router::color4(state->emission[0], state->emission[1], state->emission[2], 1.0f);
		} else {
			GLES1::Router::color4(0.0f, 0.0f, 0.0f, 1.0f);
		}
	}

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_uv2_material_pass: setup");
}

void RasterizerSceneGLES1::_gl_bind_lightmap(const GeometryInstanceSurface *p_surface) {
	if (scene_state.current_lightmap_active) {
		_gl_unbind_lightmap();
	}

	if (
		GLES1_CONFIG->max_texture_units <= 1 ||
		scene_state.is_additive_pass ||
		(bdata.pass_mode != PASS_MODE_COLOR && bdata.pass_mode != PASS_MODE_COLOR_TRANSPARENT) ||
		!p_surface ||
		!p_surface->owner ||
		!p_surface->owner->lightmap_instance.is_valid()) {
		return;
	}

	GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();
	GLES1::LightmapInstance *li = light_storage->get_lightmap_instance(p_surface->owner->lightmap_instance);
	if (!li) {
		return;
	}
	GLES1::Lightmap *lm = light_storage->get_lightmap(li->lightmap);
	if (!lm || !lm->light_texture.is_valid()) {
		return;
	}

	GLES1::TextureStorage::get_singleton()->texture_bind_and_validate(
		lm->light_texture,
		GL_TEXTURE1,
		RS::CANVAS_ITEM_TEXTURE_FILTER_LINEAR,
		RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED
	);

	if (GLES1_CONFIG->support_texture_env_combine) {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PREVIOUS);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_TEXTURE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PREVIOUS);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
	} else {
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	}

	const Rect2 &uv_scale = p_surface->owner->lightmap_uv_scale;
	const float lm_mat[16] = {
		static_cast<float>(uv_scale.size.x), 0.0f, 0.0f, 0.0f,
		0.0f, static_cast<float>(uv_scale.size.y), 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		static_cast<float>(uv_scale.position.x), static_cast<float>(uv_scale.position.y), 0.0f, 1.0f
	};
	glMatrixMode(GL_TEXTURE);
	glPushMatrix();
	GLES1::Router::load_matrix(lm_mat);
	glMatrixMode(GL_MODELVIEW);
	glActiveTexture(GL_TEXTURE0);

	// Disable base-pass ambient and sky-fill lighting so TU1 modulates raw albedo by the lightmap.
	scene_state.prev_lightmap_lighting_enabled = scene_state.current_lighting_enabled;
	if (scene_state.current_lighting_enabled) {
		glDisable(GL_LIGHTING);
		scene_state.current_lighting_enabled = false;
	}

	scene_state.current_lightmap_active = true;
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_bind_lightmap: bind TU1 lightmap");
}

void RasterizerSceneGLES1::_gl_unbind_lightmap() {
	if (!scene_state.current_lightmap_active) {
		return;
	}

	if (scene_state.prev_lightmap_lighting_enabled) {
		glEnable(GL_LIGHTING);
		scene_state.current_lighting_enabled = true;
	}
	scene_state.prev_lightmap_lighting_enabled = false;

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE1);
		glMatrixMode(GL_TEXTURE);
		glPopMatrix();
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		glMatrixMode(GL_MODELVIEW);
		glActiveTexture(GL_TEXTURE0);
	}

	scene_state.current_lightmap_active = false;
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_unbind_lightmap: unbind TU1 lightmap");
}

void RasterizerSceneGLES1::_gl_setup_light(bool p_two_sided) {
	glEnable(GL_LIGHTING);
	glEnable(GL_NORMALIZE);
	glShadeModel(GL_SMOOTH);

	const GLfloat two_side[] = { p_two_sided ? 1.0f : 0.0f };
	GLES1::Router::light_modelv(GL_LIGHT_MODEL_TWO_SIDE, two_side);
}

void RasterizerSceneGLES1::_gl_setup_sky_fill_light(const Color &p_sky_top, const Color &p_ground_bottom) {
	const GLfloat sky_fill_col[] = {
		MAX(0.0f, p_sky_top.r - p_ground_bottom.r),
		MAX(0.0f, p_sky_top.g - p_ground_bottom.g),
		MAX(0.0f, p_sky_top.b - p_ground_bottom.b),
		1.0f
	};
	constexpr GLfloat zero_col[] = { 0.0f, 0.0f, 0.0f, 1.0f };
	constexpr GLfloat top_pos[] = { 0.0f, 1.0f, 0.0f, 0.0f };

	int max_lights = GLES1_CONFIG->max_lights;
	int sky_light_idx = GL_LIGHT0 + (max_lights - 1);

	glEnable(sky_light_idx);
	GLES1::Router::lightv(sky_light_idx, GL_AMBIENT, zero_col);
	GLES1::Router::lightv(sky_light_idx, GL_DIFFUSE, sky_fill_col);
	GLES1::Router::lightv(sky_light_idx, GL_SPECULAR, zero_col);
	GLES1::Router::lightv(sky_light_idx, GL_POSITION, top_pos);
	GLES1::Router::light(sky_light_idx, GL_CONSTANT_ATTENUATION, 1.0f);
	GLES1::Router::light(sky_light_idx, GL_LINEAR_ATTENUATION, 0.0f);
	GLES1::Router::light(sky_light_idx, GL_QUADRATIC_ATTENUATION, 0.0f);
	GLES1::Router::light(sky_light_idx, GL_SPOT_CUTOFF, 180.0f);
	GLES1::Router::light(sky_light_idx, GL_SPOT_EXPONENT, 0.0f);

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_sky_fill_light");
}

void RasterizerSceneGLES1::_gl_setup_ambient_model(const Color &p_color) {
	const GLfloat ambient_col[] = { p_color.r, p_color.g, p_color.b, p_color.a };
	GLES1::Router::light_modelv(GL_LIGHT_MODEL_AMBIENT, ambient_col);
}

int RasterizerSceneGLES1::_get_light_chunk_capacity() const {
	return MAX(0, MIN(GLES1_CONFIG->max_lights - 1, static_cast<int>(SceneState::MAX_CHUNK_LIGHTS)));
}

void RasterizerSceneGLES1::_gl_set_light_chunk_state(int p_active_count) {
	const int max_lights = GLES1_CONFIG->max_lights;
	const int limit = _get_light_chunk_capacity();
	const int clamped = CLAMP(p_active_count, 0, limit);
	uint32_t mask = 0;
	for (int i = 0; i < max_lights - 1; i++) {
		if (i < clamped) {
			glEnable(GL_LIGHT0 + i);
			mask |= (1U << i);
		} else {
			glDisable(GL_LIGHT0 + i);
		}
	}
	scene_state.active_light_enable_mask = mask;
}

void RasterizerSceneGLES1::_gl_setup_common_light_params(int p_gl_light, const float p_pos_or_dir[4], const float p_color[3], float p_linear_attenuation, float p_quadratic_attenuation, float p_spot_cutoff, float p_spot_exponent) {
	constexpr float light_amb[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	GLES1::Router::lightv(p_gl_light, GL_AMBIENT, light_amb);
	GLES1::Router::lightv(p_gl_light, GL_POSITION, p_pos_or_dir);

	const float light_col[4] = { p_color[0], p_color[1], p_color[2], 1.0f };
	GLES1::Router::lightv(p_gl_light, GL_DIFFUSE, light_col);
	GLES1::Router::lightv(p_gl_light, GL_SPECULAR, light_col);

	// Clamp
	const float safe_lin_att = (Math::is_finite(p_linear_attenuation) && p_linear_attenuation > 0.0f) ? p_linear_attenuation : 0.0f;
	const float safe_quad_att = (Math::is_finite(p_quadratic_attenuation) && p_quadratic_attenuation > 0.0f) ? p_quadratic_attenuation : 0.0f;
	const float safe_spot_cutoff = (!Math::is_finite(p_spot_cutoff) || p_spot_cutoff >= 180.0f) ? 180.0f : CLAMP(p_spot_cutoff, 0.0f, 90.0f);
	const float safe_spot_exponent = Math::is_finite(p_spot_exponent) ? CLAMP(p_spot_exponent, 0.0f, 128.0f) : 0.0f;

	GLES1::Router::light(p_gl_light, GL_CONSTANT_ATTENUATION, 1.0f);
	GLES1::Router::light(p_gl_light, GL_LINEAR_ATTENUATION, safe_lin_att);
	GLES1::Router::light(p_gl_light, GL_QUADRATIC_ATTENUATION, safe_quad_att);
	GLES1::Router::light(p_gl_light, GL_SPOT_CUTOFF, safe_spot_cutoff);
	GLES1::Router::light(p_gl_light, GL_SPOT_EXPONENT, safe_spot_exponent);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_common_light_params: light scalar params");
}

void RasterizerSceneGLES1::_gl_setup_directional_light(const DirectionalLightData &p_light, int p_light_idx) {
	const int gl_light = GL_LIGHT0 + p_light_idx;
	const float light_dir[4] = { p_light.direction[0], p_light.direction[1], p_light.direction[2], 0.0f };
	_gl_setup_common_light_params(gl_light, light_dir, p_light.color, 0.0f, 0.0f);

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_directional_light: setup directional light");
}

void RasterizerSceneGLES1::_gl_setup_omni_light(const LightData &p_light, int p_light_idx) {
	const int gl_light = GL_LIGHT0 + p_light_idx;
	const float light_pos[4] = { p_light.position[0], p_light.position[1], p_light.position[2], 1.0f };
	const float eff_att = (p_light.attenuation > 0.0f) ? p_light.attenuation : 1.0f;
	const float lin_att = eff_att * p_light.inv_radius;
	const float quad_att = 16.0f * eff_att * p_light.inv_radius * p_light.inv_radius;
	_gl_setup_common_light_params(gl_light, light_pos, p_light.color, lin_att, quad_att);

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_omni_light: setup omni light");
}

void RasterizerSceneGLES1::_gl_setup_spot_light(const LightData &p_light, int p_light_idx) {
	const int gl_light = GL_LIGHT0 + p_light_idx;
	const float light_pos[4] = { p_light.position[0], p_light.position[1], p_light.position[2], 1.0f };
	const float spot_dir[3] = { -p_light.direction[0], -p_light.direction[1], -p_light.direction[2] };
	GLES1::Router::lightv(gl_light, GL_SPOT_DIRECTION, spot_dir);

	// Clamp
	const float clamped_cos = CLAMP(p_light.cos_spot_angle, -1.0f, 1.0f);
	const float cutoff = CLAMP(Math::rad_to_deg(Math::acos(clamped_cos)), 0.0f, 90.0f);
	const float eff_att = (p_light.attenuation > 0.0f) ? p_light.attenuation : 1.0f;
	const float lin_att = eff_att * p_light.inv_radius;
	const float quad_att = 16.0f * eff_att * p_light.inv_radius * p_light.inv_radius;
	const float spot_attenuation = (p_light.inv_spot_attenuation > 0.0f) ? (1.0f / p_light.inv_spot_attenuation) : 1.0f;
	const float spot_exponent = CLAMP(spot_attenuation, 0.0f, 128.0f);
	_gl_setup_common_light_params(gl_light, light_pos, p_light.color, lin_att, quad_att, cutoff, spot_exponent);

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_setup_spot_light: setup spot light");
}

void RasterizerSceneGLES1::_gl_setup_active_light_and_bounds(const GlActiveLight &p_light, int p_slot_idx, bool &r_has_directional, bool &r_bounds_init, AABB &r_bounds) {
	if (p_light.type == RS::LIGHT_DIRECTIONAL) {
		_gl_setup_directional_light(scene_state.directional_lights[p_light.index], p_slot_idx);
		r_has_directional = true;
		if (p_slot_idx >= 0 && p_slot_idx < static_cast<int>(SceneState::MAX_CHUNK_LIGHTS)) {
			scene_state.active_chunk_directional_mask |= (1U << p_slot_idx);
			if (scene_state.directional_lights[p_light.index].bake_mode == RS::LIGHT_BAKE_STATIC) {
				scene_state.active_chunk_static_mask |= (1U << p_slot_idx);
			}
		}
	} else {
		const LightData &ld = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_lights[p_light.index] : scene_state.spot_lights[p_light.index];
		if (p_light.type == RS::LIGHT_OMNI) {
			_gl_setup_omni_light(ld, p_slot_idx);
		} else {
			_gl_setup_spot_light(ld, p_slot_idx);
		}
		const AABB l_aabb = _compute_positional_light_aabb(ld);
		if (p_slot_idx >= 0 && p_slot_idx < static_cast<int>(SceneState::MAX_CHUNK_LIGHTS)) {
			const bool is_spot = (p_light.type == RS::LIGHT_SPOT);
			const Vector3 light_pos(ld.position[0], ld.position[1], ld.position[2]);
			// Data is stored in world-space +Z. Negate to match the spotlight emission axis.
			const Vector3 forward_dir(-ld.direction[0], -ld.direction[1], -ld.direction[2]);
			const float sin_angle = is_spot ? Math::sqrt(MAX(0.0f, 1.0f - (ld.cos_spot_angle * ld.cos_spot_angle))) : 0.0f;
			scene_state.active_chunk_positional_mask |= (1U << p_slot_idx);
			if (ld.bake_mode == RS::LIGHT_BAKE_STATIC) {
				scene_state.active_chunk_static_mask |= (1U << p_slot_idx);
			}
			scene_state.active_chunk_light_bounds[p_slot_idx] = l_aabb;
			scene_state.active_chunk_light_cull[p_slot_idx] = BatchType::_make_positional_light_cull_data(light_pos, forward_dir, ld.inv_radius, ld.cos_spot_angle, sin_angle, is_spot);
		}
		if (!r_bounds_init) {
			r_bounds = l_aabb;
			r_bounds_init = true;
		} else {
			r_bounds.merge_with(l_aabb);
		}
	}
}

void RasterizerSceneGLES1::_gl_batch_material_manage_texture_shadows() {
	// TU1
	glActiveTexture(GL_TEXTURE1);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, scene_state.current_shadow_texture);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_batch_material_manage_texture_shadows: GL_TEXTURE1 projective texture restore");

	if (GLES1_CONFIG->max_texture_units > 2) {
		// TU2
		glActiveTexture(GL_TEXTURE2);
		glEnable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, scene_state.z_bound_texture);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_batch_material_manage_texture_shadows: GL_TEXTURE2 projective texture restore");
	}

	glActiveTexture(GL_TEXTURE0);
}

uint32_t RasterizerSceneGLES1::_gl_get_active_projective_tu_count() const {
	if (GLES1_CONFIG->max_texture_units <= 1) {
		return 0U;
	}
	const uint32_t avail_tu = static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1);
	if (bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
		return MIN(2U, avail_tu);
	}
	if (bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE && scene_state.projective_light.active) {
		return MIN(scene_state.projective_light.active_tu_count, MIN(3U, avail_tu));
	}
	return 0U;
}

void RasterizerSceneGLES1::_gl_push_projective_texture_matrices(const Transform3D &p_world_xform) {
	const uint32_t max_proj_tu = _gl_get_active_projective_tu_count();
	if (max_proj_tu == 0U) {
		return;
	}

	const float *world_mat = _gl_mult_transform(p_world_xform);
	for (uint32_t tu = 1; tu <= max_proj_tu; tu++) {
		glActiveTexture(GL_TEXTURE0 + tu);
		glMatrixMode(GL_TEXTURE);
		glPushMatrix();
		GLES1::Router::mult_matrix(world_mat);
	}

	glActiveTexture(GL_TEXTURE0);
	glMatrixMode(GL_MODELVIEW);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_push_projective_texture_matrices: push texture matrices");
}

void RasterizerSceneGLES1::_gl_pop_projective_texture_matrices() {
	const uint32_t max_proj_tu = _gl_get_active_projective_tu_count();
	if (max_proj_tu == 0U) {
		return;
	}

	for (uint32_t tu = 1; tu <= max_proj_tu; tu++) {
		glActiveTexture(GL_TEXTURE0 + tu);
		glMatrixMode(GL_TEXTURE);
		glPopMatrix();
	}

	glActiveTexture(GL_TEXTURE0);
	glMatrixMode(GL_MODELVIEW);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_pop_projective_texture_matrices: pop texture matrices");
}

void RasterizerSceneGLES1::_gl_cleanup_batch_draw_state(bool p_use_palette) {
	_gl_set_client_states(0);

	if (GLES1_CONFIG->max_texture_units > 1) {
		if (GLES1_CONFIG->max_texture_units > 3) {
			glClientActiveTexture(GL_TEXTURE3);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glClientActiveTexture(GL_TEXTURE1);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		glClientActiveTexture(GL_TEXTURE0);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_cleanup_batch_draw_state: Texture unit state cleanup");

	if (p_use_palette) {
		glDisableClientState(GL_MATRIX_INDEX_ARRAY_OES);
		glDisableClientState(GL_WEIGHT_ARRAY_OES);
	}

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	if (
		bdata.pass_mode != PASS_MODE_SHADOW &&
		bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
	) {
		GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_gl_cleanup_batch_draw_state: Unbind state");
}

/* POSITIONAL LIGHT SPATIAL CLUSTERING */

// Spatial clustering entry pairing a positional light with its 30-bit Morton code.
struct SpatialLightEntryGLES1 {
	uint32_t morton_code = 0;
	RasterizerSceneGLES1::GlActiveLight light;
};

// Ascending comparator for sorting positional lights along a 3D Morton curve.
struct SpatialLightEntrySortGLES1 {
	_FORCE_INLINE_ bool operator()(const SpatialLightEntryGLES1 &p_a, const SpatialLightEntryGLES1 &p_b) const {
		return p_a.morton_code < p_b.morton_code;
	}
};

// Expands the lower 10 bits of an integer so each bit is separated by two zero bits for 3D Morton encoding.
static _FORCE_INLINE_ uint32_t _morton_expand_bits_10_gles1(uint32_t p_v) {
	p_v &= 0x000003FFU;
	p_v = (p_v | (p_v << 16)) & 0x030000FFU;
	p_v = (p_v | (p_v << 8)) & 0x0300F00FU;
	p_v = (p_v | (p_v << 4)) & 0x030C30C3U;
	p_v = (p_v | (p_v << 2)) & 0x09249249U;
	return p_v;
}

Vector3 RasterizerSceneGLES1::_get_positional_light_position(const GlActiveLight &p_light) const {
	const LightData &ld = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_lights[p_light.index] : scene_state.spot_lights[p_light.index];
	return Vector3(ld.position[0], ld.position[1], ld.position[2]);
}

void RasterizerSceneGLES1::_cluster_positional_lights(LocalVector<GlActiveLight> &r_lights) const {
	const uint32_t count = r_lights.size();
	if (count <= 1U) {
		return;
	}

	Vector3 min_pos = _get_positional_light_position(r_lights[0]);
	Vector3 max_pos = min_pos;
	for (uint32_t i = 1U; i < count; i++) {
		const Vector3 pos = _get_positional_light_position(r_lights[i]);
		min_pos = min_pos.min(pos);
		max_pos = max_pos.max(pos);
	}

	const Vector3 extent = max_pos - min_pos;
	const float inv_x = (extent.x > 1e-4f) ? (1023.0f / extent.x) : 0.0f;
	const float inv_y = (extent.y > 1e-4f) ? (1023.0f / extent.y) : 0.0f;
	const float inv_z = (extent.z > 1e-4f) ? (1023.0f / extent.z) : 0.0f;

	LocalVector<SpatialLightEntryGLES1> entries;
	entries.resize(count);
	for (uint32_t i = 0; i < count; i++) {
		const Vector3 rel = _get_positional_light_position(r_lights[i]) - min_pos;
		const uint32_t qx = static_cast<uint32_t>(CLAMP(rel.x * inv_x, 0.0f, 1023.0f));
		const uint32_t qy = static_cast<uint32_t>(CLAMP(rel.y * inv_y, 0.0f, 1023.0f));
		const uint32_t qz = static_cast<uint32_t>(CLAMP(rel.z * inv_z, 0.0f, 1023.0f));
		entries[i].morton_code = (_morton_expand_bits_10_gles1(qx) << 2) | (_morton_expand_bits_10_gles1(qy) << 1) | _morton_expand_bits_10_gles1(qz);
		entries[i].light = r_lights[i];
	}

	SortArray<SpatialLightEntryGLES1, SpatialLightEntrySortGLES1> sorter;
	sorter.sort(entries.ptr(), count);

	for (uint32_t i = 0; i < count; i++) {
		r_lights[i] = entries[i].light;
	}
}

AABB RasterizerSceneGLES1::_compute_positional_light_aabb(const LightData &p_light) const {
	const float radius = (p_light.inv_radius > 0.0f) ? (1.0f / p_light.inv_radius) : 0.0f;
	const Vector3 pos(p_light.position[0], p_light.position[1], p_light.position[2]);
	const Vector3 ext(radius, radius, radius);
	return AABB(pos - ext, ext * 2.0f);
}

bool RasterizerSceneGLES1::_is_aabb_culled_by_active_light(const AABB &p_aabb) const {
	if (!scene_state.is_additive_pass) {
		return false;
	}

	if (scene_state.has_active_light_bounds && !scene_state.active_light_bounds.intersects(p_aabb)) {
		return true;
	}

	if (scene_state.has_active_omni_face_planes) {
		// Reject AABBs completely outside any of the 4 world-space omni face pyramid planes.
		const Vector3 aabb_min = p_aabb.position;
		const Vector3 aabb_max = p_aabb.position + p_aabb.size;
		for (int i = 0; i < 4; i++) {
			const float nx = scene_state.active_omni_face_planes[i][0];
			const float ny = scene_state.active_omni_face_planes[i][1];
			const float nz = scene_state.active_omni_face_planes[i][2];
			const float d = scene_state.active_omni_face_planes[i][3];
			const float px = (nx >= 0.0f) ? aabb_max.x : aabb_min.x;
			const float py = (ny >= 0.0f) ? aabb_max.y : aabb_min.y;
			const float pz = (nz >= 0.0f) ? aabb_max.z : aabb_min.z;
			if ((nx * px + ny * py + nz * pz + d) < 0.0f) {
				return true;
			}
		}
	}

	if (scene_state.has_active_split_z_slab) {
		// Project world-space AABB onto the camera view-space Z axis to cull against [split_near, split_far].
		const Vector3 half_extents = p_aabb.size * 0.5f;
		const Vector3 center = p_aabb.position + half_extents;
		const Vector3 &view_z_row = scene_state.active_split_view_matrix.basis.rows[2];
		const float center_z = view_z_row.dot(center) + scene_state.active_split_view_matrix.origin.z;
		const float extent_z = (
			Math::abs(view_z_row.x) * half_extents.x +
			Math::abs(view_z_row.y) * half_extents.y +
			Math::abs(view_z_row.z) * half_extents.z
		);
		const float min_eye_z = center_z - extent_z;
		const float max_eye_z = center_z + extent_z;

		// Split [split_near, split_far] corresponds to eye_z in [-split_far, -split_near].
		if (min_eye_z > -scene_state.active_split_z_near) {
			return true;
		}
		if (scene_state.active_split_z_has_far && max_eye_z < -scene_state.active_split_z_far) {
			return true;
		}
	}

	return false;
}

uint32_t RasterizerSceneGLES1::_compute_active_light_mask_for_aabb(const AABB &p_aabb, bool p_uses_lightmap) const {
	if (!scene_state.is_additive_pass || scene_state.active_chunk_light_count == 0) {
		return scene_state.active_light_enable_mask;
	}
	uint32_t desired_mask = scene_state.active_chunk_directional_mask;
	uint32_t pos_mask = scene_state.active_chunk_positional_mask;
	if (pos_mask != 0) {
		if (!scene_state.has_active_light_bounds || scene_state.active_light_bounds.intersects(p_aabb)) {
			for (uint32_t i = 0; i < scene_state.active_chunk_light_count; i++) {
				const uint32_t bit = (1U << i);
				// Reject non-intersecting batches using exact
				// sphere-vs-AABB and spot cone tests.
				if ((pos_mask & bit) && scene_state.active_chunk_light_bounds[i].intersects(p_aabb) && BatchType::_positional_light_intersects_aabb(scene_state.active_chunk_light_cull[i], p_aabb)) {
					desired_mask |= bit;
				}
			}
		}
	}
	if (p_uses_lightmap) {
		// Skip LIGHT_BAKE_STATIC lights on lightmapped surfaces.
		desired_mask &= ~scene_state.active_chunk_static_mask;
	}
	return desired_mask;
}

void RasterizerSceneGLES1::_set_active_light_enable_mask(uint32_t p_desired_mask) {
	const uint32_t diff = scene_state.active_light_enable_mask ^ p_desired_mask;
	if (diff == 0) {
		return;
	}
	for (uint32_t i = 0; i < scene_state.active_chunk_light_count; i++) {
		const uint32_t bit = (1U << i);
		if (diff & bit) {
			if (p_desired_mask & bit) {
				glEnable(GL_LIGHT0 + i);
			} else {
				glDisable(GL_LIGHT0 + i);
			}
		}
	}
	scene_state.active_light_enable_mask = p_desired_mask;
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_set_active_light_enable_mask: diff toggle lights");
}

bool RasterizerSceneGLES1::_apply_active_light_mask_for_aabb(const AABB &p_aabb, bool p_uses_lightmap) {
	if (!scene_state.is_additive_pass || scene_state.active_chunk_light_count == 0) {
		return true;
	}
	if (_is_aabb_culled_by_active_light(p_aabb)) {
		return false;
	}
	if (scene_state.active_chunk_positional_mask == 0 && !(p_uses_lightmap && scene_state.active_chunk_static_mask != 0)) {
		return true;
	}
	const uint32_t desired_mask = _compute_active_light_mask_for_aabb(p_aabb, p_uses_lightmap);
	if (desired_mask == 0) {
		return false;
	}
	_set_active_light_enable_mask(desired_mask);
	return true;
}

/* SCENE STATE RESET */

void RasterizerSceneGLES1::SceneState::reset_gl_state() {
	glDisable(GL_BLEND);
	if (GLES1_CONFIG->support_blend_subtract) {
		glBlendEquationOES(GL_FUNC_ADD_OES);
	}
	if (GLES1_CONFIG->support_blend_func_separate) {
		glBlendFuncSeparateOES(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	} else {
		glBlendFunc(GL_ONE, GL_ZERO);
	}
	current_blend_enabled = false;

	glDisable(GL_SCISSOR_TEST);
	current_scissor_test_enabled = false;

	glDisable(GL_ALPHA_TEST);
	if (GLES1_CONFIG->support_alpha_test) {
		GLES1::Router::alpha_func(GL_ALWAYS, 0.0f);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::reset_gl_state: alpha test reset");

	glCullFace(GL_BACK);
	glEnable(GL_CULL_FACE);
	cull_mode = RS::CULL_MODE_BACK;

	glDepthMask(GL_FALSE);
	current_depth_draw_enabled = false;
	glDisable(GL_DEPTH_TEST);
	glDepthFunc(GL_GEQUAL);
	current_depth_test_enabled = false;

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GLES1::Router::polygon_offset(0.0f, 0.0f);

	glDisable(GL_FOG);

	GLES1Scene::_gl_scrub_texture_units(0, true, true);
	if (GLES1_CONFIG->support_matrix_palette) {
		matrix_palette_active = false;
		glDisable(GL_MATRIX_PALETTE_OES);
		glDisableClientState(GL_MATRIX_INDEX_ARRAY_OES);
		glDisableClientState(GL_WEIGHT_ARRAY_OES);
	}
	projective_light.active = false;
	projective_light.active_tu_count = 0;
	has_active_omni_face_planes = false;
	has_active_split_z_slab = false;
	active_split_z_has_far = false;
	base_pass_directional_light_mask = 0;
	current_lightmap_active = false;
	current_lighting_enabled = false;
	prev_lightmap_lighting_enabled = false;
	glDisable(GL_COLOR_MATERIAL);
	glDisable(GL_LIGHTING);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::reset_gl_state: texture and lighting scrub");
}

#endif // GLES1_ENABLED
