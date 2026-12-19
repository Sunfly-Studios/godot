/**************************************************************************/
/*  rasterizer_scene_gles1.cpp                                            */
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

#include "drivers/gles1/effects/copy_effects.h"
#include "drivers/gles1/effects/feed_effects.h"
#include "rasterizer_gles1.h"
#include "storage/config.h"
#include "storage/mesh_storage.h"
#include "storage/particles_storage.h"
#include "storage/texture_storage.h"
#include "rasterizer_scene_batcher_helpers_gles1.h"

#include "core/config/project_settings.h"
#include "core/templates/sort_array.h"
#include "servers/camera/camera_feed.h"
#include "servers/camera_server.h"
#include "servers/rendering/rendering_server_default.h"
#include "servers/rendering/rendering_server_globals.h"

#ifdef GLES1_ENABLED

RasterizerSceneGLES1 *RasterizerSceneGLES1::singleton = nullptr;

/* STATIC */

// Shared constants across the driver
static constexpr float QV_FALLBACK[12] = {
	// -0.99 is for some drivers that have strict
	// frustum culling.
	-1.0f, -1.0f, -0.999999f,
	1.0f, -1.0f, -0.999999f,
	-1.0f, 1.0f, -0.999999f,
	1.0f, 1.0f, -0.999999f
};

static constexpr GLES1::GLfixed_t QV_FALLBACK_X[12] = {
	-65536, -65536, -65535,
	65536, -65536, -65535,
	-65536, 65536, -65535,
	65536, 65536, -65535
};

static constexpr int GRID_SIZE = 16;
static constexpr int NUM_VERTICES = GRID_SIZE * GRID_SIZE * 6;
static constexpr int MAX_SKY_PROCESSING_LAYERS = 6;
static constexpr int MAXIMUM_COLOR_ATTACHMENT = 4;
static constexpr uint64_t PASS_SPEC_FLAGS[4] = {
	SceneShaderGLES1::RENDER_MATERIAL_ALBEDO,
	SceneShaderGLES1::RENDER_MATERIAL_NORMAL,
	SceneShaderGLES1::RENDER_MATERIAL_ORM,
	SceneShaderGLES1::RENDER_MATERIAL_EMISSION,
};

#ifdef TOOLS_ENABLED
// We manually draw the grid X/Y/Z editor lines regardless
// of the world's opinion.
// This is because the shader in Node3DEditorPlugin is a ghost
// shader that exists but cannot be retrieved in anyway.
// And because I don't want the user to just have a
// grid + sky and that's it, we do it ourselves then.
//
// We don't count the draw calls made by these when
// reporting rendering data.
static constexpr float LINE_VERTS[] = {
	0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, // +X Axis
	0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, // -X Axis
	0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, // +Y Axis
	0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, // -Y Axis
	0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, // +Z Axis
	0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f // -Z Axis
};
static constexpr uint8_t LINE_COLOURS[] = {
	246, 83, 101, 255, 246, 83, 101, 255, // +X Axis
	246, 83, 101, 255, 246, 83, 101, 255, // -X Axis
	139, 216, 67, 255, 139, 216, 67, 255, // +Y Axis
	139, 216, 67, 255, 139, 216, 67, 255, // -Y Axis
	57, 156, 237, 255, 57, 156, 237, 255, // +Z Axis
	57, 156, 237, 255, 57, 156, 237, 255 // -Z Axis
};

// 3D Gizmos configuration
static constexpr int BORDER_SEGMENTS = 64;
static constexpr float B_WIDTH = 0.028f; // Border width
static constexpr float T_WIDTH = 0.02f;
#endif

static GLuint _init_radiance_texture_gles1(int p_size, int p_mipmaps, String p_name) {
	if (!GLES1_CONFIG->support_cubemap) {
		return 0;
	}

	GLint prev_tex = 0;
	if (GLES1_CONFIG->support_state_queries) {
		glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP_OES, &prev_tex);
	}

	GLuint tex;
	glGenTextures(1, &tex);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_init_radiance_texture_gles1: glGenTextures");

	glBindTexture(GL_TEXTURE_CUBE_MAP, tex);

	int size = p_size;
	int total_size = 0;

	// Usually we would just fill-in with a `nullptr` buffer
	// for fast and loose set-up of cubemaps.
	// But the spec says that valid data must go in,
	// so we fill them in with 0s
	Vector<uint8_t> zero_buffer;
	zero_buffer.resize(p_size * p_size * 4);
	zero_buffer.fill(0);
	const uint8_t *zero_ptr = zero_buffer.ptr();

	for (int mip = 0; mip <= p_mipmaps; mip++) {
		for (int i = 0; i < MAX_SKY_PROCESSING_LAYERS; i++) {
			glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, mip, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero_ptr);
		}
		total_size += size * size * 4 * 6;
		size = MAX(1, size >> 1);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_init_radiance_texture_gles1: glTexImage2D");

	GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glBindTexture(GL_TEXTURE_CUBE_MAP, prev_tex);

	GLES1::Utilities::get_singleton()->texture_allocated_data(tex, total_size, p_name);

	return tex;
}

/* INITIALISATION */

void RasterizerSceneGLES1::initialize() {
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	GLES1::Config *config = GLES1::Config::get_singleton();
	cull_argument.set_page_pool(&cull_argument_pool);

	{
		String global_defines;
		global_defines += "#define MAX_GLOBAL_SHADER_UNIFORMS 256\n"; // TODO: this is arbitrary for now
		global_defines += "\n#define MAX_LIGHT_DATA_STRUCTS " + itos(config->max_renderable_lights) + "\n";
		global_defines += "\n#define MAX_DIRECTIONAL_LIGHT_DATA_STRUCTS " + itos(MAX_DIRECTIONAL_LIGHTS) + "\n";
		global_defines += "\n#define MAX_FORWARD_LIGHTS " + itos(config->max_lights_per_object) + "\n";
		global_defines += "\n#define MAX_ROUGHNESS_LOD " + itos(sky_globals.roughness_layers - 1) + ".0\n";
		global_defines += "\n#define MAX_FORWARD_LIGHTS " + itos(config->max_lights_per_object) + "\n";
		global_defines += "\n#define MAX_ROUGHNESS_LOD " + itos(sky_globals.roughness_layers - 1) + ".0\n";
		if (config->force_vertex_shading) {
			global_defines += "\n#define USE_VERTEX_LIGHTING\n";
		}
		if (!config->multi_bounce_occlusion) {
			global_defines += "\n#define MULTI_BOUNCE_OCCLUSION_DISABLED\n";
		}
		material_storage->shaders.scene_shader.initialize(global_defines);
		scene_globals.shader_default_version = material_storage->shaders.scene_shader.version_create();
		material_storage->shaders.scene_shader.version_bind_shader(scene_globals.shader_default_version, SceneShaderGLES1::MODE_COLOR);
	}

	{
		// Setup Lights
		config->max_renderable_lights = MIN(config->max_renderable_lights, 256);
		config->max_lights_per_object = MIN(config->max_lights_per_object, config->max_renderable_lights);

		scene_state.omni_lights = memnew_arr(LightData, config->max_renderable_lights);
		scene_state.omni_light_sort = memnew_arr(InstanceSort<GLES1::LightInstance>, config->max_renderable_lights);
		scene_state.spot_lights = memnew_arr(LightData, config->max_renderable_lights);
		scene_state.spot_light_sort = memnew_arr(InstanceSort<GLES1::LightInstance>, config->max_renderable_lights);
		scene_state.directional_lights = memnew_arr(DirectionalLightData, MAX_DIRECTIONAL_LIGHTS);

		scene_state.positional_shadows = memnew_arr(ShadowData, config->max_renderable_lights * 2);
		scene_state.directional_shadows = memnew_arr(DirectionalShadowData, MAX_DIRECTIONAL_LIGHTS);
	}

	{
		// Initialize Sky stuff
		sky_globals.roughness_layers = GLOBAL_GET("rendering/reflections/sky_reflections/roughness_layers");

		String global_defines;
		global_defines += "#define MAX_GLOBAL_SHADER_UNIFORMS 256\n"; // TODO: this is arbitrary for now
		global_defines += "\n#define MAX_DIRECTIONAL_LIGHT_DATA_STRUCTS " + itos(sky_globals.max_directional_lights) + "\n";
		material_storage->shaders.sky_shader.initialize(global_defines);
		sky_globals.shader_default_version = material_storage->shaders.sky_shader.version_create();
	}

	{
		sky_globals.default_shader = material_storage->shader_allocate();
		sky_globals.max_directional_lights = 4;
		sky_globals.directional_lights = memnew_arr(DirectionalLightData, sky_globals.max_directional_lights);
		ERR_FAIL_NULL(sky_globals.directional_lights);
		sky_globals.last_frame_directional_lights = memnew_arr(DirectionalLightData, sky_globals.max_directional_lights);
		if (unlikely(!sky_globals.last_frame_directional_lights)) {
			memdelete_arr(sky_globals.directional_lights);
			sky_globals.directional_lights = nullptr;
			ERR_FAIL_MSG("Out of memory in initialisation of RasterizerSceneGLES3");
		}
		sky_globals.last_frame_directional_light_count = sky_globals.max_directional_lights + 1;

		material_storage->shader_initialize(sky_globals.default_shader);

		material_storage->shader_set_code(sky_globals.default_shader, R"(
// Default sky shader.

shader_type sky;

void sky() {
	COLOR = vec3(0.0);
}
)");
		sky_globals.default_material = material_storage->material_allocate();
		material_storage->material_initialize(sky_globals.default_material);

		material_storage->material_set_shader(sky_globals.default_material, sky_globals.default_shader);
	}
	{
		sky_globals.fog_shader = material_storage->shader_allocate();
		material_storage->shader_initialize(sky_globals.fog_shader);

		material_storage->shader_set_code(sky_globals.fog_shader, R"(
// Default clear color sky shader.

shader_type sky;

uniform vec4 clear_color;

void sky() {
	COLOR = clear_color.rgb;
}
)");
		sky_globals.fog_material = material_storage->material_allocate();
		material_storage->material_initialize(sky_globals.fog_material);

		material_storage->material_set_shader(sky_globals.fog_material, sky_globals.fog_shader);
	}

	{
		sky_globals.screen_triangle = 0;
		sky_globals.fallback_sky_uvw_vbo = 0;

		if (GLES1_CONFIG->support_vbo) {
			glGenBuffers(1, &sky_globals.screen_triangle);
			glGenBuffers(1, &sky_globals.fallback_sky_uvw_vbo);
		}

		GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
		if (sky_globals.screen_triangle != 0) {
			const void *qv_ptr = (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) ? (const void *)QV_FALLBACK_X : (const void *)QV_FALLBACK;
			glBindBuffer(GL_ARRAY_BUFFER, sky_globals.screen_triangle);
			if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.screen_triangle, sizeof(float) * 12, qv_ptr, GL_STATIC_DRAW, "Sky screen quad", VRAM_DOMAIN_SCENE_PERSISTENT)) {
				glDeleteBuffers(1, &sky_globals.screen_triangle);
				sky_globals.screen_triangle = 0;
			}
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}

		if (sky_globals.fallback_sky_uvw_vbo != 0) {
			glBindBuffer(GL_ARRAY_BUFFER, sky_globals.fallback_sky_uvw_vbo);
			if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.fallback_sky_uvw_vbo, sizeof(float) * 12, nullptr, GL_DYNAMIC_DRAW, "Sky fallback UVW", VRAM_DOMAIN_SCENE_PERSISTENT)) {
				glDeleteBuffers(1, &sky_globals.fallback_sky_uvw_vbo);
				sky_globals.fallback_sky_uvw_vbo = 0;
			}
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}

		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::initialize: sky screen quad setup");
	}

	{
		// Pre-compute 16x16 geometry grid for Sky Radiance baking
		sky_globals.radiance_verts = memnew_arr(float, 6 * NUM_VERTICES * 2);
		sky_globals.radiance_uvw = memnew_arr(float, 6 * NUM_VERTICES * 3);
		sky_globals.radiance_colors = memnew_arr(uint8_t, 6 * NUM_VERTICES * 4);

		Projection cm;
		cm.set_perspective(90, 1, 0.01, 10.0);
		Projection correction;
		correction.set_depth_correction(true, true, false);
		cm = correction * cm;

		const Vector3 VIEW_NORMALS[6] = {
			Vector3(+1, 0, 0), Vector3(-1, 0, 0), Vector3(0, +1, 0),
			Vector3(0, -1, 0), Vector3(0, 0, +1), Vector3(0, 0, -1)
		};
		const Vector3 VIEW_UP[6] = {
			Vector3(0, -1, 0), Vector3(0, -1, 0), Vector3(0, 0, +1),
			Vector3(0, 0, -1), Vector3(0, -1, 0), Vector3(0, -1, 0)
		};

		int v_idx = 0;
		for (int i = 0; i < MAX_SKY_PROCESSING_LAYERS; i++) {
			Basis local_view = Basis::looking_at(VIEW_NORMALS[i], VIEW_UP[i]);
			for (int y = 0; y < GRID_SIZE; y++) {
				for (int x = 0; x < GRID_SIZE; x++) {
					float px0 = -1.0f + 2.0f * (x / static_cast<float>(GRID_SIZE));
					float py0 = -1.0f + 2.0f * (y / static_cast<float>(GRID_SIZE));
					float px1 = -1.0f + 2.0f * ((x + 1) / static_cast<float>(GRID_SIZE));
					float py1 = -1.0f + 2.0f * ((y + 1) / static_cast<float>(GRID_SIZE));

					Vector2 quad[6] = {
						Vector2(px0, py0), Vector2(px1, py0), Vector2(px0, py1),
						Vector2(px1, py0), Vector2(px1, py1), Vector2(px0, py1)
					};

					for (int v = 0; v < MAX_SKY_PROCESSING_LAYERS; v++) {
						sky_globals.radiance_verts[v_idx * 2 + 0] = quad[v].x;
						sky_globals.radiance_verts[v_idx * 2 + 1] = quad[v].y;

						Vector2 uv_interp = quad[v];
						uv_interp.y *= -1.0f; // sky_spec is 0, USE_INVERTED_Y is false in shader mapping

						Vector3 cube_normal;
						cube_normal.z = -1.0f;
						cube_normal.x = (uv_interp.x - cm.columns[2][0]) / cm.columns[0][0];
						cube_normal.y = (uv_interp.y - cm.columns[2][1]) / cm.columns[1][1];

						cube_normal = local_view.xform(cube_normal).normalized();

						sky_globals.radiance_uvw[v_idx * 3 + 0] = cube_normal.x;
						sky_globals.radiance_uvw[v_idx * 3 + 1] = cube_normal.y;
						sky_globals.radiance_uvw[v_idx * 3 + 2] = cube_normal.z;
						v_idx++;
					}
				}
			}
		}

		if (GLES1_CONFIG->support_vbo) {
			GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
			if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl) {
				LocalVector<GLES1::GLfixed_t> rv_x;
				rv_x.resize(6 * NUM_VERTICES * 2);
				for (int i = 0; i < 6 * NUM_VERTICES * 2; i++) {
					rv_x[i] = _gl_float_to_fixed16(sky_globals.radiance_verts[i]);
				}
				glGenBuffers(1, &sky_globals.radiance_verts_vbo);
				if (sky_globals.radiance_verts_vbo != 0) {
					glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_verts_vbo);
					if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.radiance_verts_vbo, 6 * NUM_VERTICES * 2 * sizeof(GLES1::GLfixed_t), rv_x.ptr(), GL_STATIC_DRAW, "Sky radiance verts", VRAM_DOMAIN_SCENE_PERSISTENT)) {
						glDeleteBuffers(1, &sky_globals.radiance_verts_vbo);
						sky_globals.radiance_verts_vbo = 0;
					}
				}

				LocalVector<GLES1::GLfixed_t> ruvw_x;
				ruvw_x.resize(6 * NUM_VERTICES * 3);
				for (int i = 0; i < 6 * NUM_VERTICES * 3; i++) {
					ruvw_x[i] = _gl_float_to_fixed16(sky_globals.radiance_uvw[i]);
				}
				glGenBuffers(1, &sky_globals.radiance_uvw_vbo);
				if (sky_globals.radiance_uvw_vbo != 0) {
					glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_uvw_vbo);
					if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.radiance_uvw_vbo, 6 * NUM_VERTICES * 3 * sizeof(GLES1::GLfixed_t), ruvw_x.ptr(), GL_STATIC_DRAW, "Sky radiance UVW", VRAM_DOMAIN_SCENE_PERSISTENT)) {
						glDeleteBuffers(1, &sky_globals.radiance_uvw_vbo);
						sky_globals.radiance_uvw_vbo = 0;
					}
				}
			} else {
				glGenBuffers(1, &sky_globals.radiance_verts_vbo);
				if (sky_globals.radiance_verts_vbo != 0) {
					glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_verts_vbo);
					if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.radiance_verts_vbo, 6 * NUM_VERTICES * 2 * sizeof(float), sky_globals.radiance_verts, GL_STATIC_DRAW, "Sky radiance verts", VRAM_DOMAIN_SCENE_PERSISTENT)) {
						glDeleteBuffers(1, &sky_globals.radiance_verts_vbo);
						sky_globals.radiance_verts_vbo = 0;
					}
				}

				glGenBuffers(1, &sky_globals.radiance_uvw_vbo);
				if (sky_globals.radiance_uvw_vbo != 0) {
					glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_uvw_vbo);
					if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.radiance_uvw_vbo, 6 * NUM_VERTICES * 3 * sizeof(float), sky_globals.radiance_uvw, GL_STATIC_DRAW, "Sky radiance UVW", VRAM_DOMAIN_SCENE_PERSISTENT)) {
						glDeleteBuffers(1, &sky_globals.radiance_uvw_vbo);
						sky_globals.radiance_uvw_vbo = 0;
					}
				}
			}

			glGenBuffers(1, &sky_globals.radiance_colors_vbo);
			if (sky_globals.radiance_colors_vbo != 0) {
				glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_colors_vbo);
				if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.radiance_colors_vbo, 6 * NUM_VERTICES * 4 * sizeof(uint8_t), nullptr, GL_DYNAMIC_DRAW, "Sky radiance colors", VRAM_DOMAIN_SCENE_PERSISTENT)) {
					glDeleteBuffers(1, &sky_globals.radiance_colors_vbo);
					sky_globals.radiance_colors_vbo = 0;
				}
			}
			glBindBuffer(GL_ARRAY_BUFFER, 0);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::initialize: radiance VBO cache setup");
	}

	{
		// Pre-compute equirectangular latitude-longitude sphere for PanoramaSkyMaterial.
		// Seam vertices are duplicated (u = 0.0 and u = 1.0) so GL_CLAMP_TO_EDGE wraps cleanly
		// on hardware without NPOT repeat support.
		constexpr uint32_t PANO_RINGS = 24;
		constexpr uint32_t PANO_SEGMENTS = 48;
		constexpr uint32_t PANO_VERTS = (PANO_RINGS + 1) * (PANO_SEGMENTS + 1);
		constexpr uint32_t PANO_INDICES = PANO_RINGS * PANO_SEGMENTS * 6;

		sky_globals.panorama_vertex_count = PANO_VERTS;
		sky_globals.panorama_index_count = PANO_INDICES;
		sky_globals.panorama_verts = memnew_arr(float, PANO_VERTS * 3);
		sky_globals.panorama_uvs = memnew_arr(float, PANO_VERTS * 2);
		sky_globals.panorama_indices = memnew_arr(uint16_t, PANO_INDICES);

		uint32_t v_idx = 0;
		for (uint32_t r = 0; r <= PANO_RINGS; r++) {
			const float v = static_cast<float>(r) / static_cast<float>(PANO_RINGS);
			const float theta = v * static_cast<float>(Math_PI);
			const float sin_theta = Math::sin(theta);
			const float cos_theta = Math::cos(theta);

			for (uint32_t s = 0; s <= PANO_SEGMENTS; s++) {
				const float u = static_cast<float>(s) / static_cast<float>(PANO_SEGMENTS);
				const float phi = u * static_cast<float>(Math_TAU);

				// Match sky.glsl SKY_COORDS: atan(cube_normal.x, -cube_normal.z), acos(cube_normal.y).
				sky_globals.panorama_verts[v_idx * 3 + 0] = sin_theta * Math::sin(phi);
				sky_globals.panorama_verts[v_idx * 3 + 1] = cos_theta;
				sky_globals.panorama_verts[v_idx * 3 + 2] = -sin_theta * Math::cos(phi);

				sky_globals.panorama_uvs[v_idx * 2 + 0] = u;
				sky_globals.panorama_uvs[v_idx * 2 + 1] = v;
				v_idx++;
			}
		}

		uint32_t i_idx = 0;
		for (uint32_t r = 0; r < PANO_RINGS; r++) {
			for (uint32_t s = 0; s < PANO_SEGMENTS; s++) {
				const uint16_t i0 = static_cast<uint16_t>(r * (PANO_SEGMENTS + 1) + s);
				const uint16_t i1 = static_cast<uint16_t>(i0 + 1);
				const uint16_t i2 = static_cast<uint16_t>((r + 1) * (PANO_SEGMENTS + 1) + s);
				const uint16_t i3 = static_cast<uint16_t>(i2 + 1);

				sky_globals.panorama_indices[i_idx++] = i0;
				sky_globals.panorama_indices[i_idx++] = i2;
				sky_globals.panorama_indices[i_idx++] = i1;

				sky_globals.panorama_indices[i_idx++] = i1;
				sky_globals.panorama_indices[i_idx++] = i2;
				sky_globals.panorama_indices[i_idx++] = i3;
			}
		}

		if (RasterizerGLES1::is_cl()) {
			sky_globals.panorama_verts_x = memnew_arr(GLES1::GLfixed_t, PANO_VERTS * 3);
			for (uint32_t k = 0; k < PANO_VERTS * 3; k++) {
				sky_globals.panorama_verts_x[k] = _gl_float_to_fixed16(sky_globals.panorama_verts[k]);
			}
			sky_globals.panorama_uvs_x = memnew_arr(GLES1::GLfixed_t, PANO_VERTS * 2);
			for (uint32_t k = 0; k < PANO_VERTS * 2; k++) {
				sky_globals.panorama_uvs_x[k] = _gl_float_to_fixed16(sky_globals.panorama_uvs[k]);
			}
		}

		if (GLES1_CONFIG->support_vbo) {
			GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
			const void *verts_src = RasterizerGLES1::is_cl() ? static_cast<const void *>(sky_globals.panorama_verts_x) : static_cast<const void *>(sky_globals.panorama_verts);
			const void *uvs_src = RasterizerGLES1::is_cl() ? static_cast<const void *>(sky_globals.panorama_uvs_x) : static_cast<const void *>(sky_globals.panorama_uvs);
			const uint32_t vert_bytes = PANO_VERTS * 3 * (RasterizerGLES1::is_cl() ? sizeof(GLES1::GLfixed_t) : sizeof(float));
			const uint32_t uv_bytes = PANO_VERTS * 2 * (RasterizerGLES1::is_cl() ? sizeof(GLES1::GLfixed_t) : sizeof(float));
			const uint32_t idx_bytes = PANO_INDICES * sizeof(uint16_t);

			glGenBuffers(1, &sky_globals.panorama_verts_vbo);
			if (sky_globals.panorama_verts_vbo != 0) {
				glBindBuffer(GL_ARRAY_BUFFER, sky_globals.panorama_verts_vbo);
				if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.panorama_verts_vbo, vert_bytes, verts_src, GL_STATIC_DRAW, "Sky panorama verts", VRAM_DOMAIN_SCENE_PERSISTENT)) {
					glDeleteBuffers(1, &sky_globals.panorama_verts_vbo);
					sky_globals.panorama_verts_vbo = 0;
				}
			}

			glGenBuffers(1, &sky_globals.panorama_uvs_vbo);
			if (sky_globals.panorama_uvs_vbo != 0) {
				glBindBuffer(GL_ARRAY_BUFFER, sky_globals.panorama_uvs_vbo);
				if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, sky_globals.panorama_uvs_vbo, uv_bytes, uvs_src, GL_STATIC_DRAW, "Sky panorama UVs", VRAM_DOMAIN_SCENE_PERSISTENT)) {
					glDeleteBuffers(1, &sky_globals.panorama_uvs_vbo);
					sky_globals.panorama_uvs_vbo = 0;
				}
			}

			glGenBuffers(1, &sky_globals.panorama_indices_ibo);
			if (sky_globals.panorama_indices_ibo != 0) {
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sky_globals.panorama_indices_ibo);
				if (!utils->buffer_allocate_data(GL_ELEMENT_ARRAY_BUFFER, sky_globals.panorama_indices_ibo, idx_bytes, sky_globals.panorama_indices, GL_STATIC_DRAW, "Sky panorama indices", VRAM_DOMAIN_SCENE_PERSISTENT)) {
					glDeleteBuffers(1, &sky_globals.panorama_indices_ibo);
					sky_globals.panorama_indices_ibo = 0;
				}
			}

			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::initialize: panorama sky dome setup");
	}

	{
		// Default 3D material and shader
		scene_globals.default_shader = material_storage->shader_allocate();
		material_storage->shader_initialize(scene_globals.default_shader);
		material_storage->shader_set_code(scene_globals.default_shader, R"(
// Default 3D material shader (Classic).

shader_type spatial;

void vertex() {
	ROUGHNESS = 0.8;
}

void fragment() {
	ALBEDO = vec3(0.6);
	ROUGHNESS = 0.8;
	METALLIC = 0.2;
}
)");
		scene_globals.default_material = material_storage->material_allocate();
		material_storage->material_initialize(scene_globals.default_material);
		material_storage->material_set_shader(scene_globals.default_material, scene_globals.default_shader);
		default_material_data_ptr = static_cast<GLES1::SceneMaterialData *>(material_storage->material_get_data(scene_globals.default_material, RS::SHADER_SPATIAL));
	}

	{
		// Overdraw material and shader
		scene_globals.overdraw_shader = material_storage->shader_allocate();
		material_storage->shader_initialize(scene_globals.overdraw_shader);
		material_storage->shader_set_code(scene_globals.overdraw_shader, R"(
// 3D editor Overdraw debug draw mode shader (Classic).

shader_type spatial;

render_mode blend_add, unshaded, fog_disabled;

void fragment() {
	ALBEDO = vec3(0.4, 0.8, 0.8);
	ALPHA = 0.2;
}
)");
		scene_globals.overdraw_material = material_storage->material_allocate();
		material_storage->material_initialize(scene_globals.overdraw_material);
		material_storage->material_set_shader(scene_globals.overdraw_material, scene_globals.overdraw_shader);
		overdraw_material_data_ptr = static_cast<GLES1::SceneMaterialData *>(material_storage->material_get_data(scene_globals.overdraw_material, RS::SHADER_SPATIAL));
	}

#ifdef TOOLS_ENABLED
	// Here we prekabe and peform the math required for some
	// of the editor's visuals once and upload to VRAM (when possible)
	// for performance.

	// Precalcuate the trigonometric overhead of the 3D gizmos

	rotate_gizmo_border_verts = memnew_arr(float, (BORDER_SEGMENTS + 1) * 3);
	for (int k = 0; k <= BORDER_SEGMENTS; k++) {
		float angle = (Math_TAU) * (k / static_cast<float>(BORDER_SEGMENTS));
		rotate_gizmo_border_verts[k * 3 + 0] = Math::cos(angle);
		rotate_gizmo_border_verts[k * 3 + 1] = Math::sin(angle);
		rotate_gizmo_border_verts[k * 3 + 2] = 0.0f;
	}

	// For the coloured rings, we only cache P0 and T0.
	rotate_gizmo_ring_verts = memnew_arr(float, (BORDER_SEGMENTS + 1) * 6);
	for (int k = 0; k <= BORDER_SEGMENTS; k++) {
		float angle = -(Math_PI * 0.55f) + (Math_PI * 1.1f) * (k / static_cast<float>(BORDER_SEGMENTS));
		rotate_gizmo_ring_verts[k * 6 + 0] = Math::cos(angle);
		rotate_gizmo_ring_verts[k * 6 + 1] = Math::sin(angle);
		rotate_gizmo_ring_verts[k * 6 + 2] = 0.0f;
		rotate_gizmo_ring_verts[k * 6 + 3] = -Math::sin(angle);
		rotate_gizmo_ring_verts[k * 6 + 4] = Math::cos(angle);
		rotate_gizmo_ring_verts[k * 6 + 5] = 0.0f;
	}
#endif

	{
		// Generate 1D Z-Bound mask texture (as 1x256 2D texture) for shadows
		glGenTextures(1, &scene_state.z_bound_texture);
		glBindTexture(GL_TEXTURE_2D, scene_state.z_bound_texture);

		uint8_t z_bound_data[256 * 4] = {};
		for (int i = 0; i < 256; i++) {
			uint8_t val = (i == 0) ? 0 : 255;
			z_bound_data[i * 4 + 0] = val; // R
			z_bound_data[i * 4 + 1] = val; // G
			z_bound_data[i * 4 + 2] = val; // B
			z_bound_data[i * 4 + 3] = 255; // A
		}

		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, z_bound_data);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glBindTexture(GL_TEXTURE_2D, 0);
		GLES1::Utilities::get_singleton()->texture_allocated_data(scene_state.z_bound_texture, 256 * 4, "Z-bound shadow gradient", VRAM_DOMAIN_SCENE_PERSISTENT);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::initialize: setup z-bound gradient");
	}

	// Initialize shared procedural LUTs and normalization cubemap for projective positional lighting.
	_init_projective_light_luts();

	// MultiMesh may read from color when color is disabled, so make sure that the color defaults to white instead of black.
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);

	// Prevent affine interpolation artifacts.
	// Varying parameters are often interpolated in
	// screen space rather than perspective space.
	// This will cause issues which is why we set this up.
	glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_NICEST);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::initialize: glHint GL_PERSPECTIVE_CORRECTION_HINT");
}

RenderGeometryInstance *RasterizerSceneGLES1::geometry_instance_create(RID p_base) {
	RS::InstanceType type = RSG::utilities->get_base_type(p_base);
	ERR_FAIL_COND_V(!((1 << type) & RS::INSTANCE_GEOMETRY_MASK), nullptr);

	GeometryInstanceGLES1 *ginstance = geometry_instance_alloc.alloc();
	ginstance->data = memnew(GeometryInstanceGLES1::Data);

	ERR_FAIL_NULL_V(ginstance->data, nullptr);

	ginstance->data->base = p_base;
	ginstance->data->base_type = type;
	ginstance->data->dependency_tracker.userdata = ginstance;
	ginstance->data->dependency_tracker.changed_callback = _geometry_instance_dependency_changed;
	ginstance->data->dependency_tracker.deleted_callback = _geometry_instance_dependency_deleted;

	ginstance->_mark_dirty();

	return ginstance;
}

uint32_t RasterizerSceneGLES1::geometry_instance_get_pair_mask() {
	return ((1 << RS::INSTANCE_LIGHT) | (1 << RS::INSTANCE_REFLECTION_PROBE));
}

void RasterizerSceneGLES1::GeometryInstanceGLES1::pair_light_instances(const RID *p_light_instances, uint32_t p_light_instance_count) {
	paired_omni_light_count = 0;
	paired_spot_light_count = 0;
	paired_omni_lights.clear();
	paired_spot_lights.clear();

	for (uint32_t i = 0; i < p_light_instance_count; i++) {
		RS::LightType type = GLES1::LightStorage::get_singleton()->light_instance_get_type(p_light_instances[i]);
		switch (type) {
			case RS::LIGHT_OMNI: {
				if (paired_omni_light_count < (uint32_t)GLES1_CONFIG->max_lights_per_object) {
					paired_omni_lights.push_back(p_light_instances[i]);
					paired_omni_light_count++;
				}
			} break;
			case RS::LIGHT_SPOT: {
				if (paired_spot_light_count < (uint32_t)GLES1_CONFIG->max_lights_per_object) {
					paired_spot_lights.push_back(p_light_instances[i]);
					paired_spot_light_count++;
				}
			} break;
			default:
				break;
		}
	}
}

void RasterizerSceneGLES1::GeometryInstanceGLES1::pair_reflection_probe_instances(const RID *p_reflection_probe_instances, uint32_t p_reflection_probe_instance_count) {

}

void RasterizerSceneGLES1::GeometryInstanceGLES1::_clear_surface_caches() {
	RasterizerSceneGLES1 *scene = RasterizerSceneGLES1::get_singleton();
	GeometryInstanceSurface *surf = surface_caches;
	while (surf) {
		GeometryInstanceSurface *next = surf->next;
		scene->_remove_cached_surface(surf);
		scene->geometry_instance_surface_alloc.free(surf);
		surf = next;
	}
	surface_caches = nullptr;
}

void RasterizerSceneGLES1::geometry_instance_free(RenderGeometryInstance *p_geometry_instance) {
	GeometryInstanceGLES1 *ginstance = static_cast<GeometryInstanceGLES1 *>(p_geometry_instance);
	ERR_FAIL_NULL(ginstance);
	ginstance->_clear_surface_caches();
	memdelete(ginstance->data);
	geometry_instance_alloc.free(ginstance);
}

void RasterizerSceneGLES1::GeometryInstanceGLES1::_mark_dirty() {
	if (dirty_list_element.in_list()) {
		return;
	}

	_clear_surface_caches();

	RasterizerSceneGLES1::get_singleton()->geometry_instance_dirty_list.add(&dirty_list_element);
}

void RasterizerSceneGLES1::GeometryInstanceGLES1::set_use_lightmap(RID p_lightmap_instance, const Rect2 &p_lightmap_uv_scale, int p_lightmap_slice_index) {

}

void RasterizerSceneGLES1::GeometryInstanceGLES1::set_lightmap_capture(const Color *p_sh9) {

}

RasterizerSceneGLES1::MultiMeshInstanceData RasterizerSceneGLES1::_get_multimesh_data(const GeometryInstanceSurface *p_surface) {
	MultiMeshInstanceData mm;
	if (p_surface->owner && p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH) {
		GLES1::MultiMesh *multimesh = GLES1::MeshStorage::get_singleton()->get_multimesh(p_surface->owner->data->base);
		if (multimesh) {
			mm.data = multimesh->data_cache.ptr();
			mm.stride = multimesh->stride_cache;
			mm.color_offset = multimesh->color_offset_cache;
			mm.uses_colors = multimesh->uses_colors;
			mm.format = multimesh->xform_format;
		}
	}
	return mm;
}

void RasterizerSceneGLES1::_update_dirty_geometry_instances() {
	while (geometry_instance_dirty_list.first()) {
		_geometry_instance_update(geometry_instance_dirty_list.first()->self());
	}
}

void RasterizerSceneGLES1::_remove_cached_surface(GeometryInstanceSurface *p_surface) {
	p_surface->baked_world_cache.clear();
	p_surface->baked_tangent_cache.clear();
	p_surface->cached_transform_hash = 0;
	p_surface->prev_frame_transform_hash = 0;
	p_surface->last_transform_frame = 0;
	p_surface->is_dynamic_frame = false;

	if (p_surface->gizmo_cached) {
		GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
		if (p_surface->gizmo_vertex_buffer != 0) {
			if (utils->has_buffer_data(p_surface->gizmo_vertex_buffer)) {
				utils->buffer_free_data(p_surface->gizmo_vertex_buffer);
			} else {
				glDeleteBuffers(1, &p_surface->gizmo_vertex_buffer);
			}
			p_surface->gizmo_vertex_buffer = 0;
		}
		if (p_surface->gizmo_color_buffer != 0) {
			if (utils->has_buffer_data(p_surface->gizmo_color_buffer)) {
				utils->buffer_free_data(p_surface->gizmo_color_buffer);
			} else {
				glDeleteBuffers(1, &p_surface->gizmo_color_buffer);
			}
			p_surface->gizmo_color_buffer = 0;
		}
		if (p_surface->gizmo_uv_buffer != 0) {
			if (utils->has_buffer_data(p_surface->gizmo_uv_buffer)) {
				utils->buffer_free_data(p_surface->gizmo_uv_buffer);
			} else {
				glDeleteBuffers(1, &p_surface->gizmo_uv_buffer);
			}
			p_surface->gizmo_uv_buffer = 0;
		}
		if (p_surface->gizmo_index_buffer != 0) {
			if (utils->has_buffer_data(p_surface->gizmo_index_buffer)) {
				utils->buffer_free_data(p_surface->gizmo_index_buffer);
			} else {
				glDeleteBuffers(1, &p_surface->gizmo_index_buffer);
			}
			p_surface->gizmo_index_buffer = 0;
		}
		if (p_surface->gizmo_vertex_array) {
			memdelete_arr(p_surface->gizmo_vertex_array);
			p_surface->gizmo_vertex_array = nullptr;
		}
		if (p_surface->gizmo_index_array) {
			memdelete_arr(p_surface->gizmo_index_array);
			p_surface->gizmo_index_array = nullptr;
		}
	}
}

void RasterizerSceneGLES1::_geometry_instance_dependency_changed(Dependency::DependencyChangedNotification p_notification, DependencyTracker *p_tracker) {
	switch (p_notification) {
		case Dependency::DEPENDENCY_CHANGED_MATERIAL:
		case Dependency::DEPENDENCY_CHANGED_MESH:
		case Dependency::DEPENDENCY_CHANGED_PARTICLES:
		case Dependency::DEPENDENCY_CHANGED_MULTIMESH:
		case Dependency::DEPENDENCY_CHANGED_SKELETON_DATA: {
			static_cast<RenderGeometryInstance *>(p_tracker->userdata)->_mark_dirty();
			static_cast<GeometryInstanceGLES1 *>(p_tracker->userdata)->data->dirty_dependencies = true;
		} break;
		case Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES: {
			GeometryInstanceGLES1 *ginstance = static_cast<GeometryInstanceGLES1 *>(p_tracker->userdata);
			if (ginstance->data->base_type == RS::INSTANCE_MULTIMESH) {
				ginstance->instance_count = GLES1::MeshStorage::get_singleton()->multimesh_get_instances_to_draw(ginstance->data->base);
			}
		} break;
		default: {
			//rest of notifications of no interest
		} break;
	}
}

void RasterizerSceneGLES1::_geometry_instance_dependency_deleted(const RID &p_dependency, DependencyTracker *p_tracker) {
	static_cast<RenderGeometryInstance *>(p_tracker->userdata)->_mark_dirty();
	static_cast<GeometryInstanceGLES1 *>(p_tracker->userdata)->data->dirty_dependencies = true;
}

void RasterizerSceneGLES1::_geometry_instance_add_surface_with_material(GeometryInstanceGLES1 *ginstance, uint32_t p_surface, GLES1::SceneMaterialData *p_material, uint32_t p_material_id, uint32_t p_shader_id, RID p_mesh) {
	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();

	bool has_read_screen_alpha = p_material->shader_data->uses_screen_texture || p_material->shader_data->uses_depth_texture || p_material->shader_data->uses_normal_texture;
	bool has_base_alpha = ((p_material->shader_data->uses_alpha && !p_material->shader_data->uses_alpha_clip) || has_read_screen_alpha);
	bool has_blend_alpha = p_material->shader_data->uses_blend_alpha;
	bool has_alpha = has_base_alpha || has_blend_alpha;

	uint32_t flags = 0;

	if (p_material->shader_data->uses_screen_texture) {
		flags |= GeometryInstanceSurface::FLAG_USES_SCREEN_TEXTURE;
	}
	if (p_material->shader_data->uses_depth_texture) {
		flags |= GeometryInstanceSurface::FLAG_USES_DEPTH_TEXTURE;
	}
	if (p_material->shader_data->uses_normal_texture) {
		flags |= GeometryInstanceSurface::FLAG_USES_NORMAL_TEXTURE;
	}
	if (ginstance->data->cast_double_sided_shadows) {
		flags |= GeometryInstanceSurface::FLAG_USES_DOUBLE_SIDED_SHADOWS;
	}

	if (
		has_alpha ||
		has_read_screen_alpha ||
		p_material->shader_data->depth_draw == GLES1::SceneShaderData::DEPTH_DRAW_DISABLED ||
		p_material->shader_data->depth_test == GLES1::SceneShaderData::DEPTH_TEST_DISABLED
	) {
		flags |= GeometryInstanceSurface::FLAG_PASS_ALPHA;

		bool is_depth_disabled = (
			p_material->shader_data->depth_draw == GLES1::SceneShaderData::DEPTH_DRAW_DISABLED ||
			p_material->shader_data->depth_test == GLES1::SceneShaderData::DEPTH_TEST_DISABLED
		);

		if (p_material->shader_data->uses_depth_prepass_alpha && !is_depth_disabled) {
			flags |= GeometryInstanceSurface::FLAG_PASS_DEPTH;
			flags |= GeometryInstanceSurface::FLAG_PASS_OPAQUE;
			flags |= GeometryInstanceSurface::FLAG_PASS_SHADOW;
		}
	} else {
		flags |= GeometryInstanceSurface::FLAG_PASS_OPAQUE;
		flags |= GeometryInstanceSurface::FLAG_PASS_DEPTH;
		flags |= GeometryInstanceSurface::FLAG_PASS_SHADOW;
	}

	GLES1::SceneMaterialData *material_shadow = nullptr;
	void *surface_shadow = nullptr;
	if (!p_material->shader_data->uses_particle_trails && !p_material->shader_data->writes_modelview_or_projection && !p_material->shader_data->uses_vertex && !p_material->shader_data->uses_discard && !p_material->shader_data->uses_depth_prepass_alpha && !p_material->shader_data->uses_alpha_clip && !p_material->shader_data->uses_world_coordinates && !p_material->shader_data->wireframe) {
		flags |= GeometryInstanceSurface::FLAG_USES_SHARED_SHADOW_MATERIAL;
		material_shadow = static_cast<GLES1::SceneMaterialData *>(GLES1::MaterialStorage::get_singleton()->material_get_data(scene_globals.default_material, RS::SHADER_SPATIAL));

		RID shadow_mesh = mesh_storage->mesh_get_shadow_mesh(p_mesh);
		if (shadow_mesh.is_valid()) {
			surface_shadow = mesh_storage->mesh_get_surface(shadow_mesh, p_surface);
		}
	} else {
		material_shadow = p_material;
	}

	GeometryInstanceSurface *surf = geometry_instance_surface_alloc.alloc();

	surf->flags = flags;
	surf->shader = p_material->shader_data;
	surf->material = p_material;
	surf->surface = mesh_storage->mesh_get_surface(p_mesh, p_surface);
	surf->primitive = mesh_storage->mesh_surface_get_primitive(surf->surface);
	surf->surface_index = p_surface;

	if (ginstance->data->dirty_dependencies) {
		RSG::utilities->base_update_dependency(p_mesh, &ginstance->data->dependency_tracker);
	}

	surf->shader_shadow = material_shadow->shader_data;
	surf->material_shadow = material_shadow;
	surf->surface_shadow = surface_shadow ? surface_shadow : surf->surface;

	Array arrays = mesh_storage->mesh_surface_get_arrays(p_mesh, p_surface);
	if (!arrays.is_empty()) {
		surf->vertex_cache = arrays[RS::ARRAY_VERTEX];
		surf->normal_cache = arrays[RS::ARRAY_NORMAL];
		surf->tangent_cache = arrays[RS::ARRAY_TANGENT];
		surf->uv_cache = arrays[RS::ARRAY_TEX_UV];
		surf->uv2_cache = arrays[RS::ARRAY_TEX_UV2];
		surf->color_cache = arrays[RS::ARRAY_COLOR];
		surf->index_cache = arrays[RS::ARRAY_INDEX];
		surf->index_count = surf->index_cache.size() > 0 ? surf->index_cache.size() : surf->vertex_cache.size();
	} else {
		surf->index_count = 0;
	}

	surf->baked_world_cache.clear();
	surf->baked_tangent_cache.clear();
	surf->cached_transform_hash = 0;
	surf->prev_frame_transform_hash = 0;
	surf->last_transform_frame = 0;
	surf->is_dynamic_frame = false;

	surf->owner = ginstance;
	surf->next = ginstance->surface_caches;
	ginstance->surface_caches = surf;

	surf->sort.sort_key1 = 0;
	surf->sort.sort_key2 = 0;
	surf->sort.surface_index = p_surface;
	surf->sort.material_id_low = p_material_id & 0x0000FFFF;
	surf->sort.material_id_hi = p_material_id >> 16;
	surf->sort.shader_id = p_shader_id;
	surf->sort.geometry_id = p_mesh.get_local_index();
	surf->sort.priority = p_material->priority;
}

void RasterizerSceneGLES1::_geometry_instance_add_surface_with_material_chain(GeometryInstanceGLES1 *ginstance, uint32_t p_surface, GLES1::SceneMaterialData *p_material_data, RID p_mat_src, RID p_mesh) {
	GLES1::SceneMaterialData *material_data = p_material_data;
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();

	_geometry_instance_add_surface_with_material(ginstance, p_surface, material_data, p_mat_src.get_local_index(), material_storage->material_get_shader_id(p_mat_src), p_mesh);

	while (material_data->next_pass.is_valid()) {
		RID next_pass = material_data->next_pass;
		material_data = static_cast<GLES1::SceneMaterialData *>(material_storage->material_get_data(next_pass, RS::SHADER_SPATIAL));
		if (!material_data || !material_data->shader_data->valid) {
			break;
		}
		if (ginstance->data->dirty_dependencies) {
			material_storage->material_update_dependency(next_pass, &ginstance->data->dependency_tracker);
		}
		_geometry_instance_add_surface_with_material(ginstance, p_surface, material_data, next_pass.get_local_index(), material_storage->material_get_shader_id(next_pass), p_mesh);
	}
}

void RasterizerSceneGLES1::_geometry_instance_add_surface(GeometryInstanceGLES1 *ginstance, uint32_t p_surface, RID p_material, RID p_mesh) {
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	RID m_src = ginstance->data->material_override.is_valid() ? ginstance->data->material_override : p_material;
	GLES1::SceneMaterialData *material_data = nullptr;

	if (m_src.is_valid()) {
		material_data = static_cast<GLES1::SceneMaterialData *>(material_storage->material_get_data(m_src, RS::SHADER_SPATIAL));
		if (!material_data || !material_data->shader_data->valid) {
			material_data = nullptr;
		}
	}

	if (material_data) {
		if (ginstance->data->dirty_dependencies) {
			material_storage->material_update_dependency(m_src, &ginstance->data->dependency_tracker);
		}
	} else {
		material_data = static_cast<GLES1::SceneMaterialData *>(material_storage->material_get_data(scene_globals.default_material, RS::SHADER_SPATIAL));
		m_src = scene_globals.default_material;
	}

	ERR_FAIL_NULL(material_data);

	_geometry_instance_add_surface_with_material_chain(ginstance, p_surface, material_data, m_src, p_mesh);

	if (ginstance->data->material_overlay.is_valid()) {
		m_src = ginstance->data->material_overlay;

		material_data = static_cast<GLES1::SceneMaterialData *>(material_storage->material_get_data(m_src, RS::SHADER_SPATIAL));
		if (material_data && material_data->shader_data->valid) {
			if (ginstance->data->dirty_dependencies) {
				material_storage->material_update_dependency(m_src, &ginstance->data->dependency_tracker);
			}

			_geometry_instance_add_surface_with_material_chain(ginstance, p_surface, material_data, m_src, p_mesh);
		}
	}
}

void RasterizerSceneGLES1::_geometry_instance_update(RenderGeometryInstance *p_geometry_instance) {
	GeometryInstanceGLES1 *ginstance = static_cast<GeometryInstanceGLES1 *>(p_geometry_instance);
	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();
	GLES1::ParticlesStorage *particles_storage = GLES1::ParticlesStorage::get_singleton();

	if (ginstance->data->dirty_dependencies) {
		ginstance->data->dependency_tracker.update_begin();
	}

	switch (ginstance->data->base_type) {
		case RS::INSTANCE_MESH: {
			const RID *materials = nullptr;
			uint32_t surface_count;
			RID mesh = ginstance->data->base;

			materials = mesh_storage->mesh_get_surface_count_and_materials(mesh, surface_count);
			if (materials) {
				const RID *inst_materials = ginstance->data->surface_materials.ptr();
				uint32_t surf_mat_count = ginstance->data->surface_materials.size();

				for (uint32_t j = 0; j < surface_count; j++) {
					RID material = (j < surf_mat_count && inst_materials[j].is_valid()) ? inst_materials[j] : materials[j];
					_geometry_instance_add_surface(ginstance, j, material, mesh);
				}
			}
			ginstance->instance_count = -1;
		} break;
		case RS::INSTANCE_MULTIMESH: {
			RID mesh = mesh_storage->multimesh_get_mesh(ginstance->data->base);
			if (mesh.is_valid()) {
				const RID *materials = nullptr;
				uint32_t surface_count;

				materials = mesh_storage->mesh_get_surface_count_and_materials(mesh, surface_count);
				if (materials) {
					for (uint32_t j = 0; j < surface_count; j++) {
						_geometry_instance_add_surface(ginstance, j, materials[j], mesh);
					}
				}
				ginstance->instance_count = mesh_storage->multimesh_get_instances_to_draw(ginstance->data->base);
			}
		} break;
		case RS::INSTANCE_PARTICLES: {
			int draw_passes = particles_storage->particles_get_draw_passes(ginstance->data->base);
			for (int j = 0; j < draw_passes; j++) {
				RID mesh = particles_storage->particles_get_draw_pass_mesh(ginstance->data->base, j);
				if (!mesh.is_valid()) {
					continue;
				}
				const RID *materials = nullptr;
				uint32_t surface_count;
				materials = mesh_storage->mesh_get_surface_count_and_materials(mesh, surface_count);
				if (materials) {
					for (uint32_t k = 0; k < surface_count; k++) {
						_geometry_instance_add_surface(ginstance, k, materials[k], mesh);
					}
				}
			}
			ginstance->instance_count = particles_storage->particles_get_amount(ginstance->data->base);
		} break;
		default: {
		}
	}

	// Particles in world space compute their transforms relative to world origin,
	// while local-coord particles require the emitter's transform cache.
	if (ginstance->data->base_type == RS::INSTANCE_PARTICLES) {
		ginstance->store_transform_cache = particles_storage->particles_is_using_local_coords(ginstance->data->base);
	} else {
		ginstance->store_transform_cache = true;
	}

	if (ginstance->data->dirty_dependencies) {
		ginstance->data->dependency_tracker.update_end();
		ginstance->data->dirty_dependencies = false;
	}

	ginstance->dirty_list_element.remove_from_list();
}

/* SKY API */

void RasterizerSceneGLES1::_free_sky_data(Sky *p_sky) {
	if (p_sky->radiance != 0) {
		GLES1::Utilities::get_singleton()->texture_free_data(p_sky->radiance);
		p_sky->radiance = 0;
		GLES1::Utilities::get_singleton()->texture_free_data(p_sky->raw_radiance);
		p_sky->raw_radiance = 0;
		if (GLES1_CONFIG->support_fbo) {
			glDeleteFramebuffersOES(1, &p_sky->radiance_framebuffer);
		}
		p_sky->radiance_framebuffer = 0;
		if (GLES1_CONFIG->support_vbo && p_sky->sky_uvw_vbo != 0) {
			GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
			if (utils->has_buffer_data(p_sky->sky_uvw_vbo)) {
				utils->buffer_free_data(p_sky->sky_uvw_vbo);
			} else {
				glDeleteBuffers(1, &p_sky->sky_uvw_vbo);
			}
			p_sky->sky_uvw_vbo = 0;
		}
	}
	if (p_sky->sun_tex_id != 0) {
		GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
		if (p_sky->sun_tex_context_generation == GLES1_CONFIG->context_generation) {
			if (utils->has_texture_data(p_sky->sun_tex_id)) {
				utils->texture_free_data(p_sky->sun_tex_id);
			} else {
				glDeleteTextures(1, &p_sky->sun_tex_id);
			}
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_free_sky_data: glDeleteTextures sun_tex_id");
		} else {
			utils->texture_forget_data(p_sky->sun_tex_id);
		}
		p_sky->sun_tex_id = 0;
		p_sky->baked_sun_angle_max = -1.0f;
		p_sky->baked_sun_curve = -1.0f;
		p_sky->baked_sun_size = -1.0f;
	}
}

RID RasterizerSceneGLES1::sky_allocate() {
	return sky_owner.allocate_rid();
}

void RasterizerSceneGLES1::sky_initialize(RID p_rid) {
	sky_owner.initialize_rid(p_rid);
}

void RasterizerSceneGLES1::sky_set_radiance_size(RID p_sky, int p_radiance_size) {
	Sky *sky = sky_owner.get_or_null(p_sky);
	ERR_FAIL_NULL(sky);
	ERR_FAIL_COND_MSG(p_radiance_size < 32 || p_radiance_size > 2048, "Sky radiance size must be between 32 and 2048");

	if (sky->radiance_size == p_radiance_size) {
		return; // No need to update
	}

	sky->radiance_size = p_radiance_size;

	_free_sky_data(sky);
	_invalidate_sky(sky);
}

void RasterizerSceneGLES1::sky_set_mode(RID p_sky, RS::SkyMode p_mode) {
	Sky *sky = sky_owner.get_or_null(p_sky);
	ERR_FAIL_NULL(sky);

	if (sky->mode == p_mode) {
		return;
	}

	sky->mode = p_mode;
	_invalidate_sky(sky);
}

void RasterizerSceneGLES1::sky_set_material(RID p_sky, RID p_material) {
	Sky *sky = sky_owner.get_or_null(p_sky);
	ERR_FAIL_NULL(sky);

	if (sky->material == p_material) {
		return;
	}

	sky->material = p_material;
	_invalidate_sky(sky);
}

float RasterizerSceneGLES1::sky_get_baked_exposure(RID p_sky) const {
	Sky *sky = sky_owner.get_or_null(p_sky);
	ERR_FAIL_NULL_V(sky, 1.0);

	return sky->baked_exposure;
}

void RasterizerSceneGLES1::_invalidate_sky(Sky *p_sky) {
	if (!p_sky->dirty) {
		p_sky->dirty = true;
		p_sky->dirty_list = dirty_sky_list;
		dirty_sky_list = p_sky;
	}
}

void RasterizerSceneGLES1::_update_dirty_skys() {
	Sky *sky = dirty_sky_list;

	while (sky) {
		if (sky->radiance == 0) {
			sky->mipmap_count = Image::get_image_required_mipmaps(sky->radiance_size, sky->radiance_size, Image::FORMAT_RGBA8) - 1;
			// Left uninitialized, will attach a texture at render time
			if (GLES1_CONFIG->support_fbo) {
				glGenFramebuffersOES(1, &sky->radiance_framebuffer);
			}
			sky->radiance = _init_radiance_texture_gles1(sky->radiance_size, sky->mipmap_count, "Sky radiance texture");
			sky->raw_radiance = _init_radiance_texture_gles1(sky->radiance_size, sky->mipmap_count, "Sky raw radiance texture");
		}

		if (GLES1_CONFIG->support_vbo && sky->sky_uvw_vbo == 0) {
			glGenBuffers(1, &sky->sky_uvw_vbo);
			if (sky->sky_uvw_vbo != 0) {
				glBindBuffer(GL_ARRAY_BUFFER, sky->sky_uvw_vbo);
				if (!GLES1::Utilities::get_singleton()->buffer_allocate_data(GL_ARRAY_BUFFER, sky->sky_uvw_vbo, sizeof(float) * 12, nullptr, GL_DYNAMIC_DRAW, "Sky UVW buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
					glDeleteBuffers(1, &sky->sky_uvw_vbo);
					sky->sky_uvw_vbo = 0;
				}
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}
		}

		sky->reflection_dirty = true;
		sky->processing_layer = 0;

		Sky *next = sky->dirty_list;
		sky->dirty_list = nullptr;
		sky->dirty = false;
		sky = next;
	}

	dirty_sky_list = nullptr;
}

void RasterizerSceneGLES1::_setup_sky(const RenderDataGLES1 *p_render_data, const PagedArray<RID> &p_lights, const Projection &p_projection, const Transform3D &p_transform, const Size2i p_screen_size) {
	GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	if (!is_environment(p_render_data->environment)) {
		return;
	}

	GLES1::SkyMaterialData *material = nullptr;
	Sky *sky = sky_owner.get_or_null(environment_get_sky(p_render_data->environment));

	RID sky_material;
	GLES1::SkyShaderData *shader_data = nullptr;

	if (sky) {
		sky_material = sky->material;

		if (sky_material.is_valid()) {
			material = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
			if (!material || !material->shader_data->valid) {
				material = nullptr;
			}
		}

		if (!material) {
			sky_material = sky_globals.default_material;
			material = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
		}

		ERR_FAIL_COND(!material);

		shader_data = material->shader_data;
		ERR_FAIL_COND(!shader_data);

		if (shader_data->uses_time && time - sky->prev_time > 1.0) {
			sky->prev_time = time;
			sky->reflection_dirty = true;
			sky->processing_layer = 0;
			RenderingServerDefault::redraw_request();
		}

		if (material != sky->prev_material) {
			sky->prev_material = material;
			sky->reflection_dirty = true;
			sky->material_cache_dirty = true;
			sky->processing_layer = 0;
		}

		if (material->uniform_set_updated) {
			material->uniform_set_updated = false;
			sky->reflection_dirty = true;
			sky->material_cache_dirty = true;
			sky->processing_layer = 0;
		}

		if (sky->material_cache_dirty) {
			sky->material_cache_dirty = false;
			if (sky_material.is_valid()) {
				_sky_fetch_colour(sky_material, "sky_top_color", sky->sky_top_color);
				_sky_fetch_colour(sky_material, "sky_horizon_color", sky->sky_horizon_color);
				_sky_fetch_float(sky_material, "sky_curve", StringName(), sky->sky_curve);
				_sky_fetch_float(sky_material, "sky_energy_multiplier", "sky_energy", sky->sky_energy);

				_sky_fetch_colour(sky_material, "ground_bottom_color", sky->ground_bottom_color);
				_sky_fetch_colour(sky_material, "ground_horizon_color", sky->ground_horizon_color);
				_sky_fetch_float(sky_material, "ground_curve", StringName(), sky->ground_curve);
				_sky_fetch_float(sky_material, "ground_energy_multiplier", "ground_energy", sky->ground_energy);

				_sky_fetch_float(sky_material, "sun_angle_max", StringName(), sky->sun_angle_max);
				_sky_fetch_float(sky_material, "sun_curve", StringName(), sky->sun_curve);

				_sky_fetch_float(sky_material, "exposure", StringName(), sky->exposure);
			}
		}

		if (!p_transform.origin.is_equal_approx(sky->prev_position) && shader_data->uses_position) {
			sky->prev_position = p_transform.origin;
		}

		if (shader_data->uses_light) {
			sky_globals.directional_light_count = 0;
			for (int i = 0; i < (int)p_lights.size(); i++) {
				GLES1::LightInstance *li = GLES1::LightStorage::get_singleton()->get_light_instance(p_lights[i]);
				if (!li) {
					continue;
				}
				RID base = li->light;

				ERR_CONTINUE(base.is_null());

				RS::LightType type = light_storage->light_get_type(base);
				if (type == RS::LIGHT_DIRECTIONAL && light_storage->light_directional_get_sky_mode(base) != RS::LIGHT_DIRECTIONAL_SKY_MODE_LIGHT_ONLY) {
					DirectionalLightData &sky_light_data = sky_globals.directional_lights[sky_globals.directional_light_count];
					Transform3D light_transform = li->transform;
					Vector3 world_direction = light_transform.basis.xform(Vector3(0, 0, 1)).normalized();

					sky_light_data.direction[0] = world_direction.x;
					sky_light_data.direction[1] = world_direction.y;
					sky_light_data.direction[2] = world_direction.z;

					float sign = light_storage->light_is_negative(base) ? -1 : 1;
					sky_light_data.energy = sign * light_storage->light_get_param(base, RS::LIGHT_PARAM_ENERGY);

					if (is_using_physical_light_units()) {
						sky_light_data.energy *= light_storage->light_get_param(base, RS::LIGHT_PARAM_INTENSITY);
					}

					if (p_render_data->camera_attributes.is_valid()) {
						sky_light_data.energy *= RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
					}

					Color linear_col = light_storage->light_get_color(base);
					sky_light_data.color[0] = linear_col.r;
					sky_light_data.color[1] = linear_col.g;
					sky_light_data.color[2] = linear_col.b;

					sky_light_data.enabled = true;

					float angular_diameter = light_storage->light_get_param(base, RS::LIGHT_PARAM_SIZE);
					if (angular_diameter > 0.0) {
						angular_diameter = Math::tan(Math::deg_to_rad(angular_diameter));
					} else {
						angular_diameter = 0.0;
					}
					sky_light_data.size = angular_diameter;
					sky_globals.directional_light_count++;
					if (sky_globals.directional_light_count >= sky_globals.max_directional_lights) {
						break;
					}
				}
			}

			// Check whether the directional_light_buffer changes
			bool light_data_dirty = false;

			// Light buffer is dirty if we have fewer or more lights
			// If we have fewer lights, make sure that old lights are disabled
			if (sky_globals.directional_light_count != sky_globals.last_frame_directional_light_count) {
				light_data_dirty = true;
				for (uint32_t i = sky_globals.directional_light_count; i < sky_globals.max_directional_lights; i++) {
					sky_globals.directional_lights[i].enabled = false;
					sky_globals.last_frame_directional_lights[i].enabled = false;
				}
			}

			if (!light_data_dirty) {
				for (uint32_t i = 0; i < sky_globals.directional_light_count; i++) {
					if (sky_globals.directional_lights[i].direction[0] != sky_globals.last_frame_directional_lights[i].direction[0] ||
							sky_globals.directional_lights[i].direction[1] != sky_globals.last_frame_directional_lights[i].direction[1] ||
							sky_globals.directional_lights[i].direction[2] != sky_globals.last_frame_directional_lights[i].direction[2] ||
							sky_globals.directional_lights[i].energy != sky_globals.last_frame_directional_lights[i].energy ||
							sky_globals.directional_lights[i].color[0] != sky_globals.last_frame_directional_lights[i].color[0] ||
							sky_globals.directional_lights[i].color[1] != sky_globals.last_frame_directional_lights[i].color[1] ||
							sky_globals.directional_lights[i].color[2] != sky_globals.last_frame_directional_lights[i].color[2] ||
							sky_globals.directional_lights[i].enabled != sky_globals.last_frame_directional_lights[i].enabled ||
							sky_globals.directional_lights[i].size != sky_globals.last_frame_directional_lights[i].size) {
						light_data_dirty = true;
						break;
					}
				}
			}

			if (light_data_dirty) {
				for (uint32_t i = 0; i < sky_globals.max_directional_lights; i++) {
					sky_globals.last_frame_directional_lights[i] = sky_globals.directional_lights[i];
				}
				sky_globals.last_frame_directional_light_count = sky_globals.directional_light_count;
				sky->reflection_dirty = true;
				sky->processing_layer = 0;
			}
		}

		if (!sky->radiance) {
			_invalidate_sky(sky);
		}
	}
}

void RasterizerSceneGLES1::_draw_sky(RID p_env, const Projection &p_projection, const Transform3D &p_transform, float p_sky_energy_multiplier, float p_luminance_multiplier, bool p_use_multiview, bool p_flip_y, bool p_apply_color_adjustments_in_post) {
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();

	Sky *sky = is_environment(p_env) ? sky_owner.get_or_null(environment_get_sky(p_env)) : nullptr;
	GLES1::SkyMaterialData *material_data = nullptr;
	RID sky_material;

	RS::EnvironmentBG background = RS::ENV_BG_CLEAR_COLOR;
	if (is_environment(p_env)) {
		background = environment_get_background(p_env);
	}

	if (sky) {
		sky_material = sky->material;
		if (sky_material.is_valid()) {
			material_data = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
			if (!material_data || !material_data->shader_data->valid) {
				material_data = nullptr;
			}
		}

		if (!material_data) {
			sky_material = sky_globals.default_material;
			material_data = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
		}
	} else if (background == RS::ENV_BG_CLEAR_COLOR || background == RS::ENV_BG_COLOR || p_env.is_null()) {
		sky_material = sky_globals.fog_material;
		material_data = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
	}

	if (!material_data) {
		return;
	}

	GLES1::SkyShaderData *shader_data = material_data->shader_data;
	if (!shader_data) {
		return;
	}

	// Push the matrices before everything.
	GLMatrixScope proj_scope(GL_PROJECTION);
	GLMatrixScope mod_scope(GL_MODELVIEW);

	uint64_t sky_spec = 0;
	if (p_flip_y) {
		sky_spec |= SkyShaderGLES1::USE_INVERTED_Y;
	}
	if (!p_apply_color_adjustments_in_post) {
		sky_spec |= SkyShaderGLES1::APPLY_TONEMAPPING;
	}

	bool success = material_storage->shaders.sky_shader.version_bind_shader(shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	if (!success) {
		return;
	}

	material_data->bind_uniforms();

	Projection camera;
	if (is_environment(p_env) && environment_get_sky_custom_fov(p_env)) {
		float near_plane = p_projection.get_z_near();
		float far_plane = p_projection.get_z_far();
		float aspect = p_projection.get_aspect();
		camera.set_perspective(environment_get_sky_custom_fov(p_env), aspect, near_plane, far_plane);
	} else {
		camera = p_projection;
	}

	Projection correction;
	correction.set_depth_correction(p_flip_y, true, false);
	camera = correction * camera;

	Basis sky_transform;
	if (is_environment(p_env)) {
		sky_transform = environment_get_sky_orientation(p_env);
		sky_transform.invert();
	}
	sky_transform = sky_transform * p_transform.basis;

	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::ORIENTATION, sky_transform, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::PROJECTION, camera.columns[2][0], camera.columns[0][0], camera.columns[2][1], camera.columns[1][1], shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::POSITION, p_transform.origin, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::TIME, (float)time, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::LUMINANCE_MULTIPLIER, p_luminance_multiplier, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::EXPOSURE, scene_state.tonemap_ubo.exposure, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::WHITE, scene_state.tonemap_ubo.white, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::TONEMAPPER, scene_state.tonemap_ubo.tonemapper, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);

	if (is_environment(p_env)) {
		Color fog_color = environment_get_fog_light_color(p_env).srgb_to_linear() * environment_get_fog_light_energy(p_env);
		material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::FOG_ENABLED, environment_get_fog_enabled(p_env), shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
		material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::FOG_AERIAL_PERSPECTIVE, environment_get_fog_aerial_perspective(p_env), shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
		material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::FOG_LIGHT_COLOR, fog_color, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
		material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::FOG_SUN_SCATTER, environment_get_fog_sun_scatter(p_env), shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
		material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::FOG_DENSITY, environment_get_fog_density(p_env), shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	} else {
		material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::FOG_ENABLED, false, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	}

	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHT_COUNT, (int)sky_globals.directional_light_count, shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);
	_bind_sky_directional_lights(shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);

	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::Z_FAR, p_projection.get_z_far(), shader_data->version, SkyShaderGLES1::MODE_BACKGROUND, sky_spec);

	// Clean-up from opaque geometry passes
	scene_state.enable_gl_depth_test(true);
	scene_state.enable_gl_depth_draw(false);
	glDepthFunc(GL_GEQUAL);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glDepthFunc");

	scene_state.enable_gl_blend(false);
	scene_state.set_gl_cull_mode(RS::CULL_MODE_BACK);

	// Setup identity matrices for full-screen quad
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();

	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	// Disable more client states
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);

	int max_textures = GLES1_CONFIG->max_texture_units;
	for (int i = 0; i < max_textures; i++) {
		if (max_textures > 1) {
			glActiveTexture(GL_TEXTURE0 + i);
			glClientActiveTexture(GL_TEXTURE0 + i);
		}
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (GLES1_CONFIG->support_cubemap) {
			glDisable(GL_TEXTURE_CUBE_MAP);
			glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		}
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	}
	if (max_textures > 1) {
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glDisable GL_LIGHTING, GL_FOG and texture unit cleanup");

	// We need UV coordinates to sample the sky texture, and colors for fallback.
	_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_TEXCOORD | GL_CLIENT_STATE_COLOR);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: Client State hardened");

	bool use_fbo = sky && sky->radiance != 0 && GLES1_CONFIG->support_cubemap && GLES1_CONFIG->support_fbo;

	if (use_fbo || !sky) {
		float *uvw_ptr = sky ? sky->sky_uvw_cache : sky_globals.fallback_sky_uvw_cache;
		uint8_t quad_colors[16] = {};

		// Replicate the `sky.glsl` shader math manually.
		for (int i = 0; i < 4; i++) {
			Vector2 uv_interp = Vector2(QV_FALLBACK[i * 3], QV_FALLBACK[i * 3 + 1]);
			if (!p_flip_y) {
				uv_interp.y *= -1.0f;
			}

			Vector3 cube_normal;
			cube_normal.z = -1.0f;
			if (camera.columns[0][0] != 0.0f) {
				cube_normal.x = (uv_interp.x - camera.columns[2][0]) / camera.columns[0][0];
			} else {
				cube_normal.x = 0.0f;
			}

			if (camera.columns[1][1] != 0.0f) {
				cube_normal.y = (uv_interp.y - camera.columns[2][1]) / camera.columns[1][1];
			} else {
				cube_normal.y = 0.0f;
			}

			cube_normal = sky_transform.xform(cube_normal);
			if (cube_normal.length_squared() > 0.0f) {
				cube_normal.normalize();
			}

			uvw_ptr[i * 3 + 0] = cube_normal.x;
			uvw_ptr[i * 3 + 1] = cube_normal.y;
			uvw_ptr[i * 3 + 2] = cube_normal.z;

			Color v_color;
			if (use_fbo) {
				v_color = Color(p_sky_energy_multiplier, p_sky_energy_multiplier, p_sky_energy_multiplier, 1.0f);
			} else {
				// Fallback
				Color sky_color = Color(0.3, 0.3, 0.3, 1.0);
				if (sky_material.is_valid()) {
					Variant v = material_storage->material_get_param(sky_material, "clear_color");
					if (v.get_type() == Variant::COLOR) {
						sky_color = v;
					}
				}
				v_color = sky_color * p_sky_energy_multiplier;
			}

			quad_colors[i * 4 + 0] = static_cast<uint8_t>(CLAMP(v_color.r * 255.0f, 0.0f, 255.0f));
			quad_colors[i * 4 + 1] = static_cast<uint8_t>(CLAMP(v_color.g * 255.0f, 0.0f, 255.0f));
			quad_colors[i * 4 + 2] = static_cast<uint8_t>(CLAMP(v_color.b * 255.0f, 0.0f, 255.0f));
			quad_colors[i * 4 + 3] = 255;
		}

		if (use_fbo) {
			glEnable(GL_TEXTURE_CUBE_MAP);
			glBindTexture(GL_TEXTURE_CUBE_MAP, sky->radiance);
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: Sky state setup (Quad)");

		// Unbind VBOs
		GLuint uvw_vbo = sky ? sky->sky_uvw_vbo : sky_globals.fallback_sky_uvw_vbo;

		const GLenum coord_type = _gl_is_fixed_coord_type();
		GLES1::GLfixed_t uvw_x[12] = {};
		const void *uvw_upload_ptr = uvw_ptr;
		if (RasterizerGLES1::is_cl()) {
			for (int i = 0; i < 12; i++) {
				uvw_x[i] = _gl_float_to_fixed16(uvw_ptr[i]);
			}
			uvw_upload_ptr = uvw_x;
		}

		if (
			GLES1_CONFIG->support_vbo &&
			sky_globals.screen_triangle != 0 &&
			uvw_vbo != 0
		) {
			glBindBuffer(GL_ARRAY_BUFFER, uvw_vbo);
			glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(float) * 12, uvw_upload_ptr);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glBufferSubData for UVW");

			glBindBuffer(GL_ARRAY_BUFFER, sky_globals.screen_triangle);
			glVertexPointer(3, coord_type, 0, nullptr);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glVertexPointer VBO");

			glBindBuffer(GL_ARRAY_BUFFER, uvw_vbo);
			glTexCoordPointer(3, coord_type, 0, nullptr);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glTexCoordPointer VBO");

			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glColorPointer(4, GL_UNSIGNED_BYTE, 0, quad_colors);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glColorPointer client array mix");
		} else {
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}

			glVertexPointer(3, coord_type, 0, RasterizerGLES1::is_cl() ? (const void *)QV_FALLBACK_X : (const void *)QV_FALLBACK);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glVertexPointer client array");

			glTexCoordPointer(3, coord_type, 0, uvw_upload_ptr);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glTexCoordPointer client array");

			glColorPointer(4, GL_UNSIGNED_BYTE, 0, quad_colors);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glColorPointer client array");
		}

		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glDrawArrays (Quad)");

	} else if (sky && material_data->panorama_state) {
		// Fallback when FBOs or cubemaps are unavailable.
		const float z_scale = p_projection.get_z_far() * 0.95f;
		_draw_panorama_sky_dome(material_data->panorama_state, camera, sky_transform.inverse(), z_scale, p_sky_energy_multiplier);
	} else {
		// Draw the pre-calculated CPU sky dome (16x16 grid sphere) for the fallback sky
		// We only need the vertices (radiance_uvw) and colors (radiance_colors)
		_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_COLOR);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: Client State hardened (Dome)");

		GLMatrixScope proj_scope_dome(GL_PROJECTION);
		GLES1::Router::load_matrix(_gl_load_projection(camera));

		GLMatrixScope mod_scope_dome(GL_MODELVIEW);
		Transform3D sky_matrix;

		sky_matrix.basis = sky_transform.inverse();

		// Scale the sphere to fit inside the camera's far clipping plane
		float z_scale = p_projection.get_z_far() * 0.95f;
		sky_matrix.basis.scale(Vector3(z_scale, z_scale, z_scale));
		GLES1::Router::load_matrix(_gl_load_transform(sky_matrix));
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: Sky matrix setup (Dome)");

		const GLenum coord_type = _gl_is_fixed_coord_type();
		LocalVector<GLES1::GLfixed_t> dome_uvw_x;

		if (
			GLES1_CONFIG->support_vbo &&
			sky_globals.radiance_uvw_vbo != 0 &&
			sky_globals.radiance_colors_vbo != 0
		) {
			glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_uvw_vbo);
			glVertexPointer(3, coord_type, 0, nullptr);

			glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_colors_vbo);
			glColorPointer(4, GL_UNSIGNED_BYTE, 0, nullptr);

			glBindBuffer(GL_ARRAY_BUFFER, 0);
		} else {
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}
			if (RasterizerGLES1::is_cl()) {
				const int total_floats = 6 * NUM_VERTICES * 3;
				dome_uvw_x.resize(total_floats);
				for (int i = 0; i < total_floats; i++) {
					dome_uvw_x[i] = _gl_float_to_fixed16(sky_globals.radiance_uvw[i]);
				}
				glVertexPointer(3, GL_FIXED, 0, dome_uvw_x.ptr());
			} else {
				glVertexPointer(3, GL_FLOAT, 0, sky_globals.radiance_uvw);
			}
			glColorPointer(4, GL_UNSIGNED_BYTE, 0, sky_globals.radiance_colors);
		}

		glDrawArrays(GL_TRIANGLES, 0, NUM_VERTICES * MAX_SKY_PROCESSING_LAYERS);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glDrawArrays (Dome)");

		if (sky && !material_data->physical_state && sky_globals.directional_light_count > 0) {
			_draw_sky_suns(sky, 0.7f, p_sky_energy_multiplier);
		}
	}

	// Unbind state
	if (sky && sky->radiance != 0 && GLES1_CONFIG->support_cubemap && GLES1_CONFIG->support_fbo) {
		glDisable(GL_TEXTURE_CUBE_MAP);
		glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: unbind cubemap");
	}
	_gl_set_client_states(0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: glDisableClientState cleanup");

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: unbind GL_ARRAY_BUFFER");
	}

	// Restore state
	glDepthFunc(GL_GREATER);
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky: state restore");
}

void RasterizerSceneGLES1::_update_sky_sun_texture(Sky *p_sky, float p_sun_size) {
	ERR_FAIL_NULL(p_sky);

	const float sun_angle_max = MAX(p_sky->sun_angle_max, 0.001f);
	const float sun_curve = MAX(p_sky->sun_curve, 0.0001f);
	const float sun_size = CLAMP(p_sun_size, 0.0f, sun_angle_max);
	const uint32_t current_gen = GLES1_CONFIG->context_generation;

	const bool needs_bake = (
		p_sky->sun_tex_id == 0 ||
		p_sky->sun_tex_context_generation != current_gen ||
		!Math::is_equal_approx(p_sky->baked_sun_angle_max, sun_angle_max) ||
		!Math::is_equal_approx(p_sky->baked_sun_curve, sun_curve) ||
		!Math::is_equal_approx(p_sky->baked_sun_size, sun_size)
	);

	if (!needs_bake) {
		return;
	}

	constexpr int SUN_TEX_SIZE = 128;
	const int size = (GLES1_CONFIG->max_texture_size > 0) ? MIN(SUN_TEX_SIZE, (int)GLES1_CONFIG->max_texture_size) : SUN_TEX_SIZE;
	ERR_FAIL_COND(size <= 0);

	Vector<uint8_t> pixels;
	pixels.resize(size * size * 4);
	uint8_t *ptr = pixels.ptrw();
	ERR_FAIL_NULL(ptr);

	const float inv_size = 1.0f / static_cast<float>(size);
	const float inv_range = 1.0f / MAX(sun_angle_max - sun_size, 0.0001f);
	const float inv_curve = 1.0f / sun_curve;

	for (int iy = 0; iy < size; iy++) {
		const float ny = ((static_cast<float>(iy) + 0.5f) * inv_size) * 2.0f - 1.0f;
		const float ny_sq = ny * ny;
		for (int ix = 0; ix < size; ix++) {
			const float nx = ((static_cast<float>(ix) + 0.5f) * inv_size) * 2.0f - 1.0f;
			const float r = Math::sqrt(nx * nx + ny_sq);

			float alpha = 0.0f;
			if (r < 1.0f) {
				const float sun_angle = r * sun_angle_max;
				if (sun_angle <= sun_size) {
					alpha = 1.0f;
				} else {
					const float c2 = CLAMP((sun_angle - sun_size) * inv_range, 0.0f, 1.0f);
					alpha = CLAMP(Math::pow(1.0f - c2, inv_curve), 0.0f, 1.0f);
				}
			}

			const int idx = (iy * size + ix) * 4;
			ptr[idx + 0] = 255;
			ptr[idx + 1] = 255;
			ptr[idx + 2] = 255;
			ptr[idx + 3] = static_cast<uint8_t>(CLAMP(alpha * 255.0f + 0.5f, 0.0f, 255.0f));
		}
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	const uint64_t tex_bytes = static_cast<uint64_t>(size) * static_cast<uint64_t>(size) * 4ULL;
	bool is_new = false;
	if (p_sky->sun_tex_id != 0 && p_sky->sun_tex_context_generation != current_gen) {
		utils->texture_forget_data(p_sky->sun_tex_id);
		p_sky->sun_tex_id = 0;
	}
	if (p_sky->sun_tex_id == 0) {
		if (!utils->vram_gov_can_allocate(VRAM_DOMAIN_SCENE_PERSISTENT, tex_bytes)) {
			return;
		}
		glGenTextures(1, &p_sky->sun_tex_id);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_sun_texture: glGenTextures");
		p_sky->sun_tex_context_generation = current_gen;
		is_new = true;
	}
	ERR_FAIL_COND(p_sky->sun_tex_id == 0);

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glBindTexture(GL_TEXTURE_2D, p_sky->sun_tex_id);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_sun_texture: glBindTexture");

	if (is_new) {
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
		const GLenum err = glGetError();
		if (unlikely(err == GL_OUT_OF_MEMORY)) {
			utils->vram_gov_report_oom(tex_bytes, tex_bytes);
			glBindTexture(GL_TEXTURE_2D, 0);
			glDeleteTextures(1, &p_sky->sun_tex_id);
			p_sky->sun_tex_id = 0;
			return;
		}
		if (unlikely(err != GL_NO_ERROR)) {
			ERR_PRINT(vformat("GLES1::RasterizerSceneGLES1::_update_sky_sun_texture: glTexImage2D error 0x%x", static_cast<uint32_t>(err)));
			glBindTexture(GL_TEXTURE_2D, 0);
			glDeleteTextures(1, &p_sky->sun_tex_id);
			p_sky->sun_tex_id = 0;
			return;
		}
		utils->texture_allocated_data(p_sky->sun_tex_id, static_cast<uint32_t>(tex_bytes), "Sky sun texture", VRAM_DOMAIN_SCENE_PERSISTENT);
	} else {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_sun_texture: glTexSubImage2D");
	}

	p_sky->baked_sun_angle_max = sun_angle_max;
	p_sky->baked_sun_curve = sun_curve;
	p_sky->baked_sun_size = sun_size;
}

void RasterizerSceneGLES1::_draw_sky_suns(Sky *p_sky, float p_scale, float p_energy_multiplier) {
	if (!p_sky || sky_globals.directional_light_count == 0) {
		return;
	}

	const float sun_angle_max = CLAMP(p_sky->sun_angle_max, 0.001f, static_cast<float>(Math_PI) * 0.45f);
	const float half_extent = Math::tan(sun_angle_max) * p_scale;
	const float exposure = p_sky->exposure * p_energy_multiplier;

	const bool prev_blend = scene_state.current_blend_enabled;
	const RS::CullMode prev_cull = scene_state.cull_mode;

	scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);
	scene_state.enable_gl_blend(true);
	if (GLES1_CONFIG->support_blend_subtract) {
		glBlendEquationOES(GL_FUNC_ADD_OES);
	}
	if (GLES1_CONFIG->support_blend_func_separate) {
		glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	} else {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky_suns: blend setup");

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
	}
	glEnable(GL_TEXTURE_2D);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_TEXCOORD);

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	static constexpr float SUN_UVS[8] = {
		0.0f, 0.0f,
		1.0f, 0.0f,
		0.0f, 1.0f,
		1.0f, 1.0f,
	};
	static constexpr GLES1::GLfixed_t SUN_UVS_X[8] = {
		0, 0,
		65536, 0,
		0, 65536,
		65536, 65536,
	};
	if (RasterizerGLES1::is_cl()) {
		glTexCoordPointer(2, GL_FIXED, 0, SUN_UVS_X);
	} else {
		glTexCoordPointer(2, GL_FLOAT, 0, SUN_UVS);
	}

	for (uint32_t i = 0; i < sky_globals.directional_light_count; i++) {
		const DirectionalLightData &light = sky_globals.directional_lights[i];
		if (!light.enabled) {
			continue;
		}

		Vector3 dir(light.direction[0], light.direction[1], light.direction[2]);
		if (dir.length_squared() < 1e-8f) {
			continue;
		}
		dir.normalize();

		_update_sky_sun_texture(p_sky, light.size);
		if (p_sky->sun_tex_id == 0) {
			continue;
		}
		glBindTexture(GL_TEXTURE_2D, p_sky->sun_tex_id);

		Vector3 ref_up = (Math::abs(dir.y) > 0.99f) ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(0.0f, 1.0f, 0.0f);
		Vector3 right = ref_up.cross(dir).normalized() * half_extent;
		Vector3 up = dir.cross(right).normalized() * half_extent;
		Vector3 center = dir * p_scale;

		const Vector3 v0 = center - right - up;
		const Vector3 v1 = center + right - up;
		const Vector3 v2 = center - right + up;
		const Vector3 v3 = center + right + up;

		const float sun_verts[12] = {
			static_cast<float>(v0.x), static_cast<float>(v0.y), static_cast<float>(v0.z),
			static_cast<float>(v1.x), static_cast<float>(v1.y), static_cast<float>(v1.z),
			static_cast<float>(v2.x), static_cast<float>(v2.y), static_cast<float>(v2.z),
			static_cast<float>(v3.x), static_cast<float>(v3.y), static_cast<float>(v3.z),
		};

		const float r = CLAMP(light.color[0] * light.energy * exposure, 0.0f, 1.0f);
		const float g = CLAMP(light.color[1] * light.energy * exposure, 0.0f, 1.0f);
		const float b = CLAMP(light.color[2] * light.energy * exposure, 0.0f, 1.0f);
		GLES1::Router::color4(r, g, b, 1.0f);

		if (RasterizerGLES1::is_cl()) {
			GLES1::GLfixed_t sun_verts_x[12] = {};
			for (int k = 0; k < 12; k++) {
				sun_verts_x[k] = _gl_float_to_fixed16(sun_verts[k]);
			}
			glVertexPointer(3, GL_FIXED, 0, sun_verts_x);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		} else {
			glVertexPointer(3, GL_FLOAT, 0, sun_verts);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky_suns: glDrawArrays");
	}

	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);
	_gl_set_client_states(0);
	scene_state.enable_gl_blend(prev_blend);
	scene_state.set_gl_cull_mode(prev_cull);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_sky_suns: cleanup");
}

void RasterizerSceneGLES1::_draw_panorama_sky_dome(const GLES1::PanoramaSkyMaterialState *p_state, const Projection &p_projection, const Basis &p_sky_basis, float p_scale, float p_energy_multiplier) {
	if (!p_state || sky_globals.panorama_index_count == 0) {
		return;
	}

	// Bind the 2D panorama texture on TU0 (or default black if unassigned).
	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	RID tex_rid = p_state->panorama_tex.is_valid() ? p_state->panorama_tex : texture_storage->texture_gl_get_default(GLES1::DEFAULT_GL_TEXTURE_BLACK);
	const RS::CanvasItemTextureFilter filter = p_state->filter_linear ? RS::CANVAS_ITEM_TEXTURE_FILTER_LINEAR : RS::CANVAS_ITEM_TEXTURE_FILTER_NEAREST;

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
	}
	texture_storage->texture_bind_and_validate(tex_rid, GL_TEXTURE0, filter, RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	// Modulate by material exposure and environment sky energy multiplier.
	const float energy = CLAMP(p_state->exposure * p_energy_multiplier, 0.0f, 1.0f);
	GLES1::Router::color4(energy, energy, energy, 1.0f);

	// Disable culling while rendering the interior of the sphere so Y-flip/reverse-cull never hides it.
	const RS::CullMode prev_cull = scene_state.cull_mode;
	scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);

	GLMatrixScope proj_scope_pano(GL_PROJECTION);
	GLES1::Router::load_matrix(_gl_load_projection(p_projection));

	GLMatrixScope mod_scope_pano(GL_MODELVIEW);
	Transform3D sky_matrix;
	sky_matrix.basis = p_sky_basis;
	sky_matrix.basis.scale(Vector3(p_scale, p_scale, p_scale));
	GLES1::Router::load_matrix(_gl_load_transform(sky_matrix));

	_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_TEXCOORD);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_panorama_sky_dome: state and matrix setup");

	const GLenum coord_type = _gl_is_fixed_coord_type();
	const bool use_vbo = (
		GLES1_CONFIG->support_vbo &&
		sky_globals.panorama_verts_vbo != 0 &&
		sky_globals.panorama_uvs_vbo != 0 &&
		sky_globals.panorama_indices_ibo != 0
	);

	if (use_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, sky_globals.panorama_verts_vbo);
		glVertexPointer(3, coord_type, 0, nullptr);

		glBindBuffer(GL_ARRAY_BUFFER, sky_globals.panorama_uvs_vbo);
		glTexCoordPointer(2, coord_type, 0, nullptr);

		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sky_globals.panorama_indices_ibo);
		glDrawElements(GL_TRIANGLES, sky_globals.panorama_index_count, GL_UNSIGNED_SHORT, nullptr);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_panorama_sky_dome: glDrawElements VBO");

		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	} else {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		if (RasterizerGLES1::is_cl() && sky_globals.panorama_verts_x && sky_globals.panorama_uvs_x) {
			glVertexPointer(3, GL_FIXED, 0, sky_globals.panorama_verts_x);
			glTexCoordPointer(2, GL_FIXED, 0, sky_globals.panorama_uvs_x);
		} else {
			glVertexPointer(3, GL_FLOAT, 0, sky_globals.panorama_verts);
			glTexCoordPointer(2, GL_FLOAT, 0, sky_globals.panorama_uvs);
		}
		glDrawElements(GL_TRIANGLES, sky_globals.panorama_index_count, GL_UNSIGNED_SHORT, sky_globals.panorama_indices);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_panorama_sky_dome: glDrawElements Client");
	}

	// Clean up texture, color, and culling state.
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_TEXTURE_2D);
	_gl_set_client_states(0);
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	scene_state.set_gl_cull_mode(prev_cull);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_panorama_sky_dome: cleanup");
}

void RasterizerSceneGLES1::_update_physical_sky_radiance(Sky *p_sky, const GLES1::PhysicalSkyMaterialState *p_state) {
	if (!p_sky || !p_state || !sky_globals.radiance_uvw || !sky_globals.radiance_colors) {
		return;
	}

	// Evaluate PhysicalSkyMaterial atmospheric scattering across the precomputed 6-face grid.
	const GLES1::PhysicalSkyMaterialState &phys = *p_state;
	const bool light0_enabled = (sky_globals.directional_light_count > 0 && sky_globals.directional_lights[0].enabled);
	const Vector3 light0_dir = light0_enabled
		? Vector3(sky_globals.directional_lights[0].direction[0], sky_globals.directional_lights[0].direction[1], sky_globals.directional_lights[0].direction[2])
		: Vector3(0.0f, 1.0f, 0.0f);
	const Color light0_col = light0_enabled
		? Color(sky_globals.directional_lights[0].color[0], sky_globals.directional_lights[0].color[1], sky_globals.directional_lights[0].color[2], 1.0f)
		: Color(1.0f, 1.0f, 1.0f, 1.0f);
	const float light0_energy = light0_enabled ? sky_globals.directional_lights[0].energy : 0.0f;
	const float light0_size = light0_enabled ? sky_globals.directional_lights[0].size : 0.0f;
	const Ref<Image> night_sky_img = GLES1::PhysicalSkyMaterialProcessor::get_night_sky_image(phys.night_sky_tex);

	// Derive ambient and hemisphere fill colors from zenith, horizon, and nadir samples.
	const Color phys_top = GLES1::PhysicalSkyMaterialProcessor::evaluate_direction(phys, Vector3(0.0f, 1.0f, 0.0f), light0_enabled, light0_dir, light0_col, light0_energy, light0_size, night_sky_img);
	const Color phys_horizon = GLES1::PhysicalSkyMaterialProcessor::evaluate_direction(phys, Vector3(0.0f, 0.0f, -1.0f), light0_enabled, light0_dir, light0_col, light0_energy, light0_size, night_sky_img);
	const Color phys_bottom = GLES1::PhysicalSkyMaterialProcessor::evaluate_direction(phys, Vector3(0.0f, -1.0f, 0.0f), light0_enabled, light0_dir, light0_col, light0_energy, light0_size, night_sky_img);
	p_sky->sky_top_color = phys_top;
	p_sky->ground_bottom_color = phys_bottom;
	p_sky->ambient_fallback = (phys_top + phys_horizon + phys_horizon + phys_bottom) * 0.25f;

	for (int i = 0; i < MAX_SKY_PROCESSING_LAYERS; i++) {
		for (int v = 0; v < NUM_VERTICES; v++) {
			const Vector3 cube_normal(
				sky_globals.radiance_uvw[(i * NUM_VERTICES + v) * 3 + 0],
				sky_globals.radiance_uvw[(i * NUM_VERTICES + v) * 3 + 1],
				sky_globals.radiance_uvw[(i * NUM_VERTICES + v) * 3 + 2]
			);
			const Color c = GLES1::PhysicalSkyMaterialProcessor::evaluate_direction(phys, cube_normal, light0_enabled, light0_dir, light0_col, light0_energy, light0_size, night_sky_img);

			const int color_offset = (i * NUM_VERTICES + v) * 4;
			sky_globals.radiance_colors[color_offset + 0] = static_cast<uint8_t>(CLAMP(c.r * 255.0f, 0.0f, 255.0f));
			sky_globals.radiance_colors[color_offset + 1] = static_cast<uint8_t>(CLAMP(c.g * 255.0f, 0.0f, 255.0f));
			sky_globals.radiance_colors[color_offset + 2] = static_cast<uint8_t>(CLAMP(c.b * 255.0f, 0.0f, 255.0f));
			sky_globals.radiance_colors[color_offset + 3] = 255;
		}
	}
}

void RasterizerSceneGLES1::_update_sky_radiance(RID p_env, const Projection &p_projection, const Transform3D &p_transform, float p_sky_energy_multiplier) {
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	if (!is_environment(p_env)) {
		return;
	}

	Sky *sky = sky_owner.get_or_null(environment_get_sky(p_env));
	if (!sky) {
		return;
	}

	GLES1::SkyMaterialData *material_data = nullptr;
	RID sky_material;

	RS::EnvironmentBG background = environment_get_background(p_env);

	if (sky) {
		sky_material = sky->material;
		if (sky_material.is_valid()) {
			material_data = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
			if (!material_data || !material_data->shader_data->valid) {
				material_data = nullptr;
			}
		}

		if (!material_data) {
			sky_material = sky_globals.default_material;
			material_data = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
		}
	} else if (background == RS::ENV_BG_CLEAR_COLOR || background == RS::ENV_BG_COLOR) {
		sky_material = sky_globals.fog_material;
		material_data = static_cast<GLES1::SkyMaterialData *>(material_storage->material_get_data(sky_material, RS::SHADER_SKY));
	}

	if (!material_data) {
		return;
	}

	GLES1::SkyShaderData *shader_data = material_data->shader_data;
	if (!shader_data) {
		return;
	}

	bool update_single_frame = sky->mode == RS::SKY_MODE_REALTIME || sky->mode == RS::SKY_MODE_QUALITY;
	RS::SkyMode sky_mode = sky->mode;

	if (sky_mode == RS::SKY_MODE_AUTOMATIC) {
		if (shader_data->uses_time || shader_data->uses_position || shader_data->uses_light || shader_data->ubo_size > 0) {
			update_single_frame = false;
			sky_mode = RS::SKY_MODE_INCREMENTAL;
		} else {
			update_single_frame = true;
			sky_mode = RS::SKY_MODE_QUALITY;
		}
	}

	if (sky->reflection_dirty && sky->processing_layer <= MAX_SKY_PROCESSING_LAYERS) {
		bool use_fbo = GLES1_CONFIG->support_fbo && GLES1_CONFIG->support_cubemap;
		const bool fbo_bound = use_fbo;

		GLMatrixScope proj_scope(GL_PROJECTION, use_fbo);
		GLMatrixScope mod_scope(GL_MODELVIEW, use_fbo);

		if (use_fbo) {
			Projection cm;
			cm.set_perspective(90, 1, 0.01, 10.0);
			Projection correction;
			correction.set_depth_correction(true, true, false);
			cm = correction * cm;

			uint64_t sky_spec = 0;
			bool success = material_storage->shaders.sky_shader.version_bind_shader(shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);
			if (!success) {
				return;
			}

			material_data->bind_uniforms();

			material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::POSITION, p_transform.origin, shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);
			material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::TIME, (float)time, shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);
			material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::PROJECTION, cm.columns[2][0], cm.columns[0][0], cm.columns[2][1], cm.columns[1][1], shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);
			material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::LUMINANCE_MULTIPLIER, p_sky_energy_multiplier, shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);

			material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHT_COUNT, (int)sky_globals.directional_light_count, shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);
			_bind_sky_directional_lights(shader_data->version, SkyShaderGLES1::MODE_CUBEMAP, sky_spec);

			glViewport(0, 0, sky->radiance_size, sky->radiance_size);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: glViewport");

			glBindFramebufferOES(GL_FRAMEBUFFER_OES, sky->radiance_framebuffer);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: glBindFramebufferOES");

			glMatrixMode(GL_PROJECTION);
			glLoadIdentity();

			glMatrixMode(GL_MODELVIEW);
			glLoadIdentity();
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: matrix setup");

			// Reset state
			scene_state.reset_gl_state();
			scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);
			scene_state.enable_gl_blend(false);

			glDisable(GL_LIGHTING);

			int max_textures = GLES1_CONFIG->max_texture_units;
			for (int i = 0; i < max_textures; i++) {
				if (max_textures > 1) {
					glActiveTexture(GL_TEXTURE0 + i);
					glClientActiveTexture(GL_TEXTURE0 + i);
				}
				glDisable(GL_TEXTURE_2D);
				glBindTexture(GL_TEXTURE_2D, 0);
				if (GLES1_CONFIG->support_cubemap) {
					glDisable(GL_TEXTURE_CUBE_MAP);
					glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
				}
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
			if (max_textures > 1) {
				glActiveTexture(GL_TEXTURE0);
				glClientActiveTexture(GL_TEXTURE0);
			}

			// Enable for 3D UVWs
			_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_COLOR | GL_CLIENT_STATE_TEXCOORD);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: Client State hardened");
		}

		if (material_data->panorama_state) {
			// Compute hemisphere and ambient fallback colors from the panorama image on CPU.
			if (sky->processing_layer == 0) {
				GLES1::PanoramaSkyMaterialProcessor::compute_hemisphere_ambient(
					material_data->panorama_state->panorama_tex,
					material_data->panorama_state->exposure,
					sky->ambient_fallback,
					sky->sky_top_color,
					sky->ground_bottom_color
				);
			}

			// Bake the equirectangular dome into the radiance cubemap
			// faces when FBOs and cubemaps are supported.
			if (use_fbo && sky->processing_layer < MAX_SKY_PROCESSING_LAYERS) {
				static const Vector3 FACE_NORMALS[6] = {
					Vector3(+1, 0, 0), Vector3(-1, 0, 0), Vector3(0, +1, 0),
					Vector3(0, -1, 0), Vector3(0, 0, +1), Vector3(0, 0, -1)
				};
				static const Vector3 FACE_UP[6] = {
					Vector3(0, -1, 0), Vector3(0, -1, 0), Vector3(0, 0, +1),
					Vector3(0, 0, -1), Vector3(0, -1, 0), Vector3(0, -1, 0)
				};

				Projection face_proj;
				face_proj.set_perspective(90.0f, 1.0f, 0.01f, 10.0f);

				int first_face = 0;
				int last_face = 5;
				if (!update_single_frame) {
					first_face = sky->processing_layer;
					last_face = sky->processing_layer;
				}

				for (int i = first_face; i <= last_face; i++) {
					// Stop baking remaining cubemap faces if the frame geometry budget is exhausted.
					if (unlikely(_budget_is_enabled() && _budget_exceeded())) {
						break;
					}

					glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, sky->radiance, 0);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: panorama glFramebufferTexture2DOES");

					GLenum status = glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES);
					if (status != GL_FRAMEBUFFER_COMPLETE_OES) {
						glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, 0);
						if (sky->radiance != 0) {
							GLES1::Utilities::get_singleton()->texture_free_data(sky->radiance);
							sky->radiance = 0;
						}
						GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: detach incomplete panorama cubemap face");
						use_fbo = false;
						break;
					}

					const Basis face_basis = Basis::looking_at(FACE_NORMALS[i], FACE_UP[i]).transposed();
					_draw_panorama_sky_dome(material_data->panorama_state, face_proj, face_basis, 1.0f, 1.0f);
					_budget_record_geometry(RS::PRIMITIVE_TRIANGLES, sky_globals.panorama_index_count);
				}
			}

			if (update_single_frame || !use_fbo) {
				sky->processing_layer = MAX_SKY_PROCESSING_LAYERS;
			} else {
				sky->processing_layer++;
			}

			if (sky->processing_layer >= MAX_SKY_PROCESSING_LAYERS) {
				if (use_fbo && GLES1_CONFIG->support_generate_mipmap) {
					if (GLES1_CONFIG->max_texture_units > 1) {
						glActiveTexture(GL_TEXTURE0);
					}
					glBindTexture(GL_TEXTURE_CUBE_MAP, sky->radiance);
					glGenerateMipmapOES(GL_TEXTURE_CUBE_MAP_OES);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: panorama glGenerateMipmapOES");

					if (sky->mipmap_count > 0) {
						GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
					}

					glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: panorama unbind cubemap");
				}

				sky->processing_layer = MAX_SKY_PROCESSING_LAYERS + 1;
				sky->baked_exposure = p_sky_energy_multiplier;
				sky->reflection_dirty = false;
			}

			if (fbo_bound) {
				GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: panorama restore GL state");
			}
			return;
		}

		// Pull sky parameters
		Color sky_top_color = sky->sky_top_color;
		Color sky_horizon_color = sky->sky_horizon_color;
		float sky_curve = sky->sky_curve;
		float sky_energy = sky->sky_energy;

		Color ground_bottom_color = sky->ground_bottom_color;
		Color ground_horizon_color = sky->ground_horizon_color;
		float ground_curve = sky->ground_curve;
		float ground_energy = sky->ground_energy;

		float exposure = sky->exposure;

		sky_curve = MAX(sky_curve, 0.0001f);
		ground_curve = MAX(ground_curve, 0.0001f);

		// Only perform CPU math on the very first layer of processing.
		if (sky->processing_layer == 0) {
			if (material_data->physical_state) {
				_update_physical_sky_radiance(sky, material_data->physical_state);
			} else {
				// Average the sky colour

				Color sky_top = sky_top_color * sky_energy;
				Color sky_horizon = sky_horizon_color * sky_energy;
				Color ground_horizon = ground_horizon_color * ground_energy;
				Color ground_bottom = ground_bottom_color * ground_energy;

				sky->ambient_fallback = (sky_top + sky_horizon + ground_horizon + ground_bottom) * (0.25f * exposure);

				for (int i = 0; i < MAX_SKY_PROCESSING_LAYERS; i++) {
					for (int v = 0; v < NUM_VERTICES; v++) {
						Vector3 cube_normal;
						cube_normal.x = sky_globals.radiance_uvw[(i * NUM_VERTICES + v) * 3 + 0];
						cube_normal.y = sky_globals.radiance_uvw[(i * NUM_VERTICES + v) * 3 + 1];
						cube_normal.z = sky_globals.radiance_uvw[(i * NUM_VERTICES + v) * 3 + 2];

						Color c;
						float v_angle = Math::acos(CLAMP(cube_normal.y, -1.0f, 1.0f));

						if (cube_normal.y >= 0.0f) {
							float c_val = 1.0f - (v_angle / (Math_PI * 0.5f));
							float blend = CLAMP(1.0f - Math::pow(1.0f - c_val, 1.0f / sky_curve), 0.0f, 1.0f);
							c = sky_horizon_color.lerp(sky_top_color, blend) * sky_energy;
						} else {
							float c_val = (v_angle - (Math_PI * 0.5f)) / (Math_PI * 0.5f);
							float blend = CLAMP(1.0f - Math::pow(1.0f - c_val, 1.0f / ground_curve), 0.0f, 1.0f);
							c = ground_horizon_color.lerp(ground_bottom_color, blend) * ground_energy;
						}

						c *= exposure;

						int color_offset = (i * NUM_VERTICES + v) * 4;
						sky_globals.radiance_colors[color_offset + 0] = uint8_t(CLAMP(c.r * 255.0f, 0.0f, 255.0f));
						sky_globals.radiance_colors[color_offset + 1] = uint8_t(CLAMP(c.g * 255.0f, 0.0f, 255.0f));
						sky_globals.radiance_colors[color_offset + 2] = uint8_t(CLAMP(c.b * 255.0f, 0.0f, 255.0f));
						sky_globals.radiance_colors[color_offset + 3] = 255;
					}
				}
			}

			if (GLES1_CONFIG->support_vbo && sky_globals.radiance_colors_vbo != 0) {
				glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_colors_vbo);
				glBufferSubData(GL_ARRAY_BUFFER, 0, 6 * NUM_VERTICES * 4 * sizeof(uint8_t), sky_globals.radiance_colors);
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}
		}

		if (use_fbo) {
			int first_face = 0;
			int last_face = 5;

			if (!update_single_frame) {
				first_face = sky->processing_layer;
				last_face = sky->processing_layer;
			}

			if (sky->processing_layer < MAX_SKY_PROCESSING_LAYERS) {
				for (int i = first_face; i <= last_face; i++) {
					glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, sky->radiance, 0);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: glFramebufferTexture2DOES");

					GLenum status = glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES);
					if (status != GL_FRAMEBUFFER_COMPLETE_OES) {
						glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, 0);
						if (sky->radiance != 0) {
							GLES1::Utilities::get_singleton()->texture_free_data(sky->radiance);
							sky->radiance = 0;
						}
						GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: detach incomplete cubemap face");
						use_fbo = false;
						break;
					}

					const GLenum coord_type = _gl_is_fixed_coord_type();
					LocalVector<GLES1::GLfixed_t> face_verts_x;
					LocalVector<GLES1::GLfixed_t> face_uvw_x;

					if (GLES1_CONFIG->support_vbo) {
						glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_verts_vbo);
						glVertexPointer(2, coord_type, 0, (void *)(uintptr_t)(i * NUM_VERTICES * 2 * sizeof(float)));

						glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_uvw_vbo);
						glTexCoordPointer(3, coord_type, 0, (void *)(uintptr_t)(i * NUM_VERTICES * 3 * sizeof(float)));

						glBindBuffer(GL_ARRAY_BUFFER, sky_globals.radiance_colors_vbo);
						glColorPointer(4, GL_UNSIGNED_BYTE, 0, (void *)(uintptr_t)(i * NUM_VERTICES * 4 * sizeof(uint8_t)));
					} else {
						if (RasterizerGLES1::is_cl()) {
							face_verts_x.resize(NUM_VERTICES * 2);
							const float *src_v = sky_globals.radiance_verts + (i * NUM_VERTICES * 2);
							for (int k = 0; k < NUM_VERTICES * 2; k++) {
								face_verts_x[k] = _gl_float_to_fixed16(src_v[k]);
							}
							face_uvw_x.resize(NUM_VERTICES * 3);
							const float *src_u = sky_globals.radiance_uvw + (i * NUM_VERTICES * 3);
							for (int k = 0; k < NUM_VERTICES * 3; k++) {
								face_uvw_x[k] = _gl_float_to_fixed16(src_u[k]);
							}
							glVertexPointer(2, GL_FIXED, 0, face_verts_x.ptr());
							glTexCoordPointer(3, GL_FIXED, 0, face_uvw_x.ptr());
						} else {
							glVertexPointer(2, GL_FLOAT, 0, sky_globals.radiance_verts + (i * NUM_VERTICES * 2));
							glTexCoordPointer(3, GL_FLOAT, 0, sky_globals.radiance_uvw + (i * NUM_VERTICES * 3));
						}
						glColorPointer(4, GL_UNSIGNED_BYTE, 0, sky_globals.radiance_colors + (i * NUM_VERTICES * 4));
					}

					glDrawArrays(GL_TRIANGLES, 0, NUM_VERTICES);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: glDrawArrays");

					if (sky_globals.directional_light_count > 0) {
						static const Vector3 FACE_NORMALS[6] = {
							Vector3(+1, 0, 0), Vector3(-1, 0, 0), Vector3(0, +1, 0),
							Vector3(0, -1, 0), Vector3(0, 0, +1), Vector3(0, 0, -1)
						};
						static const Vector3 FACE_UP[6] = {
							Vector3(0, -1, 0), Vector3(0, -1, 0), Vector3(0, 0, +1),
							Vector3(0, 0, -1), Vector3(0, -1, 0), Vector3(0, -1, 0)
						};

						Projection face_proj;
						face_proj.set_perspective(90.0f, 1.0f, 0.01f, 10.0f);
						Transform3D face_view(Basis::looking_at(FACE_NORMALS[i], FACE_UP[i]).transposed(), Vector3());

						GLMatrixScope sun_proj_scope(GL_PROJECTION);
						GLES1::Router::load_matrix(_gl_load_projection(face_proj));

						GLMatrixScope sun_mod_scope(GL_MODELVIEW);
						GLES1::Router::load_matrix(_gl_load_transform(face_view));

						_draw_sky_suns(sky, 1.0f, 1.0f);
						_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_COLOR | GL_CLIENT_STATE_TEXCOORD);
					}
				}
			}

			_gl_set_client_states(0);
			if (GLES1_CONFIG->support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
			}
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: VBO cleanup");
		} // end use_fbo

		if (update_single_frame || !use_fbo) {
			sky->processing_layer = MAX_SKY_PROCESSING_LAYERS;
		} else {
			sky->processing_layer++;
		}

		if (sky->processing_layer >= MAX_SKY_PROCESSING_LAYERS) {
			if (use_fbo && GLES1_CONFIG->support_generate_mipmap) {
				// Native cubemap LODs
				if (GLES1_CONFIG->max_texture_units > 1) {
					glActiveTexture(GL_TEXTURE0);
				}
				glBindTexture(GL_TEXTURE_CUBE_MAP, sky->radiance);
				glGenerateMipmapOES(GL_TEXTURE_CUBE_MAP_OES);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: glGenerateMipmapOES");

				if (sky->mipmap_count > 0) {
					GLES1::Router::tex_parameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
				}

				glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: unbind cubemap");
			}

			sky->processing_layer = MAX_SKY_PROCESSING_LAYERS + 1;
			sky->baked_exposure = p_sky_energy_multiplier;
			sky->reflection_dirty = false;
		}

		if (fbo_bound) {
			// Restore
			GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_update_sky_radiance: restore GL state");
		}

	} else {
		if (sky_mode == RS::SKY_MODE_INCREMENTAL && sky->processing_layer < MAX_SKY_PROCESSING_LAYERS) {
			sky->processing_layer++;
		}
	}
}

Ref<Image> RasterizerSceneGLES1::sky_bake_panorama(RID p_sky, float p_energy, bool p_bake_irradiance, const Size2i &p_size) {
	if (!GLES1_CONFIG->support_fbo) {
		return Ref<Image>();
	}

	Sky *sky = sky_owner.get_or_null(p_sky);
	if (!sky) {
		return Ref<Image>();
	}

	_update_dirty_skys();

	if (sky->radiance == 0) {
		return Ref<Image>();
	}

	GLES1::CopyEffects *copy_effects = GLES1::CopyEffects::get_singleton();
	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	if (!copy_effects) {
		return Ref<Image>();
	}

	GLuint rad_tex = 0;
	glGenTextures(1, &rad_tex);
	glBindTexture(GL_TEXTURE_2D, rad_tex);

	bool use_float = false; // Config fallback to unsigned byte as default for GLES1 portability.
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p_size.width, p_size.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	GLES1::Utilities::get_singleton()->texture_allocated_data(rad_tex, p_size.width * p_size.height * 4, "Temp sky panorama");
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glTexImage2D");

	GLint prev_fbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES, &prev_fbo);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glGetIntegerv GL_FRAMEBUFFER_BINDING_OES");

	GLuint rad_fbo = 0;
	glGenFramebuffersOES(1, &rad_fbo);
	texture_storage->bind_framebuffer(rad_fbo);
	glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_2D, rad_tex, 0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glFramebufferTexture2DOES");

	GLenum status = glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES);
	if (status != GL_FRAMEBUFFER_COMPLETE_OES) {
		texture_storage->bind_framebuffer(prev_fbo);
		glDeleteFramebuffersOES(1, &rad_fbo);
		GLES1::Utilities::get_singleton()->texture_free_data(rad_tex);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: cleanup incomplete FBO");
		return Ref<Image>();
	}

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glBindTexture(GL_TEXTURE_CUBE_MAP, sky->radiance);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glBindTexture");

	GLint prev_viewport[4];
	glGetIntegerv(GL_VIEWPORT, prev_viewport);
	glViewport(0, 0, p_size.width, p_size.height);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glViewport");

	GLES1::Router::clear_color(0.0, 0.0, 0.0, 1.0);
	glClear(GL_COLOR_BUFFER_BIT);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glClear");

	copy_effects->copy_cube_to_panorama(p_bake_irradiance ? float(sky->mipmap_count) : 0.0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: copy_cube_to_panorama");

	glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: unbind cubemap");

	texture_storage->bind_framebuffer(prev_fbo);
	glDeleteFramebuffersOES(1, &rad_fbo);
	glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: restore GL state");

	RID tex_rid = GLES1::TextureStorage::get_singleton()->texture_allocate();
	GLES1::Texture *existing_tex = GLES1::TextureStorage::get_singleton()->get_texture(tex_rid);
	if (existing_tex && existing_tex->tex_id != 0) {
		glDeleteTextures(1, &existing_tex->tex_id);
		existing_tex->tex_id = 0;
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::sky_bake_panorama: glDeleteTextures dummy shell");
	}

	{
		GLES1::Texture texture;
		texture.width = p_size.width;
		texture.height = p_size.height;
		texture.alloc_width = p_size.width;
		texture.alloc_height = p_size.height;
		if (use_float && GLES1_CONFIG->float_texture_supported) {
			texture.format = Image::FORMAT_RGBF;
			texture.real_format = Image::FORMAT_RGBF;
			texture.gl_type_cache = GL_FLOAT;
		} else {
			texture.format = Image::FORMAT_RGB8;
			texture.real_format = Image::FORMAT_RGB8;
			texture.gl_type_cache = GL_UNSIGNED_BYTE;
		}
		texture.gl_format_cache = GL_RGBA;
		texture.type = GLES1::Texture::TYPE_2D;
		texture.target = GL_TEXTURE_2D;
		texture.active = true;
		texture.tex_id = rad_tex;
		texture.is_render_target = true; // HACK: Prevent TextureStorage from retaining a cached copy of the texture.
		GLES1::TextureStorage::get_singleton()->texture_2d_initialize_from_texture(tex_rid, texture);
	}

	Ref<Image> img = GLES1::TextureStorage::get_singleton()->texture_2d_get(tex_rid);
	GLES1::Utilities::get_singleton()->texture_free_data(rad_tex);

	GLES1::Texture *texture = GLES1::TextureStorage::get_singleton()->get_texture(tex_rid);
	if (texture) {
		texture->is_render_target = false; // HACK: Avoid an error when freeing the texture.
		texture->tex_id = 0;
	}
	GLES1::TextureStorage::get_singleton()->texture_free(tex_rid);

	if (img.is_valid()) {
		for (int i = 0; i < p_size.width; i++) {
			for (int j = 0; j < p_size.height; j++) {
				img->set_pixel(i, j, img->get_pixel(i, j) * p_energy);
			}
		}
	}
	return img;
}

/* ENVIRONMENT API */

void RasterizerSceneGLES1::environment_glow_set_use_bicubic_upscale(bool p_enable) {
	glow_bicubic_upscale = p_enable;
}

void RasterizerSceneGLES1::environment_set_ssr_roughness_quality(RS::EnvironmentSSRRoughnessQuality p_quality) {
}

void RasterizerSceneGLES1::environment_set_ssao_quality(RS::EnvironmentSSAOQuality p_quality, bool p_half_size, float p_adaptive_target, int p_blur_passes, float p_fadeout_from, float p_fadeout_to) {
	ssao_quality = p_quality;
}

void RasterizerSceneGLES1::environment_set_ssil_quality(RS::EnvironmentSSILQuality p_quality, bool p_half_size, float p_adaptive_target, int p_blur_passes, float p_fadeout_from, float p_fadeout_to) {
}

void RasterizerSceneGLES1::environment_set_sdfgi_ray_count(RS::EnvironmentSDFGIRayCount p_ray_count) {
}

void RasterizerSceneGLES1::environment_set_sdfgi_frames_to_converge(RS::EnvironmentSDFGIFramesToConverge p_frames) {
}

void RasterizerSceneGLES1::environment_set_sdfgi_frames_to_update_light(RS::EnvironmentSDFGIFramesToUpdateLight p_update) {
}

void RasterizerSceneGLES1::environment_set_volumetric_fog_volume_size(int p_size, int p_depth) {
}

void RasterizerSceneGLES1::environment_set_volumetric_fog_filter_active(bool p_enable) {
}

Ref<Image> RasterizerSceneGLES1::environment_bake_panorama(RID p_env, bool p_bake_irradiance, const Size2i &p_size) {
	ERR_FAIL_COND_V(!is_environment(p_env), Ref<Image>());

	RS::EnvironmentBG environment_background = environment_get_background(p_env);

	if (environment_background == RS::ENV_BG_CAMERA_FEED || environment_background == RS::ENV_BG_CANVAS || environment_background == RS::ENV_BG_KEEP) {
		return Ref<Image>(); // Nothing to bake.
	}

	RS::EnvironmentAmbientSource ambient_source = environment_get_ambient_source(p_env);

	bool use_ambient_light = false;
	bool use_cube_map = false;
	if (ambient_source == RS::ENV_AMBIENT_SOURCE_BG && (environment_background == RS::ENV_BG_CLEAR_COLOR || environment_background == RS::ENV_BG_COLOR)) {
		use_ambient_light = true;
	} else {
		use_cube_map = (ambient_source == RS::ENV_AMBIENT_SOURCE_BG && environment_background == RS::ENV_BG_SKY) || ambient_source == RS::ENV_AMBIENT_SOURCE_SKY;
		use_ambient_light = use_cube_map || ambient_source == RS::ENV_AMBIENT_SOURCE_COLOR;
	}

	use_cube_map = use_cube_map || (environment_background == RS::ENV_BG_SKY && environment_get_sky(p_env).is_valid());

	Color ambient_color;
	float ambient_color_sky_mix = 0.0;
	if (use_ambient_light) {
		ambient_color_sky_mix = environment_get_ambient_sky_contribution(p_env);
		const float ambient_energy = environment_get_ambient_light_energy(p_env);
		ambient_color = environment_get_ambient_light(p_env).srgb_to_linear() * ambient_energy;
	}

	if (use_cube_map) {
		Ref<Image> panorama = sky_bake_panorama(environment_get_sky(p_env), environment_get_bg_energy_multiplier(p_env), p_bake_irradiance, p_size);
		if (use_ambient_light) {
			for (int x = 0; x < p_size.width; x++) {
				for (int y = 0; y < p_size.height; y++) {
					panorama->set_pixel(x, y, ambient_color.lerp(panorama->get_pixel(x, y), ambient_color_sky_mix));
				}
			}
		}
		return panorama;
	} else {
		const float bg_energy_multiplier = environment_get_bg_energy_multiplier(p_env);
		Color panorama_color = ((environment_background == RS::ENV_BG_CLEAR_COLOR) ? RSG::texture_storage->get_default_clear_color() : environment_get_bg_color(p_env));
		panorama_color = panorama_color.srgb_to_linear() * bg_energy_multiplier;

		if (use_ambient_light) {
			panorama_color = ambient_color.lerp(panorama_color, ambient_color_sky_mix);
		}

		Ref<Image> panorama = Image::create_empty(p_size.width, p_size.height, false, Image::FORMAT_RGBAF);
		panorama->fill(panorama_color);
		return panorama;
	}
}

void RasterizerSceneGLES1::positional_soft_shadow_filter_set_quality(RS::ShadowQuality p_quality) {
	scene_state.positional_shadow_quality = p_quality;
}

void RasterizerSceneGLES1::directional_soft_shadow_filter_set_quality(RS::ShadowQuality p_quality) {
	scene_state.directional_shadow_quality = p_quality;
}

RID RasterizerSceneGLES1::fog_volume_instance_create(RID p_fog_volume) {
	return RID();
}

void RasterizerSceneGLES1::fog_volume_instance_set_transform(RID p_fog_volume_instance, const Transform3D &p_transform) {
}

void RasterizerSceneGLES1::fog_volume_instance_set_active(RID p_fog_volume_instance, bool p_active) {
}

RID RasterizerSceneGLES1::fog_volume_instance_get_volume(RID p_fog_volume_instance) const {
	return RID();
}

Vector3 RasterizerSceneGLES1::fog_volume_instance_get_position(RID p_fog_volume_instance) const {
	return Vector3();
}

RID RasterizerSceneGLES1::voxel_gi_instance_create(RID p_voxel_gi) {
	return RID();
}

void RasterizerSceneGLES1::voxel_gi_instance_set_transform_to_data(RID p_probe, const Transform3D &p_xform) {
}

bool RasterizerSceneGLES1::voxel_gi_needs_update(RID p_probe) const {
	return false;
}

void RasterizerSceneGLES1::voxel_gi_update(RID p_probe, bool p_update_light_instances, const Vector<RID> &p_light_instances, const PagedArray<RenderGeometryInstance *> &p_dynamic_objects) {
}

void RasterizerSceneGLES1::voxel_gi_set_quality(RS::VoxelGIQuality) {
}

/* BATCH API */

void RasterizerSceneGLES1::scene_render_items_implementation(GeometryInstanceSurface **p_surfaces, int p_count, const Transform3D &p_camera_transform, bool p_transparent) {
	for (int i = 0; i < p_count; i++) {
		// Skip depth-only pre-pass surfaces during the opaque color pass.
		if (
			bdata.pass_mode == PASS_MODE_COLOR &&
			!(p_surfaces[i]->flags & GeometryInstanceSurface::FLAG_PASS_OPAQUE)
		) {
			continue;
		}
		render_single_item_immediate(p_surfaces[i]);
	}
}

void RasterizerSceneGLES1::batch_get_hardware_limits(BatchType::BatchLimits &r_limits) {
	// Default values
	r_limits.max_vertices_per_buffer = BatchType::MAX_VERTICES_32;
	r_limits.max_indices_per_buffer = 131072U;
	r_limits.max_vbo_bytes = 2U * 1024U * 1024U;

	// Respect the driver's reported element limits so no
	// draw call triggers driver VBO splitting.
	if (GLES1_CONFIG->max_elements_vertices > 0) {
		r_limits.max_vertices_per_buffer = MIN(r_limits.max_vertices_per_buffer, static_cast<uint32_t>(GLES1_CONFIG->max_elements_vertices));
	}
	if (GLES1_CONFIG->max_elements_indices > 0) {
		r_limits.max_indices_per_buffer = MIN(r_limits.max_indices_per_buffer, static_cast<uint32_t>(GLES1_CONFIG->max_elements_indices));
	}
	r_limits.max_vbo_bytes = 2U * 1024U * 1024U;

	// For GLES1 we do stuff manually via CPU-side transforms,
	// so BRI groups are not constrained by hardware matrix palette capacity.
	r_limits.max_matrix_palette_vectors = 0xFFFFFF;
}

void RasterizerSceneGLES1::batch_get_instance_geometry_capacity(const GeometryInstanceSurface *p_surface, uint32_t &r_vertex_count, uint32_t &r_index_count) {
	r_vertex_count = p_surface->vertex_cache.size();
	r_index_count = p_surface->index_cache.size();

	// Ensure unindexed geometry does not starve the index buffer requirement.
	if (r_index_count == 0) {
		r_index_count = r_vertex_count;
	}
}

float RasterizerSceneGLES1::batch_get_item_depth(const GeometryInstanceSurface *p_surface, const Transform3D &p_camera_transform) {
	// Planar depth: Dot product of the camera's look vector
	// and the vector to the object's centre
	Vector3 look_vector = -p_camera_transform.basis.get_column(2);

	Vector3 center = p_surface->owner->transform.origin;
	if (p_surface->owner->use_aabb_center) {
		center = p_surface->owner->transformed_aabb.position + (p_surface->owner->transformed_aabb.size * 0.5f);
	}

	Vector3 to_object = center - p_camera_transform.origin;
	return look_vector.dot(to_object) - p_surface->owner->sorting_offset;
}

uint64_t RasterizerSceneGLES1::_batch_compute_canonical_material_id(const GLES1::SceneMaterialData *p_material, const GLES1::SceneShaderData *p_shader) const {
	if (!p_material) {
		return 0;
	}
	constexpr uint64_t MAGIC_MASK_BIT = 0xFFFFFULL;
	const uint64_t default_id = static_cast<uint64_t>((uintptr_t)p_material >> 4) & MAGIC_MASK_BIT;

	if (bdata.pass_mode == PASS_MODE_SHADOW) {
		return default_id;
	}

	// Only unify materials that use a standard approximation, do not use distance fade,
	// and have zero specular/emission so their sole per-material difference is base albedo
	// (which FORCE_BAKE_MODULATE bakes into Tier 2 vertex colors) and optional primary texture.
	if (
		p_material->use_distance_fade ||
		p_material->approx_type == GLES1::SceneMaterialData::APPROX_NONE ||
		!p_material->approx_data ||
		p_material->texture_cache.size() > 1 ||
		(p_shader && (p_shader->uses_alpha_clip || p_shader->uses_depth_prepass_alpha || p_shader->uses_discard))
	) {
		return default_id;
	}

	const GLES1::StandardMaterialState *state = static_cast<const GLES1::StandardMaterialState *>(p_material->approx_data);
	const bool has_non_zero_specular_or_emission = (
		state->specular[0] != 0.0f ||
		state->specular[1] != 0.0f ||
		state->specular[2] != 0.0f ||
		state->shininess != 0.0f ||
		state->emission[0] != 0.0f ||
		state->emission[1] != 0.0f ||
		state->emission[2] != 0.0f
	);
	if (has_non_zero_specular_or_emission) {
		return default_id;
	}

	const uint32_t unshaded_bit = (p_shader && p_shader->unshaded) ? 1U : 0U;
	const uint32_t depth_draw_bits = p_shader ? (static_cast<uint32_t>(p_shader->depth_draw) & 0x3U) : 0U;
	const uint32_t state_tag = (unshaded_bit << 2) | depth_draw_bits;

	if (p_material->texture_cache.is_empty()) {
		// Reserve canonical IDs 0xFFFF0..0xFFFF7 for untextured modulate-only materials.
		return static_cast<uint64_t>(0xFFFF0U | (state_tag & 0x7U));
	}

	// Single-texture material: mix the bound GL texture ID with the shading state tag.
	const uint64_t tex_id = p_material->texture_cache[0].get_id();
	uint32_t h = (tex_id * 2654435761U) ^ (state_tag * 2246822519U);
	h &= 0xFFFFFU;
	if (h == 0U || (h >= 0xFFFF0U && h <= 0xFFFF7U)) {
		h = 1U;
	}
	return static_cast<uint64_t>(h);
}

uint64_t RasterizerSceneGLES1::batch_get_state_hash(const GeometryInstanceSurface *p_surface) {
	const PassSurfaceState pass_state = _batch_resolve_pass_surface_state(p_surface);
	
	uint64_t hash = 0;
	// Bits 63-52:
	// - Cull mode
	// - Depth test
	// - Shader version ID + state mask
	// Overall 12 bits
	uint64_t cull_mode = static_cast<uint64_t>(pass_state.cull_mode);
	uint64_t depth_test = 0;
	if (pass_state.shader && pass_state.shader->depth_test == GLES1::SceneShaderData::DEPTH_TEST_ENABLED) {
		depth_test = 1;
	}
	uint64_t shader_id = pass_state.shader ? pass_state.shader->version.get_id() : 0;

	hash |= (cull_mode & 0x3) << 62; // Cull Mode
	hash |= (depth_test & 0x1) << 61; // Depth Test
	hash |= (shader_id & 0x1FF) << 52; // Shader ID + state mask

	// Bits 51-32: Material ID (texture bindings, uniform blocks, 20 bits)
	uint64_t mat_id = _batch_compute_canonical_material_id(pass_state.material, pass_state.shader);
	hash |= (mat_id & 0xFFFFF) << 32;

	// Bit 31: Has texture (1 bit)
	uint64_t has_texture = 0;
	if (bdata.pass_mode != PASS_MODE_SHADOW && pass_state.material && pass_state.material->texture_cache.size() > 0) {
		has_texture = 1;
	}
	hash |= (has_texture & 0x1) << 31;

	// Bits 30-16: Base Type (15 bits)
	uint64_t base_type = p_surface->owner->data->base_type;
	hash |= (base_type & 0x7FFF) << 16;

	// Bits 15-0: Primitive topology (16 bits)
	uint64_t primitive = p_surface->primitive;
	hash |= (primitive & 0xFFFF);

	return hash;
}

uint64_t RasterizerSceneGLES1::batch_get_light_pair_hash(const GeometryInstanceSurface *p_surface) const {
	// Only isolate by paired positional lights during color and shadow projection passes.
	if (
		!p_surface ||
		!p_surface->owner ||
		(bdata.pass_mode != PASS_MODE_COLOR &&
		 bdata.pass_mode != PASS_MODE_COLOR_TRANSPARENT &&
		 bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION)
	) {
		return 0ULL;
	}

	const GeometryInstanceGLES1 *owner = p_surface->owner;
	if (owner->omni_light_gl_cache.is_empty() && owner->spot_light_gl_cache.is_empty()) {
		return 0ULL;
	}

	// Order-independent hash over paired omni and spot light IDs
	// so meshes sharing identical light sets still merge.
	uint64_t xor_acc = 0ULL;
	uint64_t sum_acc = 0ULL;
	for (uint32_t i = 0; i < owner->omni_light_gl_cache.size(); i++) {
		const uint64_t h = BatchType::_fnv1a_64_mix(
			BatchType::FNV1A_64_OFFSET_BASIS,
			static_cast<uint64_t>(owner->omni_light_gl_cache[i]) | (1ULL << 32)
		);
		xor_acc ^= h;
		sum_acc += h;
	}
	for (uint32_t i = 0; i < owner->spot_light_gl_cache.size(); i++) {
		const uint64_t h = BatchType::_fnv1a_64_mix(
			BatchType::FNV1A_64_OFFSET_BASIS,
			static_cast<uint64_t>(owner->spot_light_gl_cache[i]) | (2ULL << 32)
		);
		xor_acc ^= h;
		sum_acc += h;
	}
	return BatchType::_fnv1a_64_mix(xor_acc, sum_acc);
}

uint32_t RasterizerSceneGLES1::batch_get_surface_flags(const GeometryInstanceSurface *p_surface) const {
	// Inspects the surface's mesh caches, shader requirements, and material approximation state
	// to build a bitmask of BatchFlags3D. Used during Stage 1 joining to determine the
	// minimal FVF tier needed for the batch.
	uint32_t flags = BatcherEnums::BTF_3D_NONE;

	GLES1::SceneShaderData *active_shader = _batch_resolve_pass_surface_state(p_surface).shader;

	const bool is_depth_pass = _batch_util_is_depth_pass();

	if (p_surface->owner && p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH) {
		flags |= BatcherEnums::BTF_3D_USES_INSTANCING;
		if (!is_depth_pass) {
			GLES1::MultiMesh *mm = GLES1::MeshStorage::get_singleton()->get_multimesh(p_surface->owner->data->base);
			if (mm && mm->uses_colors) {
				flags |= BatcherEnums::BTF_3D_USES_COLORS;
			}
		}
	}

	if (!is_depth_pass) {
		if (active_shader && active_shader->uses_color && !p_surface->color_cache.is_empty()) {
			flags |= BatcherEnums::BTF_3D_USES_COLORS;
		}

		if (!p_surface->uv2_cache.is_empty() || bdata.pass_mode == PASS_MODE_MATERIAL) {
			flags |= BatcherEnums::BTF_3D_USES_UV2;
			if (scene_state.current_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_NORMAL) {
				flags |= BatcherEnums::BTF_3D_USES_COLORS;
			}
		}

		if (!p_surface->tangent_cache.is_empty() && active_shader && active_shader->uses_tangent) {
			flags |= BatcherEnums::BTF_3D_USES_TANGENTS;
		}
	}

	if (
		active_shader &&
		(active_shader->uses_alpha_clip ||
		 active_shader->uses_depth_prepass_alpha ||
		 active_shader->uses_discard)
	) {
		flags |= BatcherEnums::BTF_3D_USES_ALPHA_CLIP;
		if (is_depth_pass && !p_surface->color_cache.is_empty() && active_shader->uses_color) {
			flags |= BatcherEnums::BTF_3D_USES_COLORS;
		}
	}

	if (active_shader && (active_shader->writes_modelview_or_projection || active_shader->uses_billboard_or_fixed_size())) {
		flags |= BatcherEnums::BTF_3D_PREVENT_VERTEX_BAKING | BatcherEnums::BTF_3D_PREVENT_ITEM_JOINING;
	}

	if (p_surface->distance_fade_alpha < 0.999f) {
		flags |= BatcherEnums::BTF_3D_PREVENT_ITEM_JOINING;
	}

	if (batch_requires_palette_fvf()) {
		flags |= BatcherEnums::BTF_3D_USES_SKINNING;
	}

	return flags;
}

RasterizerSceneGLES1::BatchType::BatchColor RasterizerSceneGLES1::batch_get_surface_modulate(const GeometryInstanceSurface *p_surface) const {
	BatchType::BatchColor col{};

	// For shadow passes, the value doesn't matter.
	if (_batch_util_is_depth_pass()) {
		col.set_white();
		return col;
	}

	// HACK: 0.6 (grey) is kind of a magic number here, but anything beyond it
	// blows out the brightness whenever 2+ default-material
	// meshes are joined into a multi-item batch and promoted to tier2.
	col.set(0.6f, 0.6f, 0.6f, 1.0f);

	GLES1::SceneMaterialData *active_material = _batch_resolve_pass_surface_state(p_surface).material;

	// Extract and quantise the material's base albedo color once per BItemRef3D
	// so Tier 1 (uncolored) and Tier 2+ (colored) vertices have pre-evaluated modulation.
	if (active_material) {
		GLES1::SceneMaterialData *spatial_material_data = static_cast<GLES1::SceneMaterialData *>(
			GLES1::MaterialStorage::get_singleton()->material_get_data(
				scene_globals.default_material,
				RS::SHADER_SPATIAL
			)
		);

		if (
			active_material->approx_type != GLES1::SceneMaterialData::APPROX_NONE &&
			active_material->approx_data
		) {
			const GLES1::StandardMaterialState *state = static_cast<const GLES1::StandardMaterialState *>(active_material->approx_data);
			col.set(state->albedo[0], state->albedo[1], state->albedo[2], state->albedo[3] * p_surface->distance_fade_alpha);
		} else if (active_material != spatial_material_data) {
			// Promote to white for this tier if our materials are different.
			col.set(1.0f, 1.0f, 1.0f, p_surface->distance_fade_alpha);
		} else if (p_surface->distance_fade_alpha < 0.999f) {
			// Set to our hacky grey if an alpha value != 1 (fully visible)
			col.set(0.6f, 0.6f, 0.6f, p_surface->distance_fade_alpha);
		}
	}
	return col;
}

GLES1::SceneMaterialData *RasterizerSceneGLES1::batch_get_material_data(const GeometryInstanceSurface *p_surface) {
	GLES1::SceneMaterialData *active_mat = _batch_resolve_pass_surface_state(p_surface).material;
	return active_mat;
}

bool RasterizerSceneGLES1::batch_can_use_single_mesh_draw(const GeometryInstanceSurface *p_surface) const {
	if (!p_surface || !p_surface->surface || !p_surface->owner) {
		return false;
	}
	// PASS_MODE_MATERIAL remaps UV2 coordinates into the XYZ vertex position stream on the CPU.
	if (bdata.pass_mode == PASS_MODE_MATERIAL) {
		return false;
	}
	if (batch_requires_palette_fvf()) {
		return false;
	}

	// If the mesh has per-vertex colors AND a non-white material albedo approximation,
	// it requires CPU modulation (col_ptr[i] * mat_albedo) inside batch_fill_instance_tiered.
	const bool has_mesh_colors = (
		p_surface->shader &&
		p_surface->shader->uses_color &&
		!p_surface->color_cache.is_empty()
	);
	const bool has_mm_colors = (
		p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH &&
		GLES1::MeshStorage::get_singleton()->multimesh_uses_colors(p_surface->owner->data->base)
	);

	// Cannot combine per-vertex color arrays with per-instance
	// glColor4f without CPU vertex modulation.
	if (has_mesh_colors && has_mm_colors) {
		return false;
	}

	if (
		(has_mesh_colors || has_mm_colors) &&
		p_surface->material &&
		p_surface->material->approx_type != GLES1::SceneMaterialData::APPROX_NONE &&
		p_surface->material->approx_data
	) {
		const GLES1::StandardMaterialState *st = static_cast<const GLES1::StandardMaterialState *>(p_surface->material->approx_data);

		// Don't count white albedo
		if (
			st->albedo[0] != 1.0f ||
			st->albedo[1] != 1.0f ||
			st->albedo[2] != 1.0f ||
			st->albedo[3] != 1.0f
		) {
			return false;
		}
	}

	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();
	const uint32_t index_count = mesh_storage->mesh_surface_get_index_count(p_surface->surface, p_surface->lod_index);
	if (index_count > 0) {
		const GLenum index_type = mesh_storage->mesh_surface_get_index_type(p_surface->surface);
		if (index_type == GL_UNSIGNED_INT && !GLES1_CONFIG->support_32_bits_indices) {
			// Cannot perform if we don't support 32-bit indices
			return false;
		}
	}

	return true;
}

void RasterizerSceneGLES1::_batch_prepare_surface_world_cache(const GeometryInstanceSurface *p_surface, const BatchType::BItemRef3D &p_ref, BatchType::TransformMode3D p_effective_mode, bool p_need_tangents) {
	const uint32_t v_count = p_surface->vertex_cache.size();
	const Vector3 *pos_ptr = p_surface->vertex_cache.ptr();
	const Vector3 *norm_ptr = p_surface->normal_cache.size() > 0 ? p_surface->normal_cache.ptr() : nullptr;
	const float *tan_ptr = p_surface->tangent_cache.size() > 0 ? p_surface->tangent_cache.ptr() : nullptr;
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;

	const uint32_t xform_hash = BatchType::_hash_transform_3d(p_ref.transform);
	const bool cache_valid = (
		p_surface->cached_transform_hash == xform_hash &&
		p_surface->baked_world_cache.size() == v_count &&
		p_surface->cached_transform == p_ref.transform
	);

	if (!cache_valid) {
		p_surface->baked_world_cache.resize(v_count);
		BatchType::BatchVertex3DTier1 *RESTRICT cache_base = p_surface->baked_world_cache.ptr();
		for (uint32_t i = 0; i < v_count; i++) {
			_batch_transform_pos_norm(cache_base[i].pos, cache_base[i].normal, pos_ptr[i], norm_ptr, i, p_effective_mode, p_ref.transform, p_ref.normal_cofactor);
			if (uv_ptr) {
				cache_base[i].uv.set(uv_ptr[i]);
			} else {
				cache_base[i].uv.set(0.0f, 0.0f);
			}
		}
		p_surface->baked_tangent_cache.clear();
		p_surface->cached_transform = p_ref.transform;
		p_surface->cached_transform_hash = xform_hash;
	}

	if (p_need_tangents && p_surface->baked_tangent_cache.size() != v_count) {
		p_surface->baked_tangent_cache.resize(v_count);
		BatchType::BatchTangent *RESTRICT cache_tan = p_surface->baked_tangent_cache.ptr();
		const bool flip_handedness = (p_effective_mode != BatchType::TM_3D_NONE && p_ref.flip_winding);
		for (uint32_t i = 0; i < v_count; i++) {
			_batch_transform_tangent(cache_tan[i], tan_ptr, i, p_effective_mode, p_ref.transform, p_ref.normal_cofactor, flip_handedness);
		}
	}
}

void RasterizerSceneGLES1::batch_fill_instance_tiered(const BatchType::BItemRef3D &p_ref, uint8_t *r_bvs, uint16_t *r_inds, uint32_t p_start_vert, bool p_use_hardware_transform, uint32_t p_item_index) {
	// Writes transformed vertices directly into the interleaved target FVF tier.
	const GeometryInstanceSurface *p_surface = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!p_surface || !p_surface->surface) {
		return;
	}

	const PackedVector3Array &positions = p_surface->vertex_cache;
	if (positions.is_empty()) {
		return;
	}

	const uint32_t v_count = positions.size();
	const Vector3 *pos_ptr = positions.ptr();
	const Vector3 *norm_ptr = p_surface->normal_cache.size() > 0 ? p_surface->normal_cache.ptr() : nullptr;
	const float *tan_ptr = p_surface->tangent_cache.size() > 0 ? p_surface->tangent_cache.ptr() : nullptr;
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;
	const Vector2 *uv2_ptr = p_surface->uv2_cache.size() > 0 ? p_surface->uv2_cache.ptr() : nullptr;
	const Color *col_ptr = (p_surface->shader && p_surface->shader->uses_color && p_surface->color_cache.size() > 0) ? p_surface->color_cache.ptr() : nullptr;
	const PackedInt32Array &indices = p_surface->index_cache;

	const Color mat_albedo(
		p_ref.modulate.r / 255.0f,
		p_ref.modulate.g / 255.0f,
		p_ref.modulate.b / 255.0f,
		p_ref.modulate.a / 255.0f
	);

	const BatchType::TransformMode3D effective_mode = p_use_hardware_transform ? BatchType::TM_3D_NONE : p_ref.transform_mode;
	const uint8_t m_idx = static_cast<uint8_t>(p_item_index & 0xFF);

	if (bdata.pass_mode == PASS_MODE_MATERIAL) {
		const bool is_norm_pass = (scene_state.current_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_NORMAL) != 0;
		if (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE) {
			_batch_fill_material_tier(reinterpret_cast<BatchType::BatchVertex3DTier1 *>(r_bvs), v_count, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, is_norm_pass, p_ref, m_idx);
		} else if (bdata.fvf == BatcherEnums::FVF_3D_TIER2_COLOR) {
			_batch_fill_material_tier(reinterpret_cast<BatchType::BatchVertex3DTier2 *>(r_bvs), v_count, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, is_norm_pass, p_ref, m_idx);
		} else if (bdata.fvf == BatcherEnums::FVF_3D_TIER3_TANGENT) {
			_batch_fill_material_tier(reinterpret_cast<BatchType::BatchVertex3DTier3 *>(r_bvs), v_count, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, is_norm_pass, p_ref, m_idx);
		} else {
			_batch_fill_material_tier(reinterpret_cast<BatchType::BatchVertex3DTier4 *>(r_bvs), v_count, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, is_norm_pass, p_ref, m_idx);
		}
		_batch_fill_indices_single(r_inds, indices, v_count, p_start_vert);
		return;
	}

	const bool flip_winding = p_ref.flip_winding && (p_surface->primitive == RS::PRIMITIVE_TRIANGLES);
	const BatchType::BatchVertex3DTier1 *RESTRICT cache_base = nullptr;
	const BatchType::BatchTangent *RESTRICT cache_tan = nullptr;
	if (!p_use_hardware_transform) {
		_batch_prepare_surface_world_cache(p_surface, p_ref, effective_mode, bdata.fvf >= BatcherEnums::FVF_3D_TIER3_TANGENT);
		cache_base = p_surface->baked_world_cache.ptr();
		if (bdata.fvf >= BatcherEnums::FVF_3D_TIER3_TANGENT) {
			cache_tan = p_surface->baked_tangent_cache.ptr();
		}
		if (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE) {
			memcpy(r_bvs, cache_base, v_count * sizeof(BatchType::BatchVertex3DTier1));
			_batch_fill_indices_single(r_inds, indices, v_count, p_start_vert, flip_winding);
			return;
		}
	}

	if (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE) {
		_batch_fill_tier(reinterpret_cast<BatchType::BatchVertex3DTier1 *>(r_bvs), v_count, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, cache_base, cache_tan, p_ref, m_idx);
	} else if (bdata.fvf == BatcherEnums::FVF_3D_TIER2_COLOR) {
		_batch_fill_tier(reinterpret_cast<BatchType::BatchVertex3DTier2 *>(r_bvs), v_count, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, cache_base, cache_tan, p_ref, m_idx);
	} else if (bdata.fvf == BatcherEnums::FVF_3D_TIER3_TANGENT) {
		_batch_fill_tier(reinterpret_cast<BatchType::BatchVertex3DTier3 *>(r_bvs), v_count, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, cache_base, cache_tan, p_ref, m_idx);
	} else {
		_batch_fill_tier(reinterpret_cast<BatchType::BatchVertex3DTier4 *>(r_bvs), v_count, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, cache_base, cache_tan, p_ref, m_idx);
	}

	_batch_fill_indices_single(r_inds, indices, v_count, p_start_vert, flip_winding);
}

void RasterizerSceneGLES1::batch_fill_multimesh_tiered(const BatchType::BItemRef3D &p_ref, uint8_t *r_bvs, uint16_t *r_inds, uint32_t p_start_vert, bool p_use_hardware_transform, uint32_t p_item_index) {
	// Two-pass SoA MultiMesh expansion directly into interleaved unit_vertices.
	const GeometryInstanceSurface *p_surface = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!p_surface || !p_surface->surface || p_ref.instance_count == 0) {
		return;
	}

	const PackedVector3Array &positions = p_surface->vertex_cache;
	if (positions.is_empty()) {
		return;
	}

	const uint32_t v_count = positions.size();
	const Vector3 *pos_ptr = positions.ptr();
	const Vector3 *norm_ptr = p_surface->normal_cache.size() > 0 ? p_surface->normal_cache.ptr() : nullptr;
	const float *tan_ptr = p_surface->tangent_cache.size() > 0 ? p_surface->tangent_cache.ptr() : nullptr;
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;
	const Vector2 *uv2_ptr = p_surface->uv2_cache.size() > 0 ? p_surface->uv2_cache.ptr() : nullptr;
	const Color *col_ptr = p_surface->color_cache.size() > 0 ? p_surface->color_cache.ptr() : nullptr;
	const PackedInt32Array &indices = p_surface->index_cache;

	const int instances = p_ref.instance_count;
	MultiMeshInstanceData mm = _get_multimesh_data(p_surface);
	const bool is_multimesh = (p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH && mm.data != nullptr);
	const float *mm_chunk_data = is_multimesh ? (mm.data + (p_ref.instance_offset * mm.stride)) : nullptr;
	const bool need_normals = (norm_ptr != nullptr || tan_ptr != nullptr);

	// Sequential Pass 1: Pre-compute contiguous SoA streams of instance transforms,
	// inverse-transpose (cofactor) normal bases, and quantized colors before vertex expansion.
	bdata.multimesh_xform_soa.clear();
	bdata.multimesh_xform_soa.reserve(instances);

	LocalVector<Transform3D> &xform_stream = bdata.multimesh_xform_soa.get_stream<0>();
	LocalVector<Basis> &cofactor_stream = bdata.multimesh_xform_soa.get_stream<1>();
	LocalVector<BatchType::BatchColor> &color_stream = bdata.multimesh_xform_soa.get_stream<2>();
	LocalVector<BatchType::TransformMode3D> &mode_stream = bdata.multimesh_xform_soa.get_stream<3>();
	LocalVector<uint8_t> &flip_stream = bdata.multimesh_xform_soa.get_stream<4>();

	xform_stream.resize(instances);
	if (need_normals) {
		cofactor_stream.resize(instances);
	}
	color_stream.resize(instances);
	mode_stream.resize(instances);
	flip_stream.resize(instances);

	Transform3D *RESTRICT xform_dst = xform_stream.ptr();
	Basis *RESTRICT cofactor_dst = need_normals ? cofactor_stream.ptr() : nullptr;
	BatchType::BatchColor *RESTRICT color_dst = color_stream.ptr();
	BatchType::TransformMode3D *RESTRICT mode_dst = mode_stream.ptr();
	uint8_t *RESTRICT flip_dst = flip_stream.ptr();

	for (int inst = 0; inst < instances; inst++) {
		Transform3D xform;
		Color raw_color(1.0f, 1.0f, 1.0f, 1.0f);
		if (is_multimesh) {
			_gl_batch_decode_multimesh_instance(mm_chunk_data + (inst * mm.stride), mm.format, mm.uses_colors, mm.color_offset, xform, raw_color);
		} else if (p_surface->owner->data->base_type == RS::INSTANCE_PARTICLES) {
			xform = Transform3D();
		}

		const Transform3D world_xform = p_use_hardware_transform ? xform : (p_ref.transform * xform);
		float inv_scale = 1.0f;
		const BatchType::TransformMode3D mode = BatchType::_find_transform_mode_3d(world_xform, &inv_scale);
		const bool local_flip = (
			mode != BatchType::TM_3D_NONE &&
			mode != BatchType::TM_3D_TRANSLATE &&
			world_xform.basis.determinant() < 0.0f
		);
		xform_dst[inst] = world_xform;
		mode_dst[inst] = mode;
		flip_dst[inst] = static_cast<uint8_t>(local_flip);

		if (cofactor_dst) {
			if (mode == BatchType::TM_3D_UNIFORM_SCALE) {
				cofactor_dst[inst] = world_xform.basis * inv_scale;
			} else if (mode == BatchType::TM_3D_ALL) {
				cofactor_dst[inst] = BatchType::_compute_normal_cofactor(world_xform.basis);
				if (local_flip) {
					cofactor_dst[inst] = cofactor_dst[inst] * -1.0f;
				}
			} else {
				cofactor_dst[inst] = Basis();
			}
		}

		color_dst[inst].set(raw_color);
	}

	const uint8_t m_idx = static_cast<uint8_t>(p_item_index & 0xFF);

	// Sequential Pass 2: Populate aligned FVF staging buffer from contiguous SoA streams.
	if (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE) {
		_batch_fill_multimesh_tier(reinterpret_cast<BatchType::BatchVertex3DTier1 *>(r_bvs), instances, v_count, is_multimesh, mm.uses_colors, mm_chunk_data, mm.stride, mm.color_offset, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, xform_dst, mode_dst, cofactor_dst, color_dst, flip_dst, m_idx);
	} else if (bdata.fvf == BatcherEnums::FVF_3D_TIER2_COLOR) {
		_batch_fill_multimesh_tier(reinterpret_cast<BatchType::BatchVertex3DTier2 *>(r_bvs), instances, v_count, is_multimesh, mm.uses_colors, mm_chunk_data, mm.stride, mm.color_offset, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, xform_dst, mode_dst, cofactor_dst, color_dst, flip_dst, m_idx);
	} else if (bdata.fvf == BatcherEnums::FVF_3D_TIER3_TANGENT) {
		_batch_fill_multimesh_tier(reinterpret_cast<BatchType::BatchVertex3DTier3 *>(r_bvs), instances, v_count, is_multimesh, mm.uses_colors, mm_chunk_data, mm.stride, mm.color_offset, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, xform_dst, mode_dst, cofactor_dst, color_dst, flip_dst, m_idx);
	} else {
		_batch_fill_multimesh_tier(reinterpret_cast<BatchType::BatchVertex3DTier4 *>(r_bvs), instances, v_count, is_multimesh, mm.uses_colors, mm_chunk_data, mm.stride, mm.color_offset, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, xform_dst, mode_dst, cofactor_dst, color_dst, flip_dst, m_idx);
	}

	BatchType::_batch_apply_owner_winding_flip(flip_dst, instances, p_use_hardware_transform, p_ref.flip_winding, p_surface->primitive);
	_batch_fill_indices_multimesh(r_inds, indices, v_count, instances, p_start_vert, p_surface->primitive, flip_dst);
}

void RasterizerSceneGLES1::batch_fill_instance_depth(const BatchType::BItemRef3D &p_ref, uint8_t *r_bvs, uint16_t *r_inds, uint32_t p_start_vert, bool p_use_hardware_transform, uint32_t p_item_index) {
	// Packs minimal depth-only (16-byte) or alpha-tested depth (32-byte) vertices
	// directly into unit_vertices for shadow and depth pre-passes, bypassing normal/color/tangent streams.
	const GeometryInstanceSurface *p_surface = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	const PackedVector3Array &positions = p_surface->vertex_cache;
	if (positions.is_empty()) {
		return;
	}

	const uint32_t v_count = positions.size();
	const Vector3 *pos_ptr = positions.ptr();
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;
	const PackedInt32Array &indices = p_surface->index_cache;
	const BatchType::TransformMode3D effective_mode = p_use_hardware_transform ? BatchType::TM_3D_NONE : p_ref.transform_mode;
	const uint8_t m_idx = static_cast<uint8_t>(p_item_index);

	const uint32_t xform_hash = p_use_hardware_transform ? 0U : BatchType::_hash_transform_3d(p_ref.transform);
	const bool can_reuse_world_cache = (
		!p_use_hardware_transform &&
		p_surface->cached_transform_hash == xform_hash &&
		p_surface->baked_world_cache.size() == v_count &&
		p_surface->cached_transform == p_ref.transform
	);
	const BatchType::BatchVertex3DTier1 *RESTRICT world_cache = can_reuse_world_cache ? p_surface->baked_world_cache.ptr() : nullptr;

	const Color *col_ptr = (p_surface->shader && p_surface->shader->uses_color && p_surface->color_cache.size() > 0) ? p_surface->color_cache.ptr() : nullptr;

	if (_batch_util_is_depth_alpha_fvf(bdata.fvf)) {
		_batch_fill_depth(reinterpret_cast<BatchType::BatchVertex3DDepthAlphaMinimal *>(r_bvs), v_count, pos_ptr, uv_ptr, col_ptr, p_ref.modulate, world_cache, effective_mode, p_ref.transform, m_idx);
	} else {
		_batch_fill_depth(reinterpret_cast<BatchType::BatchVertex3DDepthMinimal *>(r_bvs), v_count, pos_ptr, uv_ptr, col_ptr, p_ref.modulate, world_cache, effective_mode, p_ref.transform, m_idx);
	}

	const bool flip_winding = p_ref.flip_winding && (p_surface->primitive == RS::PRIMITIVE_TRIANGLES);
	_batch_fill_indices_single(r_inds, indices, v_count, p_start_vert, flip_winding);
}

void RasterizerSceneGLES1::batch_fill_multimesh_depth(const BatchType::BItemRef3D &p_ref, uint8_t *r_bvs, uint16_t *r_inds, uint32_t p_start_vert, bool p_use_hardware_transform, uint32_t p_item_index) {
	// Expands MultiMesh instances directly into minimal depth-only (16-byte) or
	// alpha-tested depth (32-byte) vertices using per-instance TransformMode3D fast-paths.
	const GeometryInstanceSurface *p_surface = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!p_surface || !p_surface->surface || p_ref.instance_count == 0) {
		return;
	}

	const PackedVector3Array &positions = p_surface->vertex_cache;
	if (positions.is_empty()) {
		return;
	}

	const int instances = p_ref.instance_count;
	LocalVector<uint8_t> &flip_stream = bdata.multimesh_xform_soa.get_stream<4>();
	flip_stream.resize(instances);

	const uint32_t v_count = positions.size();
	const Vector3 *pos_ptr = positions.ptr();
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;
	const Color *col_ptr = (p_surface->shader && p_surface->shader->uses_color && p_surface->color_cache.size() > 0) ? p_surface->color_cache.ptr() : nullptr;
	const PackedInt32Array &indices = p_surface->index_cache;
	MultiMeshInstanceData mm = _get_multimesh_data(p_surface);
	const bool is_multimesh = (p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH && mm.data != nullptr);
	const float *mm_chunk_data = is_multimesh ? (mm.data + (p_ref.instance_offset * mm.stride)) : nullptr;
	const uint8_t m_idx = static_cast<uint8_t>(p_item_index);
	uint8_t *RESTRICT flip_dst = flip_stream.ptr();

	if (_batch_util_is_depth_alpha_fvf(bdata.fvf)) {
		_batch_fill_multimesh_depth_vertices(reinterpret_cast<BatchType::BatchVertex3DDepthAlphaMinimal *>(r_bvs), instances, v_count, is_multimesh, mm_chunk_data, mm.stride, mm.format, p_use_hardware_transform, p_ref.transform, pos_ptr, uv_ptr, col_ptr, p_ref.modulate, flip_dst, m_idx);
	} else {
		_batch_fill_multimesh_depth_vertices(reinterpret_cast<BatchType::BatchVertex3DDepthMinimal *>(r_bvs), instances, v_count, is_multimesh, mm_chunk_data, mm.stride, mm.format, p_use_hardware_transform, p_ref.transform, pos_ptr, uv_ptr, col_ptr, p_ref.modulate, flip_dst, m_idx);
	}

	BatchType::_batch_apply_owner_winding_flip(flip_dst, instances, p_use_hardware_transform, p_ref.flip_winding, p_surface->primitive);
	_batch_fill_indices_multimesh(r_inds, indices, v_count, instances, p_start_vert, p_surface->primitive, flip_dst);
}

void RasterizerSceneGLES1::batch_fill_mpi_template(const BatchType::BItemRef3D &p_ref, uint32_t p_palette_count, uint8_t *r_bvs, uint16_t *r_inds) {
	// Packs K local-space copies of the mesh tagged with matrix_index 0..K-1 into Tier 4 layout.
	const GeometryInstanceSurface *p_surface = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!p_surface || p_surface->vertex_cache.is_empty() || p_palette_count == 0) {
		return;
	}

	const uint32_t v_count = p_surface->vertex_cache.size();
	const Vector3 *pos_ptr = p_surface->vertex_cache.ptr();
	const Vector3 *norm_ptr = p_surface->normal_cache.size() > 0 ? p_surface->normal_cache.ptr() : nullptr;
	const float *tan_ptr = p_surface->tangent_cache.size() > 0 ? p_surface->tangent_cache.ptr() : nullptr;
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;
	const Vector2 *uv2_ptr = p_surface->uv2_cache.size() > 0 ? p_surface->uv2_cache.ptr() : nullptr;
	const Color *col_ptr = (p_surface->shader && p_surface->shader->uses_color && p_surface->color_cache.size() > 0) ? p_surface->color_cache.ptr() : nullptr;

	const Color mat_albedo(
		p_ref.modulate.r / 255.0f,
		p_ref.modulate.g / 255.0f,
		p_ref.modulate.b / 255.0f,
		p_ref.modulate.a / 255.0f
	);

	_batch_fill_mpi_tier(reinterpret_cast<BatchType::BatchVertex3DTier4 *>(r_bvs), p_palette_count, v_count, pos_ptr, norm_ptr, tan_ptr, uv_ptr, uv2_ptr, col_ptr, mat_albedo, p_ref.modulate);
	_batch_fill_indices_multimesh(r_inds, p_surface->index_cache, v_count, static_cast<int>(p_palette_count), 0, p_surface->primitive);
}

void RasterizerSceneGLES1::batch_fill_mpi_depth_template(const BatchType::BItemRef3D &p_ref, uint32_t p_palette_count, uint8_t *r_bvs, uint16_t *r_inds) {
	// Packs K local-space copies of the mesh tagged with matrix_index 0..K-1 into minimal depth layout.
	const GeometryInstanceSurface *p_surface = static_cast<const GeometryInstanceSurface *>(p_ref.surface);
	if (!p_surface || p_surface->vertex_cache.is_empty() || p_palette_count == 0) {
		return;
	}

	const uint32_t v_count = p_surface->vertex_cache.size();
	const Vector3 *pos_ptr = p_surface->vertex_cache.ptr();
	const Vector2 *uv_ptr = p_surface->uv_cache.size() > 0 ? p_surface->uv_cache.ptr() : nullptr;
	const Color *col_ptr = (p_surface->shader && p_surface->shader->uses_color && p_surface->color_cache.size() > 0) ? p_surface->color_cache.ptr() : nullptr;

	if (_batch_util_is_depth_alpha_fvf(bdata.fvf)) {
		_batch_fill_mpi_depth(reinterpret_cast<BatchType::BatchVertex3DDepthAlphaMinimal *>(r_bvs), p_palette_count, v_count, pos_ptr, uv_ptr, col_ptr, p_ref.modulate);
	} else {
		_batch_fill_mpi_depth(reinterpret_cast<BatchType::BatchVertex3DDepthMinimal *>(r_bvs), p_palette_count, v_count, pos_ptr, uv_ptr, col_ptr, p_ref.modulate);
	}
	_batch_fill_indices_multimesh(r_inds, p_surface->index_cache, v_count, static_cast<int>(p_palette_count), 0, p_surface->primitive);
}

bool RasterizerSceneGLES1::batch_try_reuse_cached_vbo_slot_3d(BatchType::Batch3D &r_batch, uint64_t p_content_hash) {
	// Don't reuse for Android emulators since they may not like
	// or speediness.
	if (!GLES1_CONFIG->support_vbo || GLES1_CONFIG->is_android_emulator || p_content_hash == 0) {
		return false;
	}

	// Fast-path: check current sequential slot cursor first.
	if (bdata.current_vbo_index < bdata.vbo_pool.size()) {
		const BatchType::VBOPool &pool = bdata.vbo_pool[bdata.current_vbo_index];
		if (pool.gl_vertex_buffer != 0 && pool.gl_index_buffer != 0) {
			if (bdata.current_vbo_slot_index < pool.cached_slots.size()) {
				const BatchType::CachedBatchSlot3D &slot = pool.cached_slots[bdata.current_vbo_slot_index];
				if (
					slot.content_hash == p_content_hash &&
					slot.vbo_byte_offset == bdata.current_vbo_byte_offset &&
					slot.ibo_byte_offset == bdata.current_ibo_byte_offset
				) {
					r_batch.use_transient_vbo = false;
					r_batch.vbo_index = bdata.current_vbo_index;
					r_batch.vbo_byte_offset = slot.vbo_byte_offset;
					r_batch.ibo_byte_offset = slot.ibo_byte_offset;
					r_batch.num_verts = slot.num_verts;
					r_batch.num_indices = slot.num_indices;
					r_batch.fvf = slot.fvf;
					r_batch.flags = slot.flags;

					bdata.vbo_pool[bdata.current_vbo_index].last_used_frame = RSG::rasterizer->get_frame_number();
					bdata.current_vbo_byte_offset += slot.aligned_vbo_bytes;
					bdata.current_ibo_byte_offset += slot.aligned_ibo_bytes;
					bdata.current_vbo_slot_index++;
					return true;
				}
			}
		}
	}

	// Search all existing valid VBO pools for any cached slot with matching the hash.
	// This allows 32-instance Tier 4 MultiMesh chunks and depth-reordered static batches
	// to share or reuse already-uploaded VBO data without re-uploading or invalidating the pool.
	const BatchType::CachedSlotLocation3D *loc = bdata.vbo_slot_lookup.find(p_content_hash);
	if (loc && loc->pool_index < bdata.vbo_pool.size()) {
		const uint32_t p = loc->pool_index;
		const uint32_t s = loc->slot_index;
		BatchType::VBOPool &search_pool = bdata.vbo_pool[p];

		if (
			search_pool.gl_vertex_buffer != 0 &&
			search_pool.gl_index_buffer != 0 &&
			s < search_pool.cached_slots.size() &&
			search_pool.cached_slots[s].content_hash == p_content_hash
		) {
			const BatchType::CachedBatchSlot3D &slot = search_pool.cached_slots[s];
			search_pool.last_used_frame = RSG::rasterizer->get_frame_number();
			r_batch.use_transient_vbo = false;
			r_batch.vbo_index = p;
			r_batch.vbo_byte_offset = slot.vbo_byte_offset;
			r_batch.ibo_byte_offset = slot.ibo_byte_offset;
			r_batch.num_verts = slot.num_verts;
			r_batch.num_indices = slot.num_indices;
			r_batch.fvf = slot.fvf;
			r_batch.flags = slot.flags;

			// Advance the write cursor past this slot if it resides in the active pool
			// so subsequent new uploads append cleanly after it.
			if (p == bdata.current_vbo_index && s >= bdata.current_vbo_slot_index) {
				bdata.current_vbo_byte_offset = slot.vbo_byte_offset + slot.aligned_vbo_bytes;
				bdata.current_ibo_byte_offset = slot.ibo_byte_offset + slot.aligned_ibo_bytes;
				bdata.current_vbo_slot_index = s + 1;
			} else if (p > bdata.current_vbo_index) {
				bdata.current_vbo_index = p;
				bdata.current_vbo_byte_offset = slot.vbo_byte_offset + slot.aligned_vbo_bytes;
				bdata.current_ibo_byte_offset = slot.ibo_byte_offset + slot.aligned_ibo_bytes;
				bdata.current_vbo_slot_index = s + 1;
			}
			return true;
		}

		// Cleanup for any stale lookup entry.
		bdata.vbo_slot_lookup.erase(p_content_hash);
	}

	return false;
}

bool RasterizerSceneGLES1::_batch_upload_buffers_3d(BatchType::Batch3D &r_batch, uint64_t p_content_hash) {
	const uint32_t max_vbo_bytes = bdata.hardware_limits.max_vbo_bytes;
	const uint32_t max_ibo_bytes = bdata.indices.max_size() * sizeof(uint16_t);
	const uint32_t bytes_to_upload = bdata.total_verts * bdata.unit_vertices.get_unit_size_bytes();
	const uint32_t indices_bytes_to_upload = bdata.total_indices * sizeof(uint16_t);
	const uint32_t aligned_vbo_bytes = (bytes_to_upload + 15U) & ~15U;
	const uint32_t aligned_ibo_bytes = (indices_bytes_to_upload + 3U) & ~3U;

	if (aligned_vbo_bytes > max_vbo_bytes || aligned_ibo_bytes > max_ibo_bytes) {
		return false;
	}

	// Convert staged 3D vertices to GLfixed on CL
	if (GLES1_CONFIG->is_common_lite && !GLES1_CONFIG->is_desktop_gl && bdata.total_verts > 0) {
		const BatchFVFOffsetsGLES1 ofs = _batch_util_get_fvf_offsets(bdata.fvf);
		const bool is_depth_only = _batch_util_is_depth_only_fvf(bdata.fvf);
		const bool has_uv = !is_depth_only;
		const bool has_weight = (
			bdata.fvf == BatcherEnums::FVF_3D_TIER4_PALETTE ||
			bdata.fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED ||
			_batch_util_is_depth_alpha_fvf(bdata.fvf)
		);
		_gl_convert_3d_batch_verts_to_fixed(
			const_cast<uint8_t *>(bdata.unit_vertices.get_data()),
			bdata.total_verts,
			bdata.unit_vertices.get_unit_size_bytes(),
			bdata.fvf,
			ofs.pos,
			ofs.uv,
			ofs.weight,
			has_uv,
			has_weight
		);
	}

	if (!GLES1_CONFIG->support_vbo) {
		const uint8_t *vbo_base = bdata.unit_vertices.get_data();
		const uint8_t *ibo_base = reinterpret_cast<const uint8_t *>(bdata.indices.get_data());
		if (!vbo_base || (indices_bytes_to_upload > 0 && !ibo_base)) {
			return false;
		}

		if (bdata.current_vbo_byte_offset == 0) {
			bdata.client_vbo_retain.clear();
		}
		if (bdata.current_ibo_byte_offset == 0) {
			bdata.client_ibo_retain.clear();
		}

		// Retain each batch's payload sequentially inside dedicated per-pass client buffers
		// so subsequent staging resets at offset 0 do not overwrite earlier batches during replay.
		if (
			bdata.current_vbo_byte_offset + aligned_vbo_bytes > max_vbo_bytes ||
			bdata.current_ibo_byte_offset + aligned_ibo_bytes > max_ibo_bytes
		) {
			bdata.current_vbo_byte_offset = 0;
			bdata.current_ibo_byte_offset = 0;
			bdata.client_vbo_retain.clear();
			bdata.client_ibo_retain.clear();
			bdata.client_buffer_wrapped = true;
		}

		if (bytes_to_upload > 0) {
			bdata.client_vbo_retain.resize(bdata.current_vbo_byte_offset + aligned_vbo_bytes);
			memcpy(bdata.client_vbo_retain.ptr() + bdata.current_vbo_byte_offset, vbo_base, bytes_to_upload);
		}
		if (indices_bytes_to_upload > 0) {
			bdata.client_ibo_retain.resize(bdata.current_ibo_byte_offset + aligned_ibo_bytes);
			memcpy(bdata.client_ibo_retain.ptr() + bdata.current_ibo_byte_offset, ibo_base, indices_bytes_to_upload);
		}

		r_batch.vbo_index = 0;
		r_batch.vbo_byte_offset = bdata.current_vbo_byte_offset;
		r_batch.ibo_byte_offset = bdata.current_ibo_byte_offset;
		bdata.current_vbo_byte_offset += aligned_vbo_bytes;
		bdata.current_ibo_byte_offset += aligned_ibo_bytes;
		return true;
	}

	// Route uncached/transient batches (content_hash == 0) into the fixed-size
	// per-frame transient ring buffer so one-off dynamic uploads never pollute
	// or grow the persistent VBO cache pool.
	if (p_content_hash == 0 && !GLES1_CONFIG->is_android_emulator) {
		// Advance to the next ring slab if this batch overflows the remaining space.
		if (
			(bdata.transient_vbo_byte_offset + aligned_vbo_bytes > max_vbo_bytes) ||
			(bdata.transient_ibo_byte_offset + aligned_ibo_bytes > max_ibo_bytes)
		) {
			bdata.transient_ring_advances_in_pass++;
			if (bdata.transient_ring_advances_in_pass >= BatchType::BatchData3D::TRANSIENT_RING_SIZE) {
				// Fixed-size transient ring exhausted for this pass. Demote to SMDD/SMSG.
				return false;
			}
			bdata.advance_transient_ring();
		}

		const uint32_t transient_slot_idx = bdata.transient_ring_frame_index;
		BatchType::VBOPool &ring = bdata.transient_vbo_ring[transient_slot_idx];

		// Lazily allocate the VBO/IBO pair for this frame's ring slot on first use.
		if (ring.gl_vertex_buffer == 0 || ring.gl_index_buffer == 0) {
			if (unlikely(!_batch_util_allocate_vbo_pool(ring, max_vbo_bytes, max_ibo_bytes, VRAM_DOMAIN_SCENE_TRANSIENT))) {
				return false;
			}
		}

		// Ring slots are already rotated per frame, upload directly.
		glBindBuffer(GL_ARRAY_BUFFER, ring.gl_vertex_buffer);
		const bool vbo_ok = _batch_buffer_orphan_and_upload_3d(max_vbo_bytes, bdata.transient_vbo_byte_offset, bytes_to_upload, bdata.unit_vertices.get_data(), GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true);

		bool ibo_ok = false;
		if (likely(vbo_ok)) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ring.gl_index_buffer);
			ibo_ok = _batch_buffer_orphan_and_upload_3d(max_ibo_bytes, bdata.transient_ibo_byte_offset, indices_bytes_to_upload, bdata.indices.get_data(), GL_ELEMENT_ARRAY_BUFFER, GL_DYNAMIC_DRAW, true);
		}

		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		if (unlikely(!vbo_ok || !ibo_ok)) {
			return false;
		}

		// Tag the batch to read from the active transient ring slot and advance cursors.
		r_batch.use_transient_vbo = true;
		r_batch.vbo_index = transient_slot_idx;
		r_batch.vbo_byte_offset = bdata.transient_vbo_byte_offset;
		r_batch.ibo_byte_offset = bdata.transient_ibo_byte_offset;
		bdata.transient_vbo_byte_offset += aligned_vbo_bytes;
		bdata.transient_ibo_byte_offset += aligned_ibo_bytes;
		return true;
	}

	r_batch.use_transient_vbo = false;
	if (GLES1_CONFIG->is_android_emulator) {
		bdata.current_vbo_byte_offset = 0;
		bdata.current_ibo_byte_offset = 0;
		bdata.current_vbo_slot_index = 0;
	} else {
		// If the current pool still has valid cached slots from earlier this frame or last frame,
		// append after the last cached slot.
		if (
			bdata.current_vbo_index < bdata.vbo_pool.size() &&
			bdata.current_vbo_slot_index < bdata.vbo_pool[bdata.current_vbo_index].cached_slots.size()
		) {
			const BatchType::VBOPool &cur_pool = bdata.vbo_pool[bdata.current_vbo_index];
			const BatchType::CachedBatchSlot3D &last_slot = cur_pool.cached_slots[cur_pool.cached_slots.size() - 1];
			bdata.current_vbo_byte_offset = last_slot.vbo_byte_offset + last_slot.aligned_vbo_bytes;
			bdata.current_ibo_byte_offset = last_slot.ibo_byte_offset + last_slot.aligned_ibo_bytes;
			bdata.current_vbo_slot_index = cur_pool.cached_slots.size();
		}

		while (
			bdata.current_vbo_index < bdata.vbo_pool.size() &&
			(bdata.current_vbo_byte_offset > 0 || bdata.current_ibo_byte_offset > 0) &&
			((bdata.current_vbo_byte_offset + aligned_vbo_bytes > max_vbo_bytes) ||
				(bdata.current_ibo_byte_offset + aligned_ibo_bytes > max_ibo_bytes))
		) {
			bdata.current_vbo_index++;
			if (bdata.current_vbo_index < bdata.vbo_pool.size() && bdata.vbo_pool[bdata.current_vbo_index].cached_slots.size() > 0) {
				const BatchType::VBOPool &next_pool = bdata.vbo_pool[bdata.current_vbo_index];
				const BatchType::CachedBatchSlot3D &last_slot = next_pool.cached_slots[next_pool.cached_slots.size() - 1];
				bdata.current_vbo_byte_offset = last_slot.vbo_byte_offset + last_slot.aligned_vbo_bytes;
				bdata.current_ibo_byte_offset = last_slot.ibo_byte_offset + last_slot.aligned_ibo_bytes;
				bdata.current_vbo_slot_index = next_pool.cached_slots.size();
			} else {
				bdata.current_vbo_byte_offset = 0;
				bdata.current_ibo_byte_offset = 0;
				bdata.current_vbo_slot_index = 0;
			}
		}
	}

	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
	const uint64_t current_frame = RSG::rasterizer->get_frame_number();
	const uint64_t slab_bytes = static_cast<uint64_t>(max_vbo_bytes) + static_cast<uint64_t>(max_ibo_bytes);
	bool pool_created = false;

	const bool needs_new_slab = (
		bdata.current_vbo_index >= bdata.vbo_pool.size() ||
		bdata.vbo_pool[bdata.current_vbo_index].gl_vertex_buffer == 0 ||
		bdata.vbo_pool[bdata.current_vbo_index].gl_index_buffer == 0
	);

	if (needs_new_slab && !GLES1_CONFIG->is_android_emulator) {
		if (!utils->vram_gov_can_allocate(VRAM_DOMAIN_SCENE_PERSISTENT, slab_bytes)) {
			const int lru_idx = bdata.find_lru_vbo_pool_prev_frame(current_frame);
			if (lru_idx >= 0) {
				// Recycle an already-allocated persistent slab from a previous frame in-place from offset 0.
				bdata.current_vbo_index = static_cast<uint32_t>(lru_idx);
				bdata.current_vbo_byte_offset = 0;
				bdata.current_ibo_byte_offset = 0;
				bdata.current_vbo_slot_index = 0;
				bdata.clear_pool_cached_slots(bdata.current_vbo_index);
			} else {
				// Every persistent slab is active in the current frame. Demote.
				return false;
			}
		} else if (bdata.current_vbo_index >= bdata.vbo_pool.size() && bdata.vbo_pool.size() >= BatchType::BatchData3D::SOFT_PERSISTENT_VBO_POOLS) {
			const int stale_idx = bdata.find_stale_vbo_pool(current_frame);
			if (stale_idx >= 0) {
				// Reclaim a stale persistent slab from offset 0.
				bdata.current_vbo_index = static_cast<uint32_t>(stale_idx);
				bdata.current_vbo_byte_offset = 0;
				bdata.current_ibo_byte_offset = 0;
				bdata.current_vbo_slot_index = 0;
				bdata.clear_pool_cached_slots(bdata.current_vbo_index);
			} else if (bdata.vbo_pool.size() >= BatchType::BatchData3D::HARD_PERSISTENT_VBO_POOLS) {
				const int lru_idx = bdata.find_lru_vbo_pool_prev_frame(current_frame);
				if (lru_idx >= 0) {
					bdata.current_vbo_index = static_cast<uint32_t>(lru_idx);
					bdata.current_vbo_byte_offset = 0;
					bdata.current_ibo_byte_offset = 0;
					bdata.current_vbo_slot_index = 0;
					bdata.clear_pool_cached_slots(bdata.current_vbo_index);
				} else {
					// All persistent slabs are active in the current frame. Demote.
					return false;
				}
			}
		}
	}

	if (bdata.current_vbo_index >= bdata.vbo_pool.size()) {
		BatchType::VBOPool new_pool{};
		if (unlikely(!_batch_util_allocate_vbo_pool(new_pool, max_vbo_bytes, max_ibo_bytes, VRAM_DOMAIN_SCENE_PERSISTENT))) {
			return false;
		}
		bdata.vbo_pool.push_back(new_pool);
		pool_created = true;
	}

	r_batch.vbo_index = bdata.current_vbo_index;
	r_batch.vbo_byte_offset = bdata.current_vbo_byte_offset;
	r_batch.ibo_byte_offset = bdata.current_ibo_byte_offset;
	BatchType::VBOPool &pool = bdata.vbo_pool[bdata.current_vbo_index];

	// Lazily reallocate VBO/IBO if this persistent slab was previously shrunk by stale eviction.
	if (unlikely(pool.gl_vertex_buffer == 0 || pool.gl_index_buffer == 0)) {
		if (unlikely(!_batch_util_allocate_vbo_pool(pool, max_vbo_bytes, max_ibo_bytes, VRAM_DOMAIN_SCENE_PERSISTENT))) {
			return false;
		}
		bdata.current_vbo_byte_offset = 0;
		bdata.current_ibo_byte_offset = 0;
		bdata.current_vbo_slot_index = 0;
		r_batch.vbo_byte_offset = 0;
		r_batch.ibo_byte_offset = 0;
		pool_created = true;
	}

	const bool is_sub_alloc = (
		!GLES1_CONFIG->is_android_emulator &&
		(pool_created || bdata.current_vbo_byte_offset > 0 || bdata.current_ibo_byte_offset > 0)
	);

	// If we overwrite from offset 0, all subsequent cached slots in this VBO are invalidated.
	if (!is_sub_alloc) {
		bdata.clear_pool_cached_slots(bdata.current_vbo_index);
	} else if (bdata.current_vbo_slot_index < pool.cached_slots.size()) {
		// A new upload at this offset invalidates any downstream cached slots that might overlap.
		bdata.clear_pool_cached_slots(bdata.current_vbo_index, bdata.current_vbo_slot_index);
	}

	const bool skip_orphan = !GLES1_CONFIG->is_android_emulator;

	// Upload the vertex buffer
	glBindBuffer(GL_ARRAY_BUFFER, pool.gl_vertex_buffer);
	uint32_t vbo_alloc = GLES1_CONFIG->is_android_emulator ? bytes_to_upload : max_vbo_bytes;
	const bool vbo_ok = _batch_buffer_orphan_and_upload_3d(vbo_alloc, r_batch.vbo_byte_offset, bytes_to_upload, bdata.unit_vertices.get_data(), GL_ARRAY_BUFFER, GL_DYNAMIC_DRAW, skip_orphan);

	// Upload the index buffer
	bool ibo_ok = false;
	if (likely(vbo_ok)) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pool.gl_index_buffer);
		uint32_t ibo_alloc = GLES1_CONFIG->is_android_emulator ? indices_bytes_to_upload : max_ibo_bytes;
		ibo_ok = _batch_buffer_orphan_and_upload_3d(ibo_alloc, r_batch.ibo_byte_offset, indices_bytes_to_upload, bdata.indices.get_data(), GL_ELEMENT_ARRAY_BUFFER, GL_DYNAMIC_DRAW, skip_orphan);
	}

	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_upload_buffers_3d: unbind buffers");

	if (unlikely(!vbo_ok || !ibo_ok)) {
		if (!is_sub_alloc) {
			bdata.clear_pool_cached_slots(bdata.current_vbo_index);
		} else if (bdata.current_vbo_slot_index < pool.cached_slots.size()) {
			bdata.clear_pool_cached_slots(bdata.current_vbo_index, bdata.current_vbo_slot_index);
		}
		return false;
	}

	if (GLES1_CONFIG->is_android_emulator) {
		// Not used on Android emulators so just advance the pointer.
		bdata.current_vbo_index++;
	} else {
		// Create the slot and add it to our cache
		BatchType::CachedBatchSlot3D slot{};
		slot.content_hash = p_content_hash;
		slot.vbo_byte_offset = r_batch.vbo_byte_offset;
		slot.ibo_byte_offset = r_batch.ibo_byte_offset;
		slot.aligned_vbo_bytes = aligned_vbo_bytes;
		slot.aligned_ibo_bytes = aligned_ibo_bytes;
		slot.num_verts = r_batch.num_verts;
		slot.num_indices = r_batch.num_indices;
		slot.fvf = r_batch.fvf;
		slot.flags = r_batch.flags;

		const uint32_t written_slot_index = bdata.current_vbo_slot_index;
		if (written_slot_index < pool.cached_slots.size()) {
			pool.cached_slots[written_slot_index] = slot;
		} else {
			pool.cached_slots.push_back(slot);
		}
		if (p_content_hash != 0) {
			bdata.vbo_slot_lookup.insert(
				p_content_hash,
				BatchType::CachedSlotLocation3D{ bdata.current_vbo_index, written_slot_index }
			);
		}
		pool.last_used_frame = current_frame;
		bdata.current_vbo_slot_index++;

		bdata.current_vbo_byte_offset += aligned_vbo_bytes;
		bdata.current_ibo_byte_offset += aligned_ibo_bytes;
	}

	return true;
}

_FORCE_INLINE_ bool RasterizerSceneGLES1::_batch_buffer_orphan_and_upload_3d(unsigned int p_buffer_size_bytes, unsigned int p_offset_bytes, unsigned int p_data_size_bytes, const void *p_data, GLenum p_target, GLenum p_usage, bool p_optional_orphan) const {
	ERR_FAIL_COND_V((p_offset_bytes + p_data_size_bytes) > p_buffer_size_bytes, false);
	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	if (!p_optional_orphan) {
		const uint64_t slab_headroom = (
			static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) +
			static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t))
		);
		if (GLES1_CONFIG->is_android_emulator && p_offset_bytes == 0 && p_buffer_size_bytes == p_data_size_bytes) {
			// Workaround: Buggy emulators crash or race on standard orphaning.
			// Passing the exact size and data directly to glBufferData forces a safe internal reallocation.
			glBufferData(p_target, p_buffer_size_bytes, p_data, p_usage);
			if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
				utils->vram_gov_report_oom(p_buffer_size_bytes, slab_headroom);
				return false;
			}
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_buffer_orphan_and_upload_3d: glBufferData emulator");
			return true;
		}
		glBufferData(p_target, p_buffer_size_bytes, nullptr, p_usage);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			utils->vram_gov_report_oom(p_buffer_size_bytes, slab_headroom);
			return false;
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_buffer_orphan_and_upload_3d: glBufferData orphan");
	}

	if (p_data_size_bytes > 0 && p_data != nullptr) {
		glBufferSubData(p_target, p_offset_bytes, p_data_size_bytes, p_data);
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			const uint64_t slab_headroom = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
			utils->vram_gov_report_oom(p_data_size_bytes, slab_headroom);
			return false;
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_buffer_orphan_and_upload_3d: glBufferSubData");
	}
	return true;
}

void RasterizerSceneGLES1::batch_threshold_flush() {
	glFlush();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::batch_threshold_flush: glFlush");
}

void RasterizerSceneGLES1::_batch_bind_material(GLES1::SceneMaterialData *p_material_data, const Transform3D &p_world_transform, bool p_transparent) {
	// Binds shader state, uniforms, textures, culling, depth, and fog for the active pass mode
	// (color, transparent, shadow map generation, shadow projection, or UV2 material bake).

	// Isolate projective positional lighting from the standard material and shadow projection pipeline.
	if (bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE) {
		_gl_bind_light_projective_material(p_material_data, p_world_transform, p_transparent);
		return;
	}

	if (p_material_data) {
		uint64_t spec_constants = scene_state.current_spec_constants;
		if (bdata.pass_mode == PASS_MODE_MATERIAL) {
			spec_constants |= SceneShaderGLES1::RENDER_MATERIAL;
		}

		// Shadow depth passes skip upfront binding so opaque casters avoid unnecessary texture state.
		// Alpha-tested shadow casters bind uniforms lazily in the shadow pass branch below.
		if (bdata.pass_mode != PASS_MODE_SHADOW) {
			if (p_material_data->shader_data) {
				GLES1::MaterialStorage::get_singleton()->shaders.scene_shader.version_bind_shader(p_material_data->shader_data->version, SceneShaderGLES1::MODE_COLOR, spec_constants);
			}

			p_material_data->bind_uniforms();
		}

		// Re-bind TU1 (shadow map) and TU2 (Z-bound gradient) after we bind uniforms in case the material mutated them.
		if (GLES1_CONFIG->max_texture_units > 1 && bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
			_gl_batch_material_manage_texture_shadows();
		}

		if (p_material_data->shader_data) {
			if (bdata.pass_mode != PASS_MODE_SHADOW) {
				_bind_scene_camera_uniforms(p_material_data->shader_data->version, SceneShaderGLES1::MODE_COLOR, spec_constants);
			}
			
			// UV2 lightmap bake pass. Apply sub-texel dilation offset, disable culling, force depth writes, and exit before lighting/fog.
			if (bdata.pass_mode == PASS_MODE_MATERIAL) {
				GLint uv_offset_loc = GLES1::MaterialStorage::get_singleton()->shaders.scene_shader.version_get_uniform(SceneShaderGLES1::UV_OFFSET, p_material_data->shader_data->version, SceneShaderGLES1::MODE_COLOR, spec_constants);
				if (uv_offset_loc != -1) {
					GLES1::MaterialStorage::get_singleton()->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::UV_OFFSET, scene_state.current_uv_offset, p_material_data->shader_data->version, SceneShaderGLES1::MODE_COLOR, spec_constants);
				}
				scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);
				scene_state.enable_gl_depth_test(true);
				scene_state.enable_gl_depth_draw(true);
				_gl_setup_uv2_material_pass(p_material_data, spec_constants);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_bind_material: PASS_MODE_MATERIAL setup");
				return;
			}

			// During shadow passes, material data may be the shared default one rather than the surface's material.
			// Query from the surface to preserve double sided shadows and the original shader's cull mode
			// (safe for the whole batch because the batch state hash keys resolve the cull mode).
			// Immediate draws (since this function is used there as well) don't have an issue with this
			// and override shadow cull mode at the call site.
			RS::CullMode resolved_cull = p_material_data->shader_data->cull_mode;
			if (_render_item_state.curr_batch && _render_item_state.curr_batch->first_item_ref < (uint32_t)bdata.item_refs.size()) {
				const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(bdata.item_refs[_render_item_state.curr_batch->first_item_ref].surface);
				if (first_surf) {
					resolved_cull = _batch_resolve_pass_surface_state(first_surf).cull_mode;
				}
			}

			// Shadow generation flips culled surfaces to front-face culling
			// to reduce self-shadowing. Double-sided stays disabled.
			if (bdata.pass_mode == PASS_MODE_SHADOW) {
				if (resolved_cull == RS::CULL_MODE_DISABLED) {
					scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);
				} else {
					scene_state.set_gl_cull_mode(RS::CULL_MODE_FRONT);
				}
			} else {
				scene_state.set_gl_cull_mode(resolved_cull);
			}

			scene_state.enable_gl_depth_test(p_material_data->shader_data->depth_test == GLES1::SceneShaderData::DEPTH_TEST_ENABLED);

			if (bdata.pass_mode != PASS_MODE_SHADOW) {
				// Get and apply the alpha fade for this pass
				float alpha_fade = scene_state.immediate_distance_fade_alpha;
				if (_render_item_state.curr_batch && _render_item_state.curr_batch->first_item_ref < (uint32_t)bdata.item_refs.size()) {
					const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(bdata.item_refs[_render_item_state.curr_batch->first_item_ref].surface);
					if (first_surf) {
						alpha_fade = first_surf->distance_fade_alpha;
					}
				}
				_gl_setup_material_pass(p_material_data, scene_state.is_additive_pass, alpha_fade);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_bind_material: _gl_setup_material_pass");
			} else {
				// Only enable texturing and alpha testing in shadow maps
				// when the material can discard fragments.
				if (
					p_material_data->shader_data->uses_alpha_clip ||
					p_material_data->shader_data->uses_depth_prepass_alpha ||
					p_material_data->shader_data->uses_discard
				) {
					p_material_data->bind_uniforms();
					if (p_material_data->texture_cache.size() > 0) {
						glEnable(GL_TEXTURE_2D);
					} else {
						glDisable(GL_TEXTURE_2D);
					}
					_gl_setup_alpha_scissor(p_material_data);
				} else {
					if (GLES1_CONFIG->max_texture_units > 1) {
						glActiveTexture(GL_TEXTURE0);
					}
					glDisable(GL_TEXTURE_2D);
					glDisable(GL_ALPHA_TEST);
				}
				glDisable(GL_COLOR_MATERIAL);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_bind_material: PASS_MODE_SHADOW setup");
			}
			
			// Additive lighting replays never write depth.
			// Base passes honor the material's depth draw policy.
			if (!scene_state.is_additive_pass) {
				if (p_material_data->shader_data->depth_draw == GLES1::SceneShaderData::DEPTH_DRAW_OPAQUE) {
					scene_state.enable_gl_depth_draw(!p_transparent);
				} else {
					scene_state.enable_gl_depth_draw(p_material_data->shader_data->depth_draw == GLES1::SceneShaderData::DEPTH_DRAW_ALWAYS);
				}
			} else {
				scene_state.enable_gl_depth_draw(false);
			}
		}
		if (bdata.pass_mode != PASS_MODE_SHADOW) {
			_gl_setup_fog(p_material_data);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_bind_material: _gl_setup_fog");
		}
	}

	// Ensure shadow projection texture units are still bound when a draw has no material data.
	if (
		GLES1_CONFIG->max_texture_units > 1 &&
		bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION &&
		!p_material_data
	) {
		_gl_batch_material_manage_texture_shadows();
	}
}

bool RasterizerSceneGLES1::batch_render_items(GLES1::SceneMaterialData *p_material_data, RS::PrimitiveType p_primitive, BatchType::Batch3D &p_batch, bool p_transparent) {
	if (_is_aabb_culled_by_active_light(p_batch.bounding_aabb)) {
		return true;
	}

	if (p_batch.fvf == BatcherEnums::FVF_3D_SAME_MESH_LOOP) {
		return _batch_render_same_mesh_group(p_material_data, p_primitive, p_batch, p_transparent);
	}

	if (p_batch.fvf == BatcherEnums::FVF_3D_PALETTE_INSTANCED || p_batch.mpi_palette_capacity >= 2) {
		return _batch_render_mpi(p_material_data, p_primitive, p_batch, p_transparent);
	}

	if (!_apply_active_light_mask_for_aabb(p_batch.bounding_aabb)) {
		return true;
	}

	const BatchType::BItemRef3D &first_ref = bdata.item_refs[p_batch.first_item_ref];
	GeometryInstanceSurface *first_surf = static_cast<GeometryInstanceSurface *>(first_ref.surface);
	if (!first_surf || !first_surf->owner) {
		return false;
	}

	if (bdata.pass_mode == PASS_MODE_MATERIAL) {
		// Special pass for materials
		_batch_bind_material(p_material_data, Transform3D(), p_transparent);

		// Setup texture UV2 projection
		GLMatrixScope proj_scope(GL_PROJECTION);
		GLMatrixScope mod_scope(GL_MODELVIEW);
		_gl_setup_uv2_projection(scene_state.current_uv_offset);

		bool has_color = (
			first_surf->color_cache.size() > 0
		) || (scene_state.current_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_NORMAL);

		if (
			(scene_state.current_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_ORM) ||
			(scene_state.current_spec_constants & SceneShaderGLES1::RENDER_MATERIAL_EMISSION)
		) {
			has_color = false;
		}

		const bool ok = _batch_render_generic(p_primitive, 0, p_batch.num_indices, has_color);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::batch_render_items: PASS_MODE_MATERIAL");
		return ok;
	}

	// Don't run the batching pipeline if we're either in a additive
	// pass or the material is unshaded.
	if (
		scene_state.is_additive_pass &&
		p_material_data &&
		p_material_data->shader_data &&
		p_material_data->shader_data->unshaded
	) {
		return true;
	}

	const bool use_hardware_transform = (p_batch.num_item_refs == 1);
	// For FVF_UNBATCHED, only flag vertex colors if the mesh itself provides a color array;
	// material-only albedo colors are handled via glColor4f/glMaterialfv without GL_COLOR_ARRAY.
	const bool has_vertex_colors = (
		((bdata.fvf == BatcherEnums::FVF_UNBATCHED ||
		  bdata.fvf == BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL ||
		  bdata.fvf == BatcherEnums::FVF_DEPTH_ALPHA) &&
		 (p_batch.flags & BatcherEnums::BTF_3D_USES_COLORS) != 0 &&
		 first_surf->shader &&
		 first_surf->shader->uses_color &&
		 !first_surf->color_cache.is_empty()) ||
		_batch_util_is_colored_tier_fvf(bdata.fvf)
	);

	// Reconstruct the view matrix
	Transform3D view_matrix;
	_gl_reconstruct_view_matrix(view_matrix, scene_state.ubo.view_matrix);

	if (!use_hardware_transform) {
		// State-only multi-draw
		_batch_bind_material(p_material_data, Transform3D(), p_transparent);

		// Only supply the camera view matrix
		GLMatrixScope mod_scope(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(view_matrix));
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::batch_render_items: Load view_matrix");

		const bool ok = _batch_render_generic(p_primitive, 0, p_batch.num_indices, has_vertex_colors);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::batch_render_items: multi draw");
		return ok;
	} else {
		// Single-item draw
		GLES1::SceneShaderData *active_shader = p_material_data ? p_material_data->shader_data : first_surf->shader;
		Transform3D model_view;
		Transform3D effective_world;
		_batch_util_resolve_surface_transforms(first_ref.transform, view_matrix, active_shader, model_view, effective_world);
		_batch_bind_material(p_material_data, effective_world, p_transparent);

		GLMatrixScope mod_scope(GL_MODELVIEW);
		GLES1::Router::load_matrix(_gl_load_transform(model_view));
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::batch_render_items: glLoadMatrixf MODELVIEW single-item");

		_gl_push_shadow_projection_matrices(effective_world);
		_gl_push_light_projective_matrices(effective_world);

		const bool ok = _batch_render_generic(p_primitive, 0, p_batch.num_indices, has_vertex_colors);

		_gl_pop_light_projective_matrices();
		_gl_pop_shadow_projection_matrices();

		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::batch_render_items: single-item");
		return ok;
	}
}

bool RasterizerSceneGLES1::_batch_render_generic(RS::PrimitiveType p_primitive, uint32_t p_offset, uint32_t p_count, bool p_has_color) {
	if (bdata.fvf == BatcherEnums::FVF_UNBATCHED) {
		return _batch_render_single_mesh_draw(p_primitive, p_offset, p_count, p_has_color);
	}

	// Resolve the pooled VBO and IBO handles assigned to the active batch.
	GLuint gl_vbo = 0;
	GLuint gl_ibo = 0;
	if (p_count == 0) {
		if (_render_item_state.curr_batch && _render_item_state.curr_batch->num_indices > 0) {
			p_count = _render_item_state.curr_batch->num_indices;
		} else {
			p_count = bdata.indices.size();
		}
	}
	if (p_count == 0) {
		// If its still 0, then it means we have nothing
		// to render OR something failed and we must propagate it
		return false;
	}

	if (!_batch_util_resolve_batch_buffers(_render_item_state.curr_batch, gl_vbo, gl_ibo)) {
		return false;
	}

	if (gl_ibo == 0) {
		// Client-side requires extra checks to make sure
		// we either don't overflow, or we don't override
		// other data within it
		const uint64_t ibo_byte_ofs_check = _render_item_state.curr_batch ? static_cast<uint64_t>(_render_item_state.curr_batch->ibo_byte_offset) : 0ULL;
		const uint64_t required_ibo_bytes = ibo_byte_ofs_check + ((static_cast<uint64_t>(p_offset) + static_cast<uint64_t>(p_count)) * sizeof(uint16_t));
		if (required_ibo_bytes > static_cast<uint64_t>(bdata.client_ibo_retain.size())) {
			return false;
		}
	}

	// Identify the active FVF layout tier to configure client array states and byte offsets.
	const bool is_depth_only = _batch_util_is_depth_only_fvf(bdata.fvf);
	const bool is_depth_alpha = _batch_util_is_depth_alpha_fvf(bdata.fvf);
	const bool is_tier1 = (bdata.fvf == BatcherEnums::FVF_3D_TIER1_BASE);

	uint32_t stride = bdata.unit_vertices.get_unit_size_bytes();
	uint32_t flags = GL_CLIENT_STATE_VERTEX;
	const bool use_color = (
		p_has_color &&
		!is_tier1 &&
		!is_depth_only &&
		bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
	);

	if (is_depth_alpha) {
		// Alpha-scissor depth passes only need positions and primary UVs.
		flags |= GL_CLIENT_STATE_TEXCOORD;
		if (use_color) {
			flags |= GL_CLIENT_STATE_COLOR;
		}
	} else if (!is_depth_only) {
		flags |= GL_CLIENT_STATE_TEXCOORD | GL_CLIENT_STATE_NORMAL;
		if (use_color && bdata.pass_mode != PASS_MODE_SHADOW) {
			flags |= GL_CLIENT_STATE_COLOR;
		}
	}

	_gl_set_client_states(flags);

	// Configure secondary texture unit client states
	// (TU1 for multi-texture/shadow map, TU2 for Z-bound gradient, TU1..TU3 for projective lighting).
	if (GLES1_CONFIG->max_texture_units > 1) {
		if (bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE) {
			const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
			for (uint32_t tu = 1; tu < static_cast<uint32_t>(GLES1_CONFIG->max_texture_units) && tu <= 3U; tu++) {
				glClientActiveTexture(GL_TEXTURE0 + tu);
				if (tu <= max_proj_tu) {
					glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				} else {
					glDisableClientState(GL_TEXTURE_COORD_ARRAY);
				}
			}
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_generic: projective light client texcoord setup");
		} else {
			glClientActiveTexture(GL_TEXTURE1);
			if (bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			} else if (!is_depth_only && !is_depth_alpha && bdata.pass_mode != PASS_MODE_SHADOW) {
				glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			} else {
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_generic: glClientActiveTexture GL_TEXTURE1 setup");

			if (GLES1_CONFIG->max_texture_units > 2) {
				glClientActiveTexture(GL_TEXTURE2);
				if (bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
					glEnableClientState(GL_TEXTURE_COORD_ARRAY);
				} else {
					glDisableClientState(GL_TEXTURE_COORD_ARRAY);
				}
			}
			if (GLES1_CONFIG->max_texture_units > 3) {
				glClientActiveTexture(GL_TEXTURE3);
				glDisableClientState(GL_TEXTURE_COORD_ARRAY);
			}
		}

		glClientActiveTexture(GL_TEXTURE0);
	}

	bool use_palette = false;
	if (GLES1_CONFIG->support_matrix_palette && bdata.fvf == BatcherEnums::FVF_3D_TIER4_PALETTE) {
		use_palette = scene_state.matrix_palette_active;
	}

	if (use_palette) {
		glEnableClientState(GL_MATRIX_INDEX_ARRAY_OES);
		glEnableClientState(GL_WEIGHT_ARRAY_OES);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_generic: glEnableClientState GL_MATRIX_INDEX_ARRAY_OES");
	}

	// Resolve sub-allocation byte offsets within the pooled VBO/IBO (or client-side staging buffer).
	const uint32_t vbo_byte_ofs = _render_item_state.curr_batch ? _render_item_state.curr_batch->vbo_byte_offset : 0;
	const uint32_t ibo_byte_ofs = _render_item_state.curr_batch ? _render_item_state.curr_batch->ibo_byte_offset : 0;

	const uint8_t *base_ptr = _batch_util_resolve_base_ptr(gl_vbo, vbo_byte_ofs);
	const BatchFVFOffsetsGLES1 ofs = _batch_util_get_fvf_offsets(bdata.fvf);
	const GLenum coord_type = _gl_is_fixed_coord_type();

	// Bind interleaved attribute pointers for position, quantized SNORM8 normal, UV, and RGBA8 color.
	glVertexPointer(3, coord_type, stride, base_ptr + ofs.pos);

	if (is_depth_alpha) {
		glTexCoordPointer(2, coord_type, stride, base_ptr + ofs.uv);
		if (use_color) {
			glColorPointer(4, GL_UNSIGNED_BYTE, stride, base_ptr + ofs.col);
		}
	} else if (!is_depth_only) {
		glNormalPointer(GL_BYTE, stride, base_ptr + ofs.norm);
		glTexCoordPointer(2, coord_type, stride, base_ptr + ofs.uv);
		if (use_color) {
			glColorPointer(4, GL_UNSIGNED_BYTE, stride, base_ptr + ofs.col);
		}
	}

	// Route 3D vertex positions into TU1 and TU2 texture coordinates during shadow projection passes,
	// or TU1..TU3 during projective light passes so hardware texture matrices project vertices into light space.
	// Otherwise, bind primary UVs to TU1 for multi-texture combine passes.
	if (bdata.pass_mode == PASS_MODE_LIGHT_PROJECTIVE) {
		const uint32_t max_proj_tu = MIN(scene_state.projective_light.active_tu_count, static_cast<uint32_t>(GLES1_CONFIG->max_texture_units - 1));
		for (uint32_t tu = 1; tu <= max_proj_tu && tu <= 3U; tu++) {
			glClientActiveTexture(GL_TEXTURE0 + tu);
			glTexCoordPointer(3, coord_type, stride, base_ptr + ofs.pos);
		}
		glClientActiveTexture(GL_TEXTURE0);
	} else if (bdata.pass_mode == PASS_MODE_SHADOW_PROJECTION) {
		if (GLES1_CONFIG->max_texture_units > 1) {
			glClientActiveTexture(GL_TEXTURE1);
			glTexCoordPointer(3, coord_type, stride, base_ptr + ofs.pos);
		}
		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			glTexCoordPointer(3, coord_type, stride, base_ptr + ofs.pos);
		}
		glClientActiveTexture(GL_TEXTURE0);
	} else if (!is_depth_only && !is_depth_alpha && GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE1);
		glTexCoordPointer(2, coord_type, stride, base_ptr + ofs.uv);
		glClientActiveTexture(GL_TEXTURE0);
	}

	if (use_palette) {
		glMatrixIndexPointerOES(1, GL_UNSIGNED_BYTE, stride, base_ptr + ofs.m_idx);
		glWeightPointerOES(1, coord_type, stride, base_ptr + ofs.weight);
	}

	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_generic: vertex attribute pointers");

	// Issue draw call
	if (gl_ibo != 0) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gl_ibo);
		glDrawElements(_gl_get_primitive_type(p_primitive), p_count, GL_UNSIGNED_SHORT, (void *)(uintptr_t)(ibo_byte_ofs + (p_offset * sizeof(uint16_t))));
		if (unlikely(glGetError() == GL_OUT_OF_MEMORY)) {
			const uint64_t slab_headroom = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));
			GLES1::Utilities::get_singleton()->vram_gov_report_oom(0, slab_headroom);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_generic: glDrawElements VBO");
	} else {
		if (GLES1_CONFIG->support_vbo) {
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
		const uint8_t *ibo_client_ptr = bdata.client_ibo_retain.ptr() + ibo_byte_ofs + (p_offset * sizeof(uint16_t));
		glDrawElements(_gl_get_primitive_type(p_primitive), p_count, GL_UNSIGNED_SHORT, ibo_client_ptr);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_generic: glDrawElements Client");
	}
	_budget_record_geometry(p_primitive, p_count);
	_record_draw_call_info(scene_state.current_render_info);

	// Clean up
	_gl_cleanup_batch_draw_state(use_palette);
	return true;
}

bool RasterizerSceneGLES1::_batch_render_single_mesh_draw(RS::PrimitiveType p_primitive, uint32_t p_offset, uint32_t p_count, bool p_has_color) {
	// Executes a single-mesh direct draw (SMDD, FVF_UNBATCHED) directly from the mesh's
	// native static VBO/IBO (or client arrays when VBOs are unsupported).
	if (!_render_item_state.curr_batch) {
		return false;
	}

	const BatchType::Batch3D &batch = *_render_item_state.curr_batch;
	const BatchType::BItemRef3D &first_ref = bdata.item_refs[batch.first_item_ref];
	const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(first_ref.surface);
	if (!surf || !surf->surface || !surf->owner) {
		return false;
	}

	const bool is_depth_only = _batch_util_is_depth_only_flags(batch.flags);
	const bool is_depth_alpha = _batch_util_is_depth_alpha_flags(batch.flags);

	// Build the attribute mask required for the current pass mode and batch flags.
	uint64_t input_mask = RS::ARRAY_FORMAT_VERTEX;
	if (is_depth_alpha) {
		input_mask |= RS::ARRAY_FORMAT_TEX_UV;
		if (
			p_has_color &&
			bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
			bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
		) {
			input_mask |= RS::ARRAY_FORMAT_COLOR;
		}
	} else if (!is_depth_only) {
		input_mask |= RS::ARRAY_FORMAT_NORMAL | RS::ARRAY_FORMAT_TEX_UV;
		if (
			p_has_color &&
			bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
			bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
		) {
			input_mask |= RS::ARRAY_FORMAT_COLOR;
		}
		if (batch.flags & BatcherEnums::BTF_3D_USES_UV2) {
			input_mask |= RS::ARRAY_FORMAT_TEX_UV2;
		}
	}

	// Dispatch all draw ranges for this surface.
	_batch_util_draw_surface_ranges(surf, input_mask, p_primitive, false, p_offset, p_count, nullptr, nullptr, 0, nullptr, nullptr);

	// Clean up
	_gl_cleanup_batch_draw_state(false);
	return true;
}

bool RasterizerSceneGLES1::_batch_render_same_mesh_group(GLES1::SceneMaterialData *p_material_data, RS::PrimitiveType p_primitive, BatchType::Batch3D &p_batch, bool p_transparent) {
	// Executes same-mesh state grouping (SMSG, FVF_3D_SAME_MESH_LOOP) for repeated
	// heavy meshes (> 1024 vertices) and MultiMesh instances. Binds the material and the
	// mesh's native static VBO/IBO (or client arrays when VBOs are unsupported) once for
	// the entire contiguous run, then loops over each reference/instance updating only
	// the modelview matrix and per-instance colour before issuing the draw call.
	const BatchType::BItemRef3D &first_ref = bdata.item_refs[p_batch.first_item_ref];
	const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(first_ref.surface);
	if (!first_surf || !first_surf->surface || !first_surf->owner) {
		return false;
	}

	if (
		scene_state.is_additive_pass &&
		p_material_data &&
		p_material_data->shader_data &&
		p_material_data->shader_data->unshaded
	) {
		return true;
	}

	// Save state
	const RS::CullMode prev_cull_mode = scene_state.cull_mode;
	const bool prev_depth_draw = scene_state.current_depth_draw_enabled;
	const bool prev_depth_test = scene_state.current_depth_test_enabled;

	// Bind material once for the entire run
	_batch_bind_material(p_material_data, first_ref.transform, p_transparent);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_same_mesh_group: _batch_bind_material");

	const uint64_t input_mask = _set_rendering_input_mask<true>(p_material_data, first_surf, &p_batch);

	// Reconstruct the view matrix
	Transform3D view_matrix;
	_gl_reconstruct_view_matrix(view_matrix, scene_state.ubo.view_matrix);

	// Dispatch all draw ranges across the grouped item references.
	const bool any_used_index_buffer = _batch_util_draw_surface_ranges(first_surf, input_mask, p_primitive, false, 0, 0, p_material_data, &p_batch, 0, nullptr, &view_matrix);

	_batch_util_unbind_surface_static_arrays_and_ibo(first_surf, any_used_index_buffer, prev_cull_mode, prev_depth_draw, prev_depth_test);
	return true;
}

bool RasterizerSceneGLES1::_batch_render_mpi(GLES1::SceneMaterialData *p_material_data, RS::PrimitiveType p_primitive, BatchType::Batch3D &p_batch, bool p_transparent) {
	// Executes Matrix Palette Instancing (MPI). Binds the cached K-instance local-space VBO/IBO
	// once, loads up to K modelview matrices into the hardware matrix palette per chunk,
	// and issues 1 draw call.
	//
	// On desktop, it is expected for this lane to not be executed as desktop drivers usually
	// don't report having matrix palettes available.
	if (
		!GLES1_CONFIG->support_matrix_palette ||
		GLES1_CONFIG->max_palette_matrices <= 0 ||
		p_batch.mpi_palette_capacity == 0
	) {
		// Demote to SMSG.
		return _batch_render_same_mesh_group(p_material_data, p_primitive, p_batch, p_transparent);
	}

	if (
		scene_state.is_additive_pass &&
		p_material_data &&
		p_material_data->shader_data &&
		p_material_data->shader_data->unshaded
	) {
		return true;
	}

	const BatchType::BItemRef3D &first_ref = bdata.item_refs[p_batch.first_item_ref];
	const GeometryInstanceSurface *first_surf = static_cast<const GeometryInstanceSurface *>(first_ref.surface);
	if (!first_surf || !first_surf->owner) {
		return false;
	}

	GLuint gl_vbo = 0;
	GLuint gl_ibo = 0;
	if (!_batch_util_resolve_batch_buffers(&p_batch, gl_vbo, gl_ibo)) {
		return false;
	}

	_batch_bind_material(p_material_data, Transform3D(), p_transparent);

	const bool is_depth_only = _batch_util_is_depth_only_fvf(bdata.fvf);
	const bool is_depth_alpha = _batch_util_is_depth_alpha_fvf(bdata.fvf);
	const uint32_t stride = bdata.unit_vertices.get_unit_size_bytes();

	uint32_t client_flags = GL_CLIENT_STATE_VERTEX;
	const bool use_color = (
		!is_depth_only &&
		bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
		bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE &&
		(is_depth_alpha ? ((p_batch.flags & BatcherEnums::BTF_3D_USES_COLORS) != 0) : (bdata.pass_mode != PASS_MODE_SHADOW))
	);
	if (is_depth_alpha) {
		client_flags |= GL_CLIENT_STATE_TEXCOORD;
		if (use_color) {
			client_flags |= GL_CLIENT_STATE_COLOR;
		}
	} else if (!is_depth_only) {
		client_flags |= GL_CLIENT_STATE_TEXCOORD | GL_CLIENT_STATE_NORMAL;
		if (use_color) {
			client_flags |= GL_CLIENT_STATE_COLOR;
		}
	}
	_gl_set_client_states(client_flags);

	if (GLES1_CONFIG->max_texture_units > 1) {
		glClientActiveTexture(GL_TEXTURE1);
		if (
			!is_depth_only &&
			!is_depth_alpha &&
			bdata.pass_mode != PASS_MODE_SHADOW &&
			bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
			bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
		) {
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		} else {
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 2) {
			glClientActiveTexture(GL_TEXTURE2);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		if (GLES1_CONFIG->max_texture_units > 3) {
			glClientActiveTexture(GL_TEXTURE3);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
		glClientActiveTexture(GL_TEXTURE0);
	}

	GLMatrixPaletteScope palette_scope(true, &scene_state.matrix_palette_active);

	const uint8_t *base_ptr = _batch_util_resolve_base_ptr(gl_vbo, p_batch.vbo_byte_offset);
	const BatchFVFOffsetsGLES1 ofs = _batch_util_get_fvf_offsets(bdata.fvf);
	const GLenum coord_type = _gl_is_fixed_coord_type();

	glVertexPointer(3, coord_type, stride, base_ptr + ofs.pos);
	if (is_depth_alpha) {
		glTexCoordPointer(2, coord_type, stride, base_ptr + ofs.uv);
		if (use_color) {
			glColorPointer(4, GL_UNSIGNED_BYTE, stride, base_ptr + ofs.col);
		}
	} else if (!is_depth_only) {
		glNormalPointer(GL_BYTE, stride, base_ptr + ofs.norm);
		glTexCoordPointer(2, coord_type, stride, base_ptr + ofs.uv);
		if (use_color) {
			glColorPointer(4, GL_UNSIGNED_BYTE, stride, base_ptr + ofs.col);
		}
		if (
			GLES1_CONFIG->max_texture_units > 1 &&
			bdata.pass_mode != PASS_MODE_SHADOW_PROJECTION &&
			bdata.pass_mode != PASS_MODE_LIGHT_PROJECTIVE
		) {
			glClientActiveTexture(GL_TEXTURE1);
			glTexCoordPointer(2, coord_type, stride, base_ptr + ofs.uv);
			glClientActiveTexture(GL_TEXTURE0);
		}
	}

	glMatrixIndexPointerOES(1, GL_UNSIGNED_BYTE, stride, base_ptr + ofs.m_idx);
	if (!is_depth_only) {
		glWeightPointerOES(1, coord_type, stride, base_ptr + ofs.weight);
	} else {
		glDisableClientState(GL_WEIGHT_ARRAY_OES);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_mpi: vertex attribute pointers");

	if (gl_ibo != 0) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gl_ibo);
	} else if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	Transform3D view_matrix;
	_gl_reconstruct_view_matrix(view_matrix, scene_state.ubo.view_matrix);
	GLES1::SceneShaderData *active_shader = p_material_data ? p_material_data->shader_data : first_surf->shader;

	const GLenum primitive_gl = _gl_get_primitive_type(p_primitive);
	const uint32_t base_indices = first_ref.base_indices;
	const bool is_strip = (
		p_primitive == RS::PRIMITIVE_TRIANGLE_STRIP ||
		p_primitive == RS::PRIMITIVE_LINE_STRIP
	);
	const uint32_t cap = MIN(p_batch.mpi_palette_capacity, static_cast<uint32_t>(GLES1_CONFIG->max_palette_matrices));

	glMatrixMode(GL_MATRIX_PALETTE_OES);
	uint32_t chunk_count = 0;

	for (uint32_t r = 0; r < p_batch.num_item_refs; r++) {
		const BatchType::BItemRef3D &ref = bdata.item_refs[p_batch.first_item_ref + r];
		const GeometryInstanceSurface *surf = static_cast<const GeometryInstanceSurface *>(ref.surface);
		if (!surf || !surf->owner || ref.instance_count == 0) {
			continue;
		}
		if (scene_state.is_additive_pass && scene_state.active_chunk_positional_mask != 0) {
			// Evaluate which lights in the active additive chunk intersect this instance's bounds.
			const uint32_t desired_mask = _compute_active_light_mask_for_aabb(surf->owner->transformed_aabb);
			if (desired_mask == 0) {
				continue;
			}
			if (desired_mask != scene_state.active_light_enable_mask) {
				// Flush any queued palette instances.
				_batch_util_mpi_flush_chunk(chunk_count, primitive_gl, base_indices, is_strip, gl_ibo, p_batch.ibo_byte_offset);
				_set_active_light_enable_mask(desired_mask);
			}
		} else if (_is_aabb_culled_by_active_light(surf->owner->transformed_aabb)) {
			// Fallback to chunk-wide bounds culling.
			continue;
		}

		if (surf->owner->data->base_type == RS::INSTANCE_MULTIMESH) {
			MultiMeshInstanceData mm = _get_multimesh_data(surf);
			if (!mm.data) {
				continue;
			}
			const float *src_base = mm.data + (ref.instance_offset * mm.stride);
			Color dummy_color;
			for (uint32_t inst = 0; inst < ref.instance_count; inst++) {
				Transform3D inst_xform;
				_gl_batch_decode_multimesh_instance(src_base + (inst * mm.stride), mm.format, false, 0, inst_xform, dummy_color);
				_batch_util_mpi_push_transform(ref.transform * inst_xform, view_matrix, active_shader, chunk_count, cap, primitive_gl, base_indices, is_strip, gl_ibo, p_batch.ibo_byte_offset);
			}
		} else {
			_batch_util_mpi_push_transform(ref.transform, view_matrix, active_shader, chunk_count, cap, primitive_gl, base_indices, is_strip, gl_ibo, p_batch.ibo_byte_offset);
		}
	}

	_batch_util_mpi_flush_chunk(chunk_count, primitive_gl, base_indices, is_strip, gl_ibo, p_batch.ibo_byte_offset);

	// Restore
	_gl_cleanup_batch_draw_state(true);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_batch_render_mpi: cleanup");
	return true;
}

void RasterizerSceneGLES1::render_single_item_immediate(const GeometryInstanceSurface *p_surface) {
	if (!p_surface || !p_surface->surface || !p_surface->owner) {
		return;
	}

	// Resolve pass-level material and shader overrides (shadow, lighting, overdraw)
	const PassSurfaceState pass_state = _batch_resolve_pass_surface_state(p_surface);
	GLES1::SceneShaderData *shader = pass_state.shader;

	if (!shader) {
		return;
	}

	if (scene_state.is_additive_pass && shader->unshaded) {
		return;
	}

	if (!_apply_active_light_mask_for_aabb(p_surface->owner->transformed_aabb)) {
		return;
	}

	const int instances = p_surface->owner->instance_count >= 0 ? p_surface->owner->instance_count : 1;
	if (instances == 0) {
		return;
	}

	// Save state
	const RS::CullMode prev_cull_mode = scene_state.cull_mode;
	const bool prev_depth_draw = scene_state.current_depth_draw_enabled;
	const bool prev_depth_test = scene_state.current_depth_test_enabled;

	const bool is_transparent = (bdata.pass_mode == PASS_MODE_COLOR_TRANSPARENT) || ((p_surface->flags & GeometryInstanceSurface::FLAG_PASS_ALPHA) != 0);
	_render_item_state.curr_batch = nullptr;
	scene_state.immediate_surface_has_colors = (
		!p_surface->color_cache.is_empty() ||
		(p_surface->owner->data->base_type == RS::INSTANCE_MULTIMESH && GLES1::MeshStorage::get_singleton()->multimesh_uses_colors(p_surface->owner->data->base))
	);

	scene_state.immediate_distance_fade_alpha = p_surface->distance_fade_alpha;
	_batch_bind_material(pass_state.material, p_surface->owner->transform, is_transparent);
	if (bdata.pass_mode == PASS_MODE_SHADOW) {
		scene_state.set_gl_cull_mode(pass_state.cull_mode == RS::CULL_MODE_DISABLED ? RS::CULL_MODE_DISABLED : RS::CULL_MODE_FRONT);
	}

	// Immediately reset for the rest of the pipeline
	scene_state.immediate_surface_has_colors = false;
	scene_state.immediate_distance_fade_alpha = 1.0f;
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_single_item_immediate: _batch_bind_material");

	// Sync the surface flags with the batcher
	uint64_t input_mask = _set_rendering_input_mask<false>(pass_state.material, p_surface);
	if (bdata.pass_mode == PASS_MODE_MATERIAL) {
		input_mask |= (1ULL << RS::ARRAY_TEX_UV2);
	}

	const MultiMeshInstanceData mm = _get_multimesh_data(p_surface);

	// Reconstruct the camera view matrix so other rendering passes that have
	// mutated it never depend on whatever modelview matrix was left bound
	// by a previous batch.
	Transform3D view_matrix;
	_gl_reconstruct_view_matrix(view_matrix, scene_state.ubo.view_matrix);

	// Dispatch all hardware-safe draw ranges for this immediate surface.
	const bool any_used_index_buffer = _batch_util_draw_surface_ranges(p_surface, input_mask, p_surface->primitive, true, 0, 0, pass_state.material, nullptr, instances, &mm, &view_matrix);

	_batch_util_unbind_surface_static_arrays_and_ibo(p_surface, any_used_index_buffer, prev_cull_mode, prev_depth_draw, prev_depth_test);
}

/* EDITOR DRAW */
/* These are NOT recorded for draw call info. */

#ifdef TOOLS_ENABLED
void RasterizerSceneGLES1::_draw_editor_gizmos(const RenderDataGLES1 *p_render_data, bool p_flip_y) {
	if (render_list[RENDER_LIST_GIZMOS].elements.is_empty()) {
		return;
	}
	_gl_setup_editor_state(p_render_data, p_flip_y);

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}
	_gl_set_client_states(GL_CLIENT_STATE_VERTEX);

	for (uint32_t i = 0; i < render_list[RENDER_LIST_GIZMOS].elements.size(); i++) {
		GeometryInstanceSurface *surf = render_list[RENDER_LIST_GIZMOS].elements[i];
		if (surf->vertex_cache.is_empty()) {
			continue;
		}

		// Correctly cull
		if (surf->shader) {
			scene_state.set_gl_cull_mode(surf->shader->cull_mode);
			scene_state.enable_gl_depth_test(surf->shader->depth_test != GLES1::SceneShaderData::DEPTH_TEST_DISABLED);
			scene_state.enable_gl_depth_draw(
				surf->shader->depth_draw != GLES1::SceneShaderData::DEPTH_DRAW_DISABLED &&
				!(surf->flags & GeometryInstanceSurface::FLAG_PASS_ALPHA)
			);
		} else {
			scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);
			scene_state.enable_gl_depth_test(true);
			scene_state.enable_gl_depth_draw(false);
		}
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_gizmos: surface state setup");

		bool is_multimesh = surf->owner->data->base_type == RS::INSTANCE_MULTIMESH;
		uint32_t instances = is_multimesh ? surf->owner->instance_count : 1;
		RID base_rid = surf->owner->data->base;

		Color base_albedo(1.0f, 1.0f, 1.0f, 1.0f);
		bool has_gizmo_tex = false;
		_setup_gizmo_surface_material(surf, base_albedo, has_gizmo_tex);

		GLenum primitive_gl = _gl_get_primitive_type(surf->primitive);

		if (primitive_gl == GL_LINES || primitive_gl == GL_LINE_STRIP) {
			GLES1::Router::line_width(3.0f);
		} else {
			GLES1::Router::line_width(1.0f);
		}

		// The rotate gizmo has precisely 384 vertices (128 segments * 3 thickness layers)
		bool is_rotate_gizmo = (
			surf->vertex_cache.size() == 384 &&
			surf->normal_cache.size() == 384 &&
			surf->primitive == RS::PRIMITIVE_TRIANGLES
		);
		bool is_border = is_rotate_gizmo && (Math::is_equal_approx(base_albedo.r, 0.75f) && Math::is_equal_approx(base_albedo.g, 0.75f) && Math::is_equal_approx(base_albedo.b, 0.75f));

		// Cache standard gizmo vertices if not already cached
		if (!is_rotate_gizmo && !surf->gizmo_cached) {
			int v_count = surf->vertex_cache.size();
			surf->gizmo_vertex_array = memnew_arr(float, v_count * 3);
			for (int v = 0; v < v_count; v++) {
				Vector3 vertex = surf->vertex_cache[v];
				if (vertex.length_squared() > 16777216.0f) {
					vertex = vertex.normalized() * 4096.0f;
				}
				surf->gizmo_vertex_array[v * 3 + 0] = vertex.x;
				surf->gizmo_vertex_array[v * 3 + 1] = vertex.y;
				surf->gizmo_vertex_array[v * 3 + 2] = vertex.z;
			}

			if (!surf->index_cache.is_empty()) {
				surf->gizmo_index_array = memnew_arr(uint16_t, surf->index_cache.size());
				for (uint32_t ii = 0; ii < (uint32_t)surf->index_cache.size(); ii++) {
					surf->gizmo_index_array[ii] = static_cast<uint16_t>(surf->index_cache[ii]);
				}
			}

			if (GLES1_CONFIG->support_vbo) {
				GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
				glGenBuffers(1, &surf->gizmo_vertex_buffer);
				if (surf->gizmo_vertex_buffer != 0) {
					glBindBuffer(GL_ARRAY_BUFFER, surf->gizmo_vertex_buffer);
					if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, surf->gizmo_vertex_buffer, v_count * 3 * sizeof(float), surf->gizmo_vertex_array, GL_STATIC_DRAW, "Gizmo vertex buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
						glDeleteBuffers(1, &surf->gizmo_vertex_buffer);
						surf->gizmo_vertex_buffer = 0;
					}
				}

				if (surf->gizmo_vertex_buffer != 0 && !surf->color_cache.is_empty()) {
					glGenBuffers(1, &surf->gizmo_color_buffer);
					if (surf->gizmo_color_buffer != 0) {
						glBindBuffer(GL_ARRAY_BUFFER, surf->gizmo_color_buffer);
						if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, surf->gizmo_color_buffer, surf->color_cache.size() * sizeof(Color), surf->color_cache.ptr(), GL_STATIC_DRAW, "Gizmo color buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
							glDeleteBuffers(1, &surf->gizmo_color_buffer);
							surf->gizmo_color_buffer = 0;
						}
					}
				}

				if (surf->gizmo_vertex_buffer != 0 && !surf->uv_cache.is_empty()) {
					glGenBuffers(1, &surf->gizmo_uv_buffer);
					if (surf->gizmo_uv_buffer != 0) {
						glBindBuffer(GL_ARRAY_BUFFER, surf->gizmo_uv_buffer);
#ifdef REAL_T_IS_DOUBLE
						LocalVector<float> uv_f;
						uv_f.resize(surf->uv_cache.size() * 2);
						for (int u = 0; u < surf->uv_cache.size(); u++) {
							uv_f[u * 2 + 0] = static_cast<float>(surf->uv_cache[u].x);
							uv_f[u * 2 + 1] = static_cast<float>(surf->uv_cache[u].y);
						}
						if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, surf->gizmo_uv_buffer, uv_f.size() * sizeof(float), uv_f.ptr(), GL_STATIC_DRAW, "Gizmo UV buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
							glDeleteBuffers(1, &surf->gizmo_uv_buffer);
							surf->gizmo_uv_buffer = 0;
						}
#else
						if (!utils->buffer_allocate_data(GL_ARRAY_BUFFER, surf->gizmo_uv_buffer, surf->uv_cache.size() * sizeof(Vector2), surf->uv_cache.ptr(), GL_STATIC_DRAW, "Gizmo UV buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
							glDeleteBuffers(1, &surf->gizmo_uv_buffer);
							surf->gizmo_uv_buffer = 0;
						}
#endif
					}
				}

				if (surf->gizmo_vertex_buffer != 0 && surf->gizmo_index_array) {
					glGenBuffers(1, &surf->gizmo_index_buffer);
					if (surf->gizmo_index_buffer != 0) {
						glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, surf->gizmo_index_buffer);
						if (!utils->buffer_allocate_data(GL_ELEMENT_ARRAY_BUFFER, surf->gizmo_index_buffer, surf->index_cache.size() * sizeof(uint16_t), surf->gizmo_index_array, GL_STATIC_DRAW, "Gizmo index buffer", VRAM_DOMAIN_SCENE_PERSISTENT)) {
							glDeleteBuffers(1, &surf->gizmo_index_buffer);
							surf->gizmo_index_buffer = 0;
						}
					}
				}
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
				GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_gizmos: gizmo VBO gen");
			}

			surf->gizmo_cached = true;
		}

		for (uint32_t inst = 0; inst < instances; inst++) {
			glPushMatrix();

			Transform3D xform;
			Color final_color = base_albedo;

			if (is_multimesh) {
				xform = GLES1::MeshStorage::get_singleton()->multimesh_instance_get_transform(base_rid, inst);
				final_color *= GLES1::MeshStorage::get_singleton()->multimesh_instance_get_color(base_rid, inst);
			}

			Transform3D final_xform = surf->owner->transform * xform;
			if (surf->shader && surf->shader->uses_billboard_or_fixed_size()) {
				Transform3D model_view;
				Transform3D effective_world;
				_batch_util_resolve_surface_transforms(final_xform, p_render_data->inv_cam_transform, surf->shader, model_view, effective_world);
				GLES1::Router::load_matrix(_gl_load_transform(model_view));
			} else {
				GLES1::Router::mult_matrix(_gl_mult_transform(final_xform));
			}

			// Rotation rings
			if (is_rotate_gizmo) {
				float radius = surf->vertex_cache[0].length();

				// View direction in gizmo's local space
				Vector3 local_view_dir = final_xform.basis.inverse().xform(
					p_render_data->cam_transform.basis.get_column(2)
				).normalized();

				GLES1::Router::color4(final_color.r, final_color.g, final_color.b, final_color.a);
				glDisableClientState(GL_COLOR_ARRAY);

				float temp_verts[(BORDER_SEGMENTS + 1) * 2 * 3] = {};

				if (is_border) {
					// White outline: A full 360-degree circle rotated
					// to billboard the camera

					Vector3 cam_dir = local_view_dir;
					Vector3 cam_up = final_xform.basis.inverse().xform(p_render_data->cam_transform.basis.get_column(1)).normalized();
					Vector3 cam_right = cam_up.cross(cam_dir).normalized();
					cam_up = cam_dir.cross(cam_right).normalized();

					Basis rot_mat;
					rot_mat.set_column(0, cam_right);
					rot_mat.set_column(1, cam_up);
					rot_mat.set_column(2, cam_dir);

					for (int k = 0; k <= BORDER_SEGMENTS; k++) {
						Vector3 P0(rotate_gizmo_border_verts[k * 3 + 0], rotate_gizmo_border_verts[k * 3 + 1], rotate_gizmo_border_verts[k * 3 + 2]);

						Vector3 P = P0 * radius;
						Vector3 v1 = rot_mat.xform(P + P0 * (B_WIDTH * radius));
						Vector3 v2 = rot_mat.xform(P - P0 * (B_WIDTH * radius));

						const int base = k * 6;
						temp_verts[base + 0] = static_cast<float>(v1.x);
						temp_verts[base + 1] = static_cast<float>(v1.y);
						temp_verts[base + 2] = static_cast<float>(v1.z);
						temp_verts[base + 3] = static_cast<float>(v2.x);
						temp_verts[base + 4] = static_cast<float>(v2.y);
						temp_verts[base + 5] = static_cast<float>(v2.z);
					}

					if (GLES1_CONFIG->support_vbo) {
						glBindBuffer(GL_ARRAY_BUFFER, 0);
					}
					glVertexPointer(3, GL_FLOAT, 0, temp_verts);
					glDrawArrays(GL_TRIANGLE_STRIP, 0, (BORDER_SEGMENTS + 1) * 2);
				} else {
					// Coloured rings:
					// We create a dynamic 198-degree half-circle that follows the camera

					// Project the view direction down onto the gizmo's local 2D plane (Z=0)
					Vector2 front_2d = Vector2(local_view_dir.x, local_view_dir.y);
					if (front_2d.length_squared() < 0.0001f) {
						front_2d = Vector2(1, 0);
					}
					front_2d.normalize();
					float base_angle = front_2d.angle();

					// Transform the local view into the ring's
					// unrotated frame to calculate twist.
					Vector3 view0 = Basis(Vector3(0, 0, 1), -base_angle).xform(local_view_dir);

					for (int k = 0; k <= BORDER_SEGMENTS; k++) {
						Vector3 P0(rotate_gizmo_ring_verts[k * 6 + 0], rotate_gizmo_ring_verts[k * 6 + 1], rotate_gizmo_ring_verts[k * 6 + 2]);
						Vector3 T0(rotate_gizmo_ring_verts[k * 6 + 3], rotate_gizmo_ring_verts[k * 6 + 4], rotate_gizmo_ring_verts[k * 6 + 5]);

						Vector3 P = P0 * radius;
						Vector3 W0 = T0.cross(view0).normalized() * (T_WIDTH * radius);
						Vector3 v1 = P + W0;
						Vector3 v2 = P - W0;

						const int base = k * 6;
						temp_verts[base + 0] = static_cast<float>(v1.x);
						temp_verts[base + 1] = static_cast<float>(v1.y);
						temp_verts[base + 2] = static_cast<float>(v1.z);
						temp_verts[base + 3] = static_cast<float>(v2.x);
						temp_verts[base + 4] = static_cast<float>(v2.y);
						temp_verts[base + 5] = static_cast<float>(v2.z);
					}

					GLES1::Router::rotate(Math::rad_to_deg(base_angle), 0.0f, 0.0f, 1.0f);
					if (GLES1_CONFIG->support_vbo) {
						glBindBuffer(GL_ARRAY_BUFFER, 0);
					}
					glVertexPointer(3, GL_FLOAT, 0, temp_verts);
					glDrawArrays(GL_TRIANGLE_STRIP, 0, (BORDER_SEGMENTS + 1) * 2);
				}
			} else {
				// Standard drawing
				if (GLES1_CONFIG->support_vbo && surf->gizmo_vertex_buffer != 0) {
					glBindBuffer(GL_ARRAY_BUFFER, surf->gizmo_vertex_buffer);
					glVertexPointer(3, GL_FLOAT, 0, nullptr);

					if (surf->gizmo_color_buffer != 0) {
						glEnableClientState(GL_COLOR_ARRAY);
						glBindBuffer(GL_ARRAY_BUFFER, surf->gizmo_color_buffer);
						glColorPointer(4, GL_FLOAT, 0, nullptr);
					} else {
						glDisableClientState(GL_COLOR_ARRAY);
						GLES1::Router::color4(final_color.r, final_color.g, final_color.b, final_color.a);
					}

					if (has_gizmo_tex && surf->gizmo_uv_buffer != 0) {
						glEnableClientState(GL_TEXTURE_COORD_ARRAY);
						glBindBuffer(GL_ARRAY_BUFFER, surf->gizmo_uv_buffer);
						glTexCoordPointer(2, GL_FLOAT, 0, nullptr);
					} else {
						glDisableClientState(GL_TEXTURE_COORD_ARRAY);
					}

					if (surf->gizmo_index_buffer != 0) {
						glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, surf->gizmo_index_buffer);
						glDrawElements(primitive_gl, surf->index_cache.size(), GL_UNSIGNED_SHORT, nullptr);
					} else if (surf->gizmo_index_array) {
						glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
						glDrawElements(primitive_gl, surf->index_cache.size(), GL_UNSIGNED_SHORT, surf->gizmo_index_array);
					} else {
						glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
						glDrawArrays(primitive_gl, 0, surf->vertex_cache.size());
					}
				} else {
					if (GLES1_CONFIG->support_vbo) {
						glBindBuffer(GL_ARRAY_BUFFER, 0);
					}
					glVertexPointer(3, GL_FLOAT, 0, surf->gizmo_vertex_array);

					if (!surf->color_cache.is_empty()) {
						glEnableClientState(GL_COLOR_ARRAY);
						glColorPointer(4, GL_FLOAT, 0, surf->color_cache.ptr());
					} else {
						glDisableClientState(GL_COLOR_ARRAY);
						GLES1::Router::color4(final_color.r, final_color.g, final_color.b, final_color.a);
					}

#ifdef REAL_T_IS_DOUBLE
					LocalVector<float> gizmo_uv_f;
#endif
					if (has_gizmo_tex && !surf->uv_cache.is_empty()) {
						glEnableClientState(GL_TEXTURE_COORD_ARRAY);
#ifdef REAL_T_IS_DOUBLE
						gizmo_uv_f.resize(surf->uv_cache.size() * 2);
						for (int u = 0; u < surf->uv_cache.size(); u++) {
							gizmo_uv_f[u * 2 + 0] = static_cast<float>(surf->uv_cache[u].x);
							gizmo_uv_f[u * 2 + 1] = static_cast<float>(surf->uv_cache[u].y);
						}
						glTexCoordPointer(2, GL_FLOAT, 0, gizmo_uv_f.ptr());
#else
						glTexCoordPointer(2, GL_FLOAT, 0, surf->uv_cache.ptr());
#endif
					} else {
						glDisableClientState(GL_TEXTURE_COORD_ARRAY);
					}

					if (surf->gizmo_index_array) {
						if (GLES1_CONFIG->support_vbo) {
							glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
						}
						glDrawElements(primitive_gl, surf->index_cache.size(), GL_UNSIGNED_SHORT, surf->gizmo_index_array);
					} else {
						if (GLES1_CONFIG->support_vbo) {
							glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
						}
						glDrawArrays(primitive_gl, 0, surf->vertex_cache.size());
					}
				}
			}

			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_gizmos: glDraw elements dispatch");
			glPopMatrix();
		}
	}

	// Clean up
	GLES1::Router::line_width(1.0f);
	GLES1::Router::point_size(1.0f);
	glDisable(GL_ALPHA_TEST);
	if (GLES1_CONFIG->support_alpha_test) {
		GLES1::Router::alpha_func(GL_ALWAYS, 0.0f);
	}
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glDisable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
	_gl_set_client_states(0);

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	scene_state.enable_gl_depth_draw(true);
	scene_state.enable_gl_blend(false);
	scene_state.enable_gl_depth_test(true);
	scene_state.set_gl_cull_mode(RS::CULL_MODE_DISABLED);

	_gl_teardown_editor_state();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_gizmos: cleanup");
}

void RasterizerSceneGLES1::_setup_gizmo_surface_material(const GeometryInstanceSurface *p_surf, Color &r_base_albedo, bool &r_has_texture) {
	r_base_albedo = Color(1.0f, 1.0f, 1.0f, 1.0f);
	r_has_texture = false;

	RID mat_rid = _editor_resolve_surface_material(p_surf);
	RID albedo_tex_rid;

	if (mat_rid.is_valid()) {
		GLES1::MaterialStorage *mat_storage = GLES1::MaterialStorage::get_singleton();

		Variant albedo_var = mat_storage->material_get_param(mat_rid, "albedo");
		if (albedo_var.get_type() == Variant::COLOR) {
			r_base_albedo = albedo_var;
		}

		Variant tex_var = mat_storage->material_get_param(mat_rid, "texture_albedo");
		if (tex_var.get_type() == Variant::RID) {
			albedo_tex_rid = tex_var;
		}

		if (p_surf->primitive == RS::PRIMITIVE_POINTS) {
			Variant pt_size = mat_storage->material_get_param(mat_rid, "point_size");
			if (pt_size.get_type() == Variant::FLOAT) {
				GLES1::Router::point_size(pt_size);
			} else {
				GLES1::Router::point_size(1.0f);
			}
		}
	}

	if (!albedo_tex_rid.is_valid() && p_surf->material && !p_surf->material->texture_cache.is_empty()) {
		albedo_tex_rid = p_surf->material->texture_cache[0];
	}

	r_has_texture = albedo_tex_rid.is_valid() && !p_surf->uv_cache.is_empty();
	if (r_has_texture) {
		GLES1::TextureStorage::get_singleton()->texture_bind_and_validate(
			albedo_tex_rid,
			GL_TEXTURE0,
			RS::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
			RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED
		);
		GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	} else {
		if (GLES1_CONFIG->max_texture_units > 1) {
			glActiveTexture(GL_TEXTURE0);
		}
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
	}

	_gl_setup_alpha_scissor(p_surf->material);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_setup_gizmo_surface_material");
}

void RasterizerSceneGLES1::_draw_editor_lines(const RenderDataGLES1 *p_render_data, bool p_flip_y) {
	// Restrict to viewports requesting the gizmo grid layer
	// (Node3DEditorViewport::GIZMO_BASE_LAYER == 25).
	if (!(p_render_data->camera_visible_layers & (1 << 25))) {
		return;
	}
	_gl_setup_editor_state(p_render_data, p_flip_y);

	float max_dist = p_render_data->cam_transform.origin.length() + p_render_data->z_far;
	if (Math::is_nan(max_dist) || Math::is_inf(max_dist)) {
		max_dist = 4096.0f;
	}

	// GLES1 doesn't like long distances (it starts
	// to jitter when drawing these long lines).
	// 2^12 stretches it far enough into "infinity"
	max_dist = CLAMP(max_dist, 4096.0f, 1048576.0f);

	GLES1::Router::scale(max_dist, max_dist, max_dist);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_lines: glScalef");

	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_TRUE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	// Width of the line.
	// 3.0 seems to be the magic number that draws it
	// similarly to the GLES1/GLES3 drivers.
	GLES1::Router::line_width(3.0f);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_lines: setup");

	_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_COLOR);

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
	}

	// Locally duplicate the colors so we can bake the dynamic Y-fade
	uint8_t dynamic_colors[48] = {};
	memcpy(dynamic_colors, LINE_COLOURS, sizeof(LINE_COLOURS));

	// Fade the alpha to 0 as the camera looks directly down the Y-axis.
	Vector3 view_dir = p_render_data->cam_transform.basis.get_column(2).normalized();
	constexpr float MAX_FADE = 0.5f;
	constexpr float FADE_RANGE = 0.15f;
	float y_dot = Math::abs(view_dir.y);
	float alpha_factor = 1.0f;

	if (y_dot > MAX_FADE) {
		alpha_factor = CLAMP(1.0f - ((y_dot - MAX_FADE) / FADE_RANGE), 0.0f, 1.0f);
	}

	uint8_t alpha_byte = static_cast<uint8_t>(alpha_factor * 255.0f);

	// Apply alpha to the Y-axis vertices (indices 4, 5, 6, 7 -> byte offsets + 3)
	dynamic_colors[4 * 4 + 3] = alpha_byte;
	dynamic_colors[5 * 4 + 3] = alpha_byte;
	dynamic_colors[6 * 4 + 3] = alpha_byte;
	dynamic_colors[7 * 4 + 3] = alpha_byte;

	glVertexPointer(3, GL_FLOAT, 0, LINE_VERTS);
	glColorPointer(4, GL_UNSIGNED_BYTE, 0, dynamic_colors);

	// Draw all 3 axies
	glDrawArrays(GL_LINES, 0, 12);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_lines: glDrawArrays");

	// Reset states
	_gl_set_client_states(0);
	GLES1::Router::line_width(1.0f); // Default value
	glDisable(GL_BLEND);

	_gl_teardown_editor_state();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_lines: cleanup");
}

void RasterizerSceneGLES1::_draw_editor_grid(const RenderDataGLES1 *p_render_data, bool p_flip_y) {
	if (render_list[RENDER_LIST_EDITOR_GRID].elements.is_empty()) {
		return;
	}

	// Setup the grid. The actual drawing is done after.

	const Vector3 cam_pos = p_render_data->cam_transform.origin;
	const Basis cam_basis = p_render_data->cam_transform.basis;
	const Basis inv_cam_basis = p_render_data->inv_cam_transform.basis;
	const Vector3 ortho_dir = cam_basis.xform(Vector3(0.0f, 0.0f, -1.0f));

	LocalVector<float> grid_verts;
	LocalVector<uint8_t> grid_colours;

	constexpr int SUBDIV_SEGMENTS = 16;

	for (uint32_t i = 0; i < render_list[RENDER_LIST_EDITOR_GRID].elements.size(); i++) {
		GeometryInstanceSurface *surf = render_list[RENDER_LIST_EDITOR_GRID].elements[i];
		if (!surf || !surf->owner || surf->primitive != RS::PRIMITIVE_LINES || surf->vertex_cache.is_empty()) {
			continue;
		}

		const RID mat_rid = _editor_resolve_surface_material(surf);
		if (!mat_rid.is_valid()) {
			continue;
		}

		// Filter out non-grid lines
		Variant gs = GLES1::MaterialStorage::get_singleton()->material_get_param(mat_rid, "grid_size");
		if (gs.get_type() != Variant::FLOAT) {
			continue;
		}

		const float grid_size = gs;
		if (grid_size <= 0.0f) {
			continue;
		}

		bool orthogonal = p_render_data->cam_orthogonal;
		Variant ortho_var = GLES1::MaterialStorage::get_singleton()->material_get_param(mat_rid, "orthogonal");
		if (ortho_var.get_type() == Variant::BOOL) {
			orthogonal = ortho_var;
		}

		const uint32_t v_count = surf->vertex_cache.size();
		const Vector3 *pos_ptr = surf->vertex_cache.ptr();
		const Vector3 *norm_ptr = (uint32_t)surf->normal_cache.size() == v_count ? surf->normal_cache.ptr() : nullptr;
		const Color *col_ptr = (uint32_t)surf->color_cache.size() == v_count ? surf->color_cache.ptr() : nullptr;
		const Transform3D &model_xform = surf->owner->transform;

		const uint32_t idx_count = surf->index_cache.size();
		const int32_t *idx_ptr = idx_count > 0 ? surf->index_cache.ptr() : nullptr;
		const uint32_t line_count = (idx_count > 0 ? idx_count : v_count) / 2;

		// Iterate over each line segment in the editor's grid mesh (covers X, Y, and Z grid planes)
		for (uint32_t l = 0; l < line_count; l++) {
			const uint32_t i0 = idx_ptr ? static_cast<uint32_t>(idx_ptr[l * 2 + 0]) : (l * 2 + 0);
			const uint32_t i1 = idx_ptr ? static_cast<uint32_t>(idx_ptr[l * 2 + 1]) : (l * 2 + 1);
			if (i0 >= v_count || i1 >= v_count) {
				continue;
			}

			const Vector3 p0 = model_xform.xform(pos_ptr[i0]);
			const Vector3 p1 = model_xform.xform(pos_ptr[i1]);

			const Vector3 n0 = norm_ptr ? model_xform.basis.xform(norm_ptr[i0]).normalized() : Vector3(0.0f, 1.0f, 0.0f);
			const Vector3 n1 = norm_ptr ? model_xform.basis.xform(norm_ptr[i1]).normalized() : Vector3(0.0f, 1.0f, 0.0f);

			Color c0 = col_ptr ? col_ptr[i0] : Color(0.5f, 0.5f, 0.5f, 0.5f);
			Color c1 = col_ptr ? col_ptr[i1] : Color(0.5f, 0.5f, 0.5f, 0.5f);

			for (int s = 0; s < SUBDIV_SEGMENTS; s++) {
				const float t0 = static_cast<float>(s) / static_cast<float>(SUBDIV_SEGMENTS);
				const float t1 = static_cast<float>(s + 1) / static_cast<float>(SUBDIV_SEGMENTS);

				const Vector3 wp0 = p0.lerp(p1, t0);
				const Vector3 wp1 = p0.lerp(p1, t1);

				const Vector3 wn0 = n0.lerp(n1, t0).normalized();
				const Vector3 wn1 = n0.lerp(n1, t1).normalized();

				// Replicate the fragment shader's world normal and camera world calculation
				const Vector3 view_n0 = inv_cam_basis.xform(wn0).normalized();
				const Vector3 view_n1 = inv_cam_basis.xform(wn1).normalized();

				const Vector3 world_n0 = cam_basis.xform(view_n0);
				const Vector3 world_n1 = cam_basis.xform(view_n1);

				const Vector3 plane_pos0 = cam_pos * (Vector3(1.0f, 1.0f, 1.0f) - world_n0);
				const Vector3 plane_pos1 = cam_pos * (Vector3(1.0f, 1.0f, 1.0f) - world_n1);

				// Calculate radial fade-out distance from the camera projection on the grid plane
				const float dist_fade0 = Math::smoothstep(0.02f, 0.3f, 1.0f - static_cast<float>((wp0.distance_to(plane_pos0) / grid_size)));
				const float dist_fade1 = Math::smoothstep(0.02f, 0.3f, 1.0f - static_cast<float>((wp1.distance_to(plane_pos1) / grid_size)));

				if (dist_fade0 <= 0.0f && dist_fade1 <= 0.0f) {
					continue;
				}

				// Calculate grazing angle fade.
				const Vector3 dir0 = orthogonal ? ortho_dir : (cam_pos - wp0).normalized();
				const Vector3 dir1 = orthogonal ? ortho_dir : (cam_pos - wp1).normalized();

				const float angle_fade0 = Math::smoothstep(0.05f, 0.2f, static_cast<float>(Math::abs(dir0.dot(wn0))));
				const float angle_fade1 = Math::smoothstep(0.05f, 0.2f, static_cast<float>(Math::abs(dir1.dot(wn1))));

				const Color sc0 = c0.lerp(c1, t0);
				const Color sc1 = c0.lerp(c1, t1);

				const float a0 = sc0.a * dist_fade0 * angle_fade0;
				const float a1 = sc1.a * dist_fade1 * angle_fade1;

				// Push only visible geometry to the buffers
				if (a0 <= 0.0f && a1 <= 0.0f) {
					continue;
				}

				const uint32_t v_base = grid_verts.size();
				grid_verts.resize(v_base + 6);
				grid_verts[v_base + 0] = wp0.x;
				grid_verts[v_base + 1] = wp0.y;
				grid_verts[v_base + 2] = wp0.z;
				grid_verts[v_base + 3] = wp1.x;
				grid_verts[v_base + 4] = wp1.y;
				grid_verts[v_base + 5] = wp1.z;

				const uint32_t c_base = grid_colours.size();
				grid_colours.resize(c_base + 8);
				grid_colours[c_base + 0] = static_cast<uint8_t>(CLAMP(sc0.r * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 1] = static_cast<uint8_t>(CLAMP(sc0.g * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 2] = static_cast<uint8_t>(CLAMP(sc0.b * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 3] = static_cast<uint8_t>(CLAMP(a0 * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 4] = static_cast<uint8_t>(CLAMP(sc1.r * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 5] = static_cast<uint8_t>(CLAMP(sc1.g * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 6] = static_cast<uint8_t>(CLAMP(sc1.b * 255.0f, 0.0f, 255.0f));
				grid_colours[c_base + 7] = static_cast<uint8_t>(CLAMP(a1 * 255.0f, 0.0f, 255.0f));
			}
		}
	}

	if (grid_verts.is_empty()) {
		return;
	}

	// Draw the grid
	_gl_setup_editor_state(p_render_data, p_flip_y);

	scene_state.enable_gl_depth_test(true);
	scene_state.enable_gl_depth_draw(false);
	scene_state.enable_gl_blend(true);
	if (GLES1_CONFIG->support_blend_subtract) {
		glBlendEquationOES(GL_FUNC_ADD_OES);
	}
	if (GLES1_CONFIG->support_blend_func_separate) {
		glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	} else {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	GLES1::Router::line_width(1.0f);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_grid: state setup");

	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_grid: unbind VBOs");
	}
	_gl_set_client_states(GL_CLIENT_STATE_VERTEX | GL_CLIENT_STATE_COLOR);

	glVertexPointer(3, GL_FLOAT, 0, grid_verts.ptr());
	glColorPointer(4, GL_UNSIGNED_BYTE, 0, grid_colours.ptr());
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_grid: attribute pointers");

	glDrawArrays(GL_LINES, 0, grid_verts.size() / 3);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_grid: glDrawArrays");

	// Reset states
	_gl_set_client_states(0);
	scene_state.enable_gl_blend(false);
	scene_state.enable_gl_depth_draw(true);

	_gl_teardown_editor_state();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_draw_editor_grid: cleanup");
}

#endif // TOOLS_ENABLED

/* BINDING UTILITIES */

void RasterizerSceneGLES1::_bind_sky_directional_lights(RID p_version, SkyShaderGLES1::ShaderVariant p_variant, uint64_t p_spec_constants) {
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();

	material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHT_COUNT, (int)sky_globals.directional_light_count, p_version, p_variant, p_spec_constants);
	for (uint32_t i = 0; i < sky_globals.directional_light_count; i++) {
		const DirectionalLightData &light = sky_globals.directional_lights[i];
		Vector4 dir_energy(light.direction[0], light.direction[1], light.direction[2], light.energy);
		Vector4 col_size(light.color[0], light.color[1], light.color[2], light.size);
		int32_t enabled = light.enabled ? 1 : 0;

		switch (i) {
			case 0:
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_0_DIRECTION_ENERGY, dir_energy, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_0_COLOR_SIZE, col_size, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_0_ENABLED, enabled, p_version, p_variant, p_spec_constants);
				break;
			case 1:
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_1_DIRECTION_ENERGY, dir_energy, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_1_COLOR_SIZE, col_size, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_1_ENABLED, enabled, p_version, p_variant, p_spec_constants);
				break;
			case 2:
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_2_DIRECTION_ENERGY, dir_energy, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_2_COLOR_SIZE, col_size, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_2_ENABLED, enabled, p_version, p_variant, p_spec_constants);
				break;
			case 3:
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_3_DIRECTION_ENERGY, dir_energy, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_3_COLOR_SIZE, col_size, p_version, p_variant, p_spec_constants);
				material_storage->shaders.sky_shader.version_set_uniform(SkyShaderGLES1::DIRECTIONAL_LIGHTS_DATA_3_ENABLED, enabled, p_version, p_variant, p_spec_constants);
				break;
		}
	}
}

void RasterizerSceneGLES1::_bind_scene_camera_uniforms(RID p_version, SceneShaderGLES1::ShaderVariant p_variant, uint64_t p_spec_constants) {
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();

	Projection proj = _gl_array_to_projection(scene_state.ubo.projection_matrix);
	Projection inv_proj = _gl_array_to_projection(scene_state.ubo.inv_projection_matrix);

	Transform3D view;
	_gl_reconstruct_view_matrix(view, scene_state.ubo.view_matrix);

	Transform3D inv_view;
	_gl_reconstruct_view_matrix(inv_view, scene_state.ubo.inv_view_matrix);

	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::PROJECTION_MATRIX, proj, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::INV_PROJECTION_MATRIX, inv_proj, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::VIEW_MATRIX, view, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::INV_VIEW_MATRIX, inv_view, p_version, p_variant, p_spec_constants);

	Vector2 vp_size(scene_state.ubo.viewport_size[0], scene_state.ubo.viewport_size[1]);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::VIEWPORT_SIZE, vp_size, p_version, p_variant, p_spec_constants);

	Vector2 screen_pixel_size(scene_state.ubo.screen_pixel_size[0], scene_state.ubo.screen_pixel_size[1]);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::SCREEN_PIXEL_SIZE, screen_pixel_size, p_version, p_variant, p_spec_constants);

	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::TIME, (float)scene_state.ubo.time, p_version, p_variant, p_spec_constants);

	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::AMBIENT_LIGHT_COLOR_ENERGY, Color(scene_state.ubo.ambient_light_color_energy[0], scene_state.ubo.ambient_light_color_energy[1], scene_state.ubo.ambient_light_color_energy[2], scene_state.ubo.ambient_light_color_energy[3]), p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::AMBIENT_COLOR_SKY_MIX, scene_state.ubo.ambient_color_sky_mix, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::USE_AMBIENT_LIGHT, (bool)scene_state.ubo.use_ambient_light, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::USE_AMBIENT_CUBEMAP, (bool)scene_state.ubo.use_ambient_cubemap, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::USE_REFLECTION_CUBEMAP, (bool)scene_state.ubo.use_reflection_cubemap, p_version, p_variant, p_spec_constants);

	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::Z_FAR, scene_state.ubo.z_far, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::Z_NEAR, scene_state.ubo.z_near, p_version, p_variant, p_spec_constants);

	const bool fog_active = scene_state.ubo.fog_enabled && !(p_spec_constants & SceneShaderGLES1::DISABLE_FOG);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_ENABLED, fog_active, p_version, p_variant, p_spec_constants);
	if (fog_active) {
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_MODE, (int)scene_state.ubo.fog_mode, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_DENSITY, scene_state.ubo.fog_density, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_HEIGHT, scene_state.ubo.fog_height, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_HEIGHT_DENSITY, scene_state.ubo.fog_height_density, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_DEPTH_CURVE, scene_state.ubo.fog_depth_curve, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_DEPTH_BEGIN, scene_state.ubo.fog_depth_begin, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_DEPTH_END, scene_state.ubo.fog_depth_end, p_version, p_variant, p_spec_constants);
		const Vector3 fog_color_vec = scene_state.is_additive_pass
				? Vector3(0.0f, 0.0f, 0.0f)
				: Vector3(scene_state.ubo.fog_light_color[0], scene_state.ubo.fog_light_color[1], scene_state.ubo.fog_light_color[2]);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_LIGHT_COLOR, fog_color_vec, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_SUN_SCATTER, scene_state.ubo.fog_sun_scatter, p_version, p_variant, p_spec_constants);
		material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::FOG_AERIAL_PERSPECTIVE, scene_state.ubo.fog_aerial_perspective, p_version, p_variant, p_spec_constants);
	}

	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::EXPOSURE, scene_state.tonemap_ubo.exposure, p_version, p_variant, p_spec_constants);
	material_storage->shaders.scene_shader.version_set_uniform(SceneShaderGLES1::WHITE, scene_state.tonemap_ubo.white, p_version, p_variant, p_spec_constants);
}

template <RasterizerSceneGLES1::RenderListType p_render_list, RasterizerSceneGLES1::PassMode p_pass_mode>
void RasterizerSceneGLES1::_fill_render_list(const RenderDataGLES1 *p_render_data, bool p_append) {
	GLES1::MeshStorage *mesh_storage = GLES1::MeshStorage::get_singleton();

	if constexpr (p_render_list == RENDER_LIST_OPAQUE) {
		scene_state.used_screen_texture = false;
		scene_state.used_normal_texture = false;
		scene_state.used_depth_texture = false;
#ifdef TOOLS_ENABLED
		render_list[RENDER_LIST_GIZMOS].clear();
		render_list[RENDER_LIST_EDITOR_GRID].clear();
#endif
	}

	Plane near_plane;
	if (p_render_data->cam_orthogonal) {
		near_plane = Plane(-p_render_data->cam_transform.basis.get_column(Vector3::AXIS_Z), p_render_data->cam_transform.origin);
		near_plane.d += p_render_data->cam_projection.get_z_near();
	}
	float z_max = p_render_data->cam_projection.get_z_far() - p_render_data->cam_projection.get_z_near();

	RenderList *rl = &render_list[p_render_list];
	_update_dirty_geometry_instances();

	if (!p_append) {
		rl->clear();
		if constexpr (p_render_list == RENDER_LIST_OPAQUE) {
			render_list[RENDER_LIST_ALPHA].clear();
		}
	}

	for (int i = 0; i < (int)p_render_data->instances->size(); i++) {
		GeometryInstanceGLES1 *inst = static_cast<GeometryInstanceGLES1 *>((*p_render_data->instances)[i]);

		Vector3 center = inst->transform.origin;
		if (p_render_data->cam_orthogonal) {
			if (inst->use_aabb_center) {
				center = inst->transformed_aabb.get_support(-near_plane.normal);
			}
			inst->depth = near_plane.distance_to(center) - inst->sorting_offset;
		} else {
			if (inst->use_aabb_center) {
				center = inst->transformed_aabb.position + (inst->transformed_aabb.size * 0.5);
			}
			inst->depth = p_render_data->cam_transform.origin.distance_to(center) - inst->sorting_offset;
		}
		uint32_t depth_layer = CLAMP(int(inst->depth * 16 / z_max), 0, 15);

		if constexpr (p_pass_mode == PASS_MODE_COLOR) {
			inst->light_passes.clear();
			inst->spot_light_gl_cache.clear();
			inst->omni_light_gl_cache.clear();
			inst->reflection_probes_local_transform_cache.clear();
			inst->reflection_probe_rid_cache.clear();

			const uint64_t current_frame = RSG::rasterizer->get_frame_number();
			GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();

			for (int light_kind = 0; light_kind < 2; light_kind++) {
				const uint32_t paired_count = (light_kind == 0) ? inst->paired_omni_light_count : inst->paired_spot_light_count;
				const LocalVector<RID> &paired_lights = (light_kind == 0) ? inst->paired_omni_lights : inst->paired_spot_lights;
				LocalVector<uint32_t> &gl_cache = (light_kind == 0) ? inst->omni_light_gl_cache : inst->spot_light_gl_cache;

				for (uint32_t j = 0; j < paired_count; j++) {
					RID light_instance = paired_lights[j];
					if (light_storage->light_instance_get_render_pass(light_instance) != current_frame) {
						continue;
					}
					gl_cache.push_back((uint32_t)light_storage->light_instance_get_gl_id(light_instance));
				}
			}
		}

		GeometryInstanceSurface *surf = inst->surface_caches;

#ifdef TOOLS_ENABLED
		// Intercept gizmos across all 4 split editor viewports and bypass the standard batching queues.
		// (Node3DEditorViewport::GIZMO_BASE_LAYER == 27, layers 27..30).
		constexpr uint32_t GIZMO_VIEWPORT_LAYERS_MASK = (0xFU << 27);
		if (inst->layer_mask & GIZMO_VIEWPORT_LAYERS_MASK) {
			while (surf) {
				if constexpr (p_pass_mode == PASS_MODE_COLOR) {
					render_list[RENDER_LIST_GIZMOS].add_element(surf);
				}
				surf = surf->next;
			}
			continue; // Discard from normal batching queues
		}

		// Intercept editor grid and origin lines.
		// (Node3DEditorViewport::GIZMO_GRID_LAYER == 25).
		if (inst->layer_mask & (1 << 25)) {
			while (surf) {
				if constexpr (p_pass_mode == PASS_MODE_COLOR) {
					render_list[RENDER_LIST_EDITOR_GRID].add_element(surf);
				}
				surf = surf->next;
			}
			continue; // Discard from normal batching queues
		}
#endif

		float lod_distance = 0.0;

		if (p_render_data->cam_orthogonal) {
			lod_distance = 1.0;
		} else {
			Vector3 aabb_min = inst->transformed_aabb.position;
			Vector3 aabb_max = inst->transformed_aabb.position + inst->transformed_aabb.size;
			Vector3 camera_position = p_render_data->main_cam_transform.origin;
			Vector3 surface_distance = Vector3(0.0, 0.0, 0.0).max(aabb_min - camera_position).max(camera_position - aabb_max);

			lod_distance = surface_distance.length();
		}

		while (surf) {
			// LOD

			if (p_render_data->screen_mesh_lod_threshold > 0.0 && mesh_storage->mesh_surface_has_lod(surf->surface)) {
				uint32_t indices = 0;
				surf->lod_index = mesh_storage->mesh_surface_get_lod(surf->surface, inst->lod_model_scale * inst->lod_bias, lod_distance * p_render_data->lod_distance_multiplier, p_render_data->screen_mesh_lod_threshold, indices);
				surf->index_count = indices;

				if (p_render_data->render_info) {
					indices = _gl_indices_to_primitives_3d(surf->primitive, indices);
					indices *= inst->instance_count > 0 ? inst->instance_count : 1;
					if constexpr (p_render_list == RENDER_LIST_OPAQUE) { //opaque
						p_render_data->render_info->info[RS::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RS::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += indices;
					} else if constexpr (p_render_list == RENDER_LIST_SECONDARY) { //shadow
						p_render_data->render_info->info[RS::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RS::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += indices;
					}
				}

			} else {
				surf->lod_index = 0;

				if (p_render_data->render_info) {
					uint32_t to_draw = mesh_storage->mesh_surface_get_vertices_drawn_count(surf->surface);
					to_draw = _gl_indices_to_primitives_3d(surf->primitive, to_draw);
					to_draw *= inst->instance_count > 0 ? inst->instance_count : 1;
					if constexpr (p_render_list == RENDER_LIST_OPAQUE) { //opaque
						p_render_data->render_info->info[RS::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RS::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += to_draw;
					} else if constexpr (p_render_list == RENDER_LIST_SECONDARY) { //shadow
						p_render_data->render_info->info[RS::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RS::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += to_draw;
					}
				}
			}

			if constexpr (p_pass_mode == PASS_MODE_COLOR) {
				surf->distance_fade_alpha = _evaluate_distance_fade(surf, p_render_data, center, inst->depth);
				if (surf->distance_fade_alpha <= 0.001f) {
					surf = surf->next;
					continue;
				}
				const bool fading_alpha = (surf->distance_fade_alpha < 0.999f);

#ifdef DEBUG_ENABLED
				bool force_alpha = unlikely(get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_OVERDRAW) || fading_alpha;
#else
				bool force_alpha = fading_alpha;
#endif
				if (!force_alpha && (surf->flags & (GeometryInstanceSurface::FLAG_PASS_DEPTH | GeometryInstanceSurface::FLAG_PASS_OPAQUE))) {
					rl->add_element(surf);
				}
				if (force_alpha || (surf->flags & GeometryInstanceSurface::FLAG_PASS_ALPHA)) {
					render_list[RENDER_LIST_ALPHA].add_element(surf);
				}

				if (surf->flags & GeometryInstanceSurface::FLAG_USES_SCREEN_TEXTURE) {
					scene_state.used_screen_texture = true;
				}
				if (surf->flags & GeometryInstanceSurface::FLAG_USES_NORMAL_TEXTURE) {
					scene_state.used_normal_texture = true;
				}
				if (surf->flags & GeometryInstanceSurface::FLAG_USES_DEPTH_TEXTURE) {
					scene_state.used_depth_texture = true;
				}
			} else if constexpr (p_pass_mode == PASS_MODE_SHADOW) {
				if (surf->flags & GeometryInstanceSurface::FLAG_PASS_SHADOW) {
					rl->add_element(surf);
				}
			} else if constexpr (p_pass_mode == PASS_MODE_MATERIAL) {
				if (surf->flags & (GeometryInstanceSurface::FLAG_PASS_DEPTH | GeometryInstanceSurface::FLAG_PASS_OPAQUE | GeometryInstanceSurface::FLAG_PASS_ALPHA)) {
					rl->add_element(surf);
				}
			} else {
				if (surf->flags & (GeometryInstanceSurface::FLAG_PASS_DEPTH | GeometryInstanceSurface::FLAG_PASS_OPAQUE)) {
					rl->add_element(surf);
				}
			}

			surf->sort.depth_layer = depth_layer;
			surf = surf->next;
		}
	}
}

// Needs to be called after _setup_lights so that directional_light_count is accurate.
void RasterizerSceneGLES1::_setup_environment(const RenderDataGLES1 *p_render_data, bool p_no_fog, const Size2i &p_screen_size, bool p_flip_y, const Color &p_default_bg_color, bool p_pancake_shadows, float p_shadow_bias) {
	Projection correction;
	correction.set_depth_correction(p_flip_y, true, false);
	Projection projection = correction * p_render_data->cam_projection;

	GLES1::MaterialStorage::store_camera(projection, scene_state.ubo.projection_matrix);
	GLES1::MaterialStorage::store_camera(projection.inverse(), scene_state.ubo.inv_projection_matrix);
	GLES1::MaterialStorage::store_transform(p_render_data->cam_transform, scene_state.ubo.inv_view_matrix);
	GLES1::MaterialStorage::store_transform(p_render_data->inv_cam_transform, scene_state.ubo.view_matrix);
	GLES1::MaterialStorage::store_transform(p_render_data->main_cam_transform, scene_state.ubo.main_cam_inv_view_matrix);
	scene_state.ubo.camera_visible_layers = p_render_data->camera_visible_layers;

	scene_state.ubo.z_far = p_render_data->z_far;
	scene_state.ubo.z_near = p_render_data->z_near;

	scene_state.ubo.viewport_size[0] = p_screen_size.x;
	scene_state.ubo.viewport_size[1] = p_screen_size.y;

	Size2 screen_pixel_size = Vector2(1.0, 1.0) / Size2(p_screen_size);
	scene_state.ubo.screen_pixel_size[0] = screen_pixel_size.x;
	scene_state.ubo.screen_pixel_size[1] = screen_pixel_size.y;

	scene_state.ubo.time = time;

	scene_state.tonemap_ubo.exposure = 1.0;
	scene_state.tonemap_ubo.white = 1.0;

	if (p_render_data->camera_attributes.is_valid()) {
		scene_state.tonemap_ubo.exposure *= RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
	}

	if (get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_UNSHADED) {
		// Unshaded debug mode overrides environment lighting with flat white ambient light
		// and disables fog so surfaces render with raw albedo.
		scene_state.ubo.use_ambient_light = 1;
		scene_state.ubo.ambient_light_color_energy[0] = 1.0f;
		scene_state.ubo.ambient_light_color_energy[1] = 1.0f;
		scene_state.ubo.ambient_light_color_energy[2] = 1.0f;
		scene_state.ubo.ambient_light_color_energy[3] = 1.0f;
		scene_state.ubo.use_ambient_cubemap = 0;
		scene_state.ubo.use_reflection_cubemap = 0;
		scene_state.ubo.fog_enabled = false;
		scene_state.sky_top_color = Color(1.0f, 1.0f, 1.0f, 1.0f);
		scene_state.ground_bottom_color = Color(1.0f, 1.0f, 1.0f, 1.0f);
	} else if (is_environment(p_render_data->environment)) {
		RS::EnvironmentBG env_bg = environment_get_background(p_render_data->environment);
		RS::EnvironmentAmbientSource ambient_src = environment_get_ambient_source(p_render_data->environment);
		float bg_energy_multiplier = environment_get_bg_energy_multiplier(p_render_data->environment);

		scene_state.ubo.ambient_light_color_energy[3] = bg_energy_multiplier;
		scene_state.ubo.ambient_color_sky_mix = environment_get_ambient_sky_contribution(p_render_data->environment);
		scene_state.ubo.fog_enabled = !p_no_fog && environment_get_fog_enabled(p_render_data->environment);
		scene_state.ubo.fog_mode = uint32_t(environment_get_fog_mode(p_render_data->environment));
		scene_state.ubo.fog_density = environment_get_fog_density(p_render_data->environment);
		scene_state.ubo.fog_height = environment_get_fog_height(p_render_data->environment);
		scene_state.ubo.fog_height_density = environment_get_fog_height_density(p_render_data->environment);
		scene_state.ubo.fog_depth_curve = environment_get_fog_depth_curve(p_render_data->environment);
		scene_state.ubo.fog_depth_begin = environment_get_fog_depth_begin(p_render_data->environment);
		float fog_depth_end = environment_get_fog_depth_end(p_render_data->environment);
		if (fog_depth_end <= 0.0f) {
			fog_depth_end = scene_state.ubo.z_far;
		}
		scene_state.ubo.fog_depth_end = fog_depth_end;
		scene_state.ubo.fog_sun_scatter = environment_get_fog_sun_scatter(p_render_data->environment);
		scene_state.ubo.fog_aerial_perspective = environment_get_fog_aerial_perspective(p_render_data->environment);
		Color fog_color = environment_get_fog_light_color(p_render_data->environment).srgb_to_linear() * environment_get_fog_light_energy(p_render_data->environment);
		scene_state.ubo.fog_light_color[0] = fog_color.r;
		scene_state.ubo.fog_light_color[1] = fog_color.g;
		scene_state.ubo.fog_light_color[2] = fog_color.b;

		if (ambient_src == RS::ENV_AMBIENT_SOURCE_BG && (env_bg == RS::ENV_BG_CLEAR_COLOR || env_bg == RS::ENV_BG_COLOR)) {
			Color color = env_bg == RS::ENV_BG_CLEAR_COLOR ? p_default_bg_color : environment_get_bg_color(p_render_data->environment);
			color = color.srgb_to_linear();

			scene_state.sky_top_color = color;
			scene_state.ground_bottom_color = color;

			scene_state.ubo.ambient_light_color_energy[0] = Math::sqrt(color.r * bg_energy_multiplier);
			scene_state.ubo.ambient_light_color_energy[1] = Math::sqrt(color.g * bg_energy_multiplier);
			scene_state.ubo.ambient_light_color_energy[2] = Math::sqrt(color.b * bg_energy_multiplier);

			scene_state.sky_top_color.r = scene_state.ubo.ambient_light_color_energy[0];
			scene_state.sky_top_color.g = scene_state.ubo.ambient_light_color_energy[1];
			scene_state.sky_top_color.b = scene_state.ubo.ambient_light_color_energy[2];
			scene_state.ground_bottom_color = scene_state.sky_top_color;

			scene_state.ubo.use_ambient_light = 1;
		} else {
			float energy = environment_get_ambient_light_energy(p_render_data->environment);
			Color color = environment_get_ambient_light(p_render_data->environment);

			scene_state.sky_top_color = color;
			scene_state.ground_bottom_color = color;

			if (ambient_src == RS::ENV_AMBIENT_SOURCE_SKY || (ambient_src == RS::ENV_AMBIENT_SOURCE_BG && env_bg == RS::ENV_BG_SKY)) {
				RID sky_rid = environment_get_sky(p_render_data->environment);
				if (sky_rid.is_valid()) {
					Sky *sky = sky_owner.get_or_null(sky_rid);
					if (sky) {
						color = sky->ambient_fallback;
						scene_state.sky_top_color = color;
						scene_state.ground_bottom_color = color;

						if (sky->material.is_valid()) {
							scene_state.sky_top_color = sky->sky_top_color;
							scene_state.ground_bottom_color = sky->ground_bottom_color;
						}
					}
				}
			}

			color = color.srgb_to_linear();
			scene_state.sky_top_color = scene_state.sky_top_color.srgb_to_linear();
			scene_state.ground_bottom_color = scene_state.ground_bottom_color.srgb_to_linear();

			scene_state.ubo.ambient_light_color_energy[0] = Math::sqrt(color.r * energy);
			scene_state.ubo.ambient_light_color_energy[1] = Math::sqrt(color.g * energy);
			scene_state.ubo.ambient_light_color_energy[2] = Math::sqrt(color.b * energy);

			scene_state.sky_top_color.r = Math::sqrt(scene_state.sky_top_color.r * energy);
			scene_state.sky_top_color.g = Math::sqrt(scene_state.sky_top_color.g * energy);
			scene_state.sky_top_color.b = Math::sqrt(scene_state.sky_top_color.b * energy);

			scene_state.ground_bottom_color.r = Math::sqrt(scene_state.ground_bottom_color.r * energy);
			scene_state.ground_bottom_color.g = Math::sqrt(scene_state.ground_bottom_color.g * energy);
			scene_state.ground_bottom_color.b = Math::sqrt(scene_state.ground_bottom_color.b * energy);

			if (
				ambient_src == RS::ENV_AMBIENT_SOURCE_COLOR ||
				ambient_src == RS::ENV_AMBIENT_SOURCE_SKY ||
				(ambient_src == RS::ENV_AMBIENT_SOURCE_BG && env_bg == RS::ENV_BG_SKY)
			) {
				scene_state.ubo.use_ambient_light = 1;
			} else {
				scene_state.ubo.use_ambient_light = 0;
			}
		}
	} else {
		scene_state.ubo.use_ambient_light = 0;
		scene_state.ubo.ambient_light_color_energy[0] = Math::sqrt(p_default_bg_color.r);
		scene_state.ubo.ambient_light_color_energy[1] = Math::sqrt(p_default_bg_color.g);
		scene_state.ubo.ambient_light_color_energy[2] = Math::sqrt(p_default_bg_color.b);
		scene_state.ubo.ambient_light_color_energy[3] = 1.0f;

		scene_state.sky_top_color = Color(scene_state.ubo.ambient_light_color_energy[0], scene_state.ubo.ambient_light_color_energy[1], scene_state.ubo.ambient_light_color_energy[2], 1.0f);
		scene_state.ground_bottom_color = scene_state.sky_top_color;

		scene_state.ubo.fog_enabled = false;

		scene_state.ubo.fog_light_color[0] = p_default_bg_color.r;
		scene_state.ubo.fog_light_color[1] = p_default_bg_color.g;
		scene_state.ubo.fog_light_color[2] = p_default_bg_color.b;
	}
}

// Puts lights into Uniform Buffers. Needs to be called before _fill_list as this caches the index of each light in the Uniform Buffer
void RasterizerSceneGLES1::_setup_lights(const RenderDataGLES1 *p_render_data, bool p_using_shadows, uint32_t &r_directional_light_count, uint32_t &r_omni_light_count, uint32_t &r_spot_light_count, uint32_t &r_directional_shadow_count) {
	GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();

	const PagedArray<RID> &lights = *p_render_data->lights;

	r_directional_light_count = 0;
	r_omni_light_count = 0;
	r_spot_light_count = 0;
	r_directional_shadow_count = 0;

	int num_lights = lights.size();

	for (int i = 0; i < num_lights; i++) {
		GLES1::LightInstance *li = GLES1::LightStorage::get_singleton()->get_light_instance(lights[i]);
		if (!li) {
			continue;
		}
		RID base = li->light;

		ERR_CONTINUE(base.is_null());

		RS::LightType type = light_storage->light_get_type(base);
		switch (type) {
			case RS::LIGHT_DIRECTIONAL: {
				if (r_directional_light_count >= RendererSceneRender::MAX_DIRECTIONAL_LIGHTS || light_storage->light_directional_get_sky_mode(base) == RS::LIGHT_DIRECTIONAL_SKY_MODE_SKY_ONLY) {
					continue;
				}

				DirectionalLightData &light_data = scene_state.directional_lights[r_directional_light_count];
				Transform3D light_transform = li->transform;
				Vector3 direction = light_transform.basis.xform(Vector3(0, 0, 1)).normalized();

				light_data.direction[0] = direction.x;
				light_data.direction[1] = direction.y;
				light_data.direction[2] = direction.z;
				light_data.bake_mode = light_storage->light_get_bake_mode(base);

				float sign = light_storage->light_is_negative(base) ? -1 : 1;
				light_data.energy = sign * light_storage->light_get_param(base, RS::LIGHT_PARAM_ENERGY);

				if (is_using_physical_light_units()) {
					light_data.energy *= light_storage->light_get_param(base, RS::LIGHT_PARAM_INTENSITY);
				}

				if (p_render_data->camera_attributes.is_valid()) {
					light_data.energy *= RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
				}

				Color srgb_col = light_storage->light_get_color(base);
				light_data.color[0] = srgb_col.r * light_data.energy;
				light_data.color[1] = srgb_col.g * light_data.energy;
				light_data.color[2] = srgb_col.b * light_data.energy;

				float size = light_storage->light_get_param(base, RS::LIGHT_PARAM_SIZE);
				light_data.size = 1.0f - Math::cos(Math::deg_to_rad(size));

				bool has_shadow = p_using_shadows && light_storage->light_has_shadow(base);
				light_data.shadow_opacity = has_shadow ? light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_OPACITY) : 0.0f;

				if (has_shadow && r_directional_shadow_count < MAX_DIRECTIONAL_LIGHTS) {
					DirectionalShadowData &shadow_data = scene_state.directional_shadows[r_directional_shadow_count];
					RS::LightDirectionalShadowMode shadow_mode = light_storage->light_directional_get_shadow_mode(base);
					int limit = shadow_mode == RS::LIGHT_DIRECTIONAL_SHADOW_ORTHOGONAL ? 0 : (shadow_mode == RS::LIGHT_DIRECTIONAL_SHADOW_PARALLEL_2_SPLITS ? 1 : 3);

					shadow_data.shadow_atlas_pixel_size = 1.0f / MAX(1.0f, light_storage->directional_shadow_get_size());
					shadow_data.blend_splits = uint32_t((shadow_mode != RS::LIGHT_DIRECTIONAL_SHADOW_ORTHOGONAL) && light_storage->light_directional_get_blend_splits(base));

					for (int j = 0; j < 4; j++) {
						Rect2 atlas_rect = li->shadow_transform[j].atlas_rect;
						Projection correction;
						correction.set_depth_correction(false, true, false);
						Projection matrix = correction * li->shadow_transform[j].camera;
						float split = li->shadow_transform[MIN(limit, j)].split;

						Projection bias;
						bias.set_light_bias();
						Projection rectm;
						rectm.set_light_atlas_rect(atlas_rect);

						Transform3D modelview = li->shadow_transform[j].transform.affine_inverse();

						shadow_data.direction[0] = light_data.direction[0];
						shadow_data.direction[1] = light_data.direction[1];
						shadow_data.direction[2] = light_data.direction[2];

						Projection shadow_mtx = rectm * bias * matrix * modelview;
						shadow_data.shadow_split_offsets[j] = split;
						shadow_data.shadow_normal_bias[j] = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_NORMAL_BIAS) * li->shadow_transform[j].shadow_texel_size;
						GLES1::MaterialStorage::store_camera(shadow_mtx, shadow_data.shadow_matrices[j]);
					}
					float fade_start = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_FADE_START);
					shadow_data.fade_from = -shadow_data.shadow_split_offsets[3] * MIN(fade_start, 0.999f);
					shadow_data.fade_to = -shadow_data.shadow_split_offsets[3];

					r_directional_shadow_count++;
				}

				r_directional_light_count++;
			} break;
			case RS::LIGHT_OMNI:
			case RS::LIGHT_SPOT: {
				const bool is_omni = (type == RS::LIGHT_OMNI);
				uint32_t &light_count = is_omni ? r_omni_light_count : r_spot_light_count;
				if (light_count >= (uint32_t)GLES1_CONFIG->max_renderable_lights) {
					continue;
				}
				const real_t distance = p_render_data->cam_transform.origin.distance_to(li->transform.origin);

				if (light_storage->light_is_distance_fade_enabled(li->light)) {
					const float fade_begin = light_storage->light_get_distance_fade_begin(li->light);
					const float fade_length = light_storage->light_get_distance_fade_length(li->light);

					if (distance > fade_begin + fade_length) {
						continue;
					}
				}

				InstanceSort<GLES1::LightInstance> *sort_arr = is_omni ? scene_state.omni_light_sort : scene_state.spot_light_sort;
				sort_arr[light_count].instance = li;
				sort_arr[light_count].depth = distance;
				light_count++;
			} break;
		}
		li->last_pass = RSG::rasterizer->get_frame_number();
	}

	if (r_omni_light_count) {
		SortArray<InstanceSort<GLES1::LightInstance>> sorter{};
		sorter.sort(scene_state.omni_light_sort, r_omni_light_count);
	}

	if (r_spot_light_count) {
		SortArray<InstanceSort<GLES1::LightInstance>> sorter{};
		sorter.sort(scene_state.spot_light_sort, r_spot_light_count);
	}

	for (uint32_t i = 0; i < (r_omni_light_count + r_spot_light_count); i++) {
		uint32_t index = (i < r_omni_light_count) ? i : i - r_omni_light_count;
		LightData &light_data = (i < r_omni_light_count) ? scene_state.omni_lights[index] : scene_state.spot_lights[index];
		RS::LightType type = (i < r_omni_light_count) ? RS::LIGHT_OMNI : RS::LIGHT_SPOT;
		GLES1::LightInstance *li = (i < r_omni_light_count) ? scene_state.omni_light_sort[index].instance : scene_state.spot_light_sort[index].instance;
		RID base = li->light;

		li->gl_id = index;

		Transform3D light_transform = li->transform;
		Vector3 pos = light_transform.origin;

		light_data.position[0] = pos.x;
		light_data.position[1] = pos.y;
		light_data.position[2] = pos.z;
		light_data.bake_mode = light_storage->light_get_bake_mode(base);

		float radius = MAX(0.001f, light_storage->light_get_param(base, RS::LIGHT_PARAM_RANGE));
		light_data.inv_radius = 1.0f / radius;

		Vector3 direction = light_transform.basis.xform(Vector3(0, 0, 1)).normalized();

		light_data.direction[0] = direction.x;
		light_data.direction[1] = direction.y;
		light_data.direction[2] = direction.z;
		light_data.size = light_storage->light_get_param(base, RS::LIGHT_PARAM_SIZE);

		float sign = light_storage->light_is_negative(base) ? -1 : 1;

		real_t distance = (i < r_omni_light_count) ? scene_state.omni_light_sort[index].depth : scene_state.spot_light_sort[index].depth;
		float fade = 1.0;
		float shadow_opacity_fade = 1.0;

		if (light_storage->light_is_distance_fade_enabled(base)) {
			float fade_begin = light_storage->light_get_distance_fade_begin(base);
			float fade_shadow = light_storage->light_get_distance_fade_shadow(base);
			float fade_length = light_storage->light_get_distance_fade_length(base);

			if (distance > fade_begin) {
				fade = Math::smoothstep(0.0f, 1.0f, 1.0f - float(distance - fade_begin) / fade_length);
			}
			if (distance > fade_shadow) {
				shadow_opacity_fade = Math::smoothstep(0.0f, 1.0f, 1.0f - float(distance - fade_shadow) / fade_length);
			}
		}

		float energy = sign * light_storage->light_get_param(base, RS::LIGHT_PARAM_ENERGY) * fade;

		if (is_using_physical_light_units()) {
			energy *= light_storage->light_get_param(base, RS::LIGHT_PARAM_INTENSITY);
			if (type == RS::LIGHT_OMNI) {
				energy *= 1.0f / (Math_PI * 4.0f);
			} else {
				energy *= 1.0f / Math_PI;
			}
		}

		if (p_render_data->camera_attributes.is_valid()) {
			energy *= RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(p_render_data->camera_attributes);
		}

		Color srgb_col = light_storage->light_get_color(base);
		light_data.color[0] = srgb_col.r * energy;
		light_data.color[1] = srgb_col.g * energy;
		light_data.color[2] = srgb_col.b * energy;

		light_data.attenuation = light_storage->light_get_param(base, RS::LIGHT_PARAM_ATTENUATION);
		const float spot_attenuation = MAX(0.0001f, light_storage->light_get_param(base, RS::LIGHT_PARAM_SPOT_ATTENUATION));
		light_data.inv_spot_attenuation = 1.0f / spot_attenuation;
		float spot_angle = light_storage->light_get_param(base, RS::LIGHT_PARAM_SPOT_ANGLE);
		light_data.cos_spot_angle = Math::cos(Math::deg_to_rad(spot_angle));

		bool needs_shadow = p_using_shadows && light_storage->owns_shadow_atlas(p_render_data->shadow_atlas) && light_storage->shadow_atlas_owns_light_instance(p_render_data->shadow_atlas, li->self) && light_storage->light_has_shadow(base);
		bool in_shadow_range = true;

		if (needs_shadow && light_storage->light_is_distance_fade_enabled(base)) {
			float fade_shadow = light_storage->light_get_distance_fade_shadow(base);
			float fade_length = light_storage->light_get_distance_fade_length(base);
			if (distance > fade_shadow + fade_length) {
				in_shadow_range = false;
			}
		}

		light_data.shadow_opacity = (needs_shadow && in_shadow_range) ? light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_OPACITY) * shadow_opacity_fade : 0.0f;

		if (needs_shadow && in_shadow_range) {
			uint32_t shadow_idx = (type == RS::LIGHT_OMNI) ? i : r_omni_light_count + (i - r_omni_light_count);
			if (shadow_idx < (uint32_t)GLES1_CONFIG->max_renderable_lights * 2) {
				ShadowData &shadow_data = scene_state.positional_shadows[shadow_idx];
				li->shadow_id = shadow_idx;

				float shadow_texel_size = light_storage->light_instance_get_shadow_texel_size(li->self, p_render_data->shadow_atlas);
				shadow_data.shadow_atlas_pixel_size = shadow_texel_size;
				shadow_data.shadow_normal_bias = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_NORMAL_BIAS) * shadow_texel_size * 10.0f;

				shadow_data.light_position[0] = light_data.position[0];
				shadow_data.light_position[1] = light_data.position[1];
				shadow_data.light_position[2] = light_data.position[2];

				if (type == RS::LIGHT_OMNI) {
					Transform3D proj = light_transform.affine_inverse();
					GLES1::MaterialStorage::store_transform(proj, shadow_data.shadow_matrix);
				} else if (type == RS::LIGHT_SPOT) {
					Transform3D modelview = light_transform.affine_inverse();
					Projection bias;
					bias.set_light_bias();

					Projection correction;
					correction.set_depth_correction(false, true, false);
					Projection cm = correction * li->shadow_transform[0].camera;
					Projection shadow_mtx = bias * cm * modelview;
					GLES1::MaterialStorage::store_camera(shadow_mtx, shadow_data.shadow_matrix);
				}
			}
		} else {
			li->shadow_id = -1;
		}
	}

	scene_state.omni_light_count = r_omni_light_count;
	scene_state.spot_light_count = r_spot_light_count;
	scene_state.ubo.directional_light_count = r_directional_light_count;
}

// Render shadows
void RasterizerSceneGLES1::_render_shadows(const RenderDataGLES1 *p_render_data, const Size2i &p_viewport_size) {
	GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();

	LocalVector<int> cube_shadows;
	LocalVector<int> shadows;
	LocalVector<int> directional_shadows;

	float lod_distance_multiplier = p_render_data->cam_projection.get_lod_multiplier();

	for (int i = 0; i < p_render_data->render_shadow_count; i++) {
		RID li = p_render_data->render_shadows[i].light;
		RID base = light_storage->light_instance_get_base_light(li);

		if (light_storage->light_get_type(base) == RS::LIGHT_DIRECTIONAL) {
			directional_shadows.push_back(i);
		} else if (light_storage->light_get_type(base) == RS::LIGHT_OMNI && light_storage->light_omni_get_shadow_mode(base) == RS::LIGHT_OMNI_SHADOW_CUBE) {
			cube_shadows.push_back(i);
		} else {
			shadows.push_back(i);
		}
	}

	if (directional_shadows.size()) {
		light_storage->update_directional_shadow_atlas();
	}

	bool render_shadows = directional_shadows.size() || shadows.size() || cube_shadows.size();

	if (render_shadows) {
		RENDER_TIMESTAMP("Render Shadows");

		for (const int &index : cube_shadows) {
			if (unlikely(_budget_is_enabled() && _budget_exceeded())) {
				break;
			}
			_render_shadow_pass(p_render_data->render_shadows[index].light, p_render_data->shadow_atlas, p_render_data->render_shadows[index].pass, p_render_data->render_shadows[index].instances, lod_distance_multiplier, p_render_data->screen_mesh_lod_threshold, p_render_data->render_info, p_viewport_size, p_render_data->cam_transform);
		}
		for (uint32_t i = 0; i < directional_shadows.size(); i++) {
			if (unlikely(_budget_is_enabled() && _budget_exceeded())) {
				break;
			}
			_render_shadow_pass(p_render_data->render_shadows[directional_shadows[i]].light, p_render_data->shadow_atlas, p_render_data->render_shadows[directional_shadows[i]].pass, p_render_data->render_shadows[directional_shadows[i]].instances, lod_distance_multiplier, p_render_data->screen_mesh_lod_threshold, p_render_data->render_info, p_viewport_size, p_render_data->cam_transform);
		}
		for (uint32_t i = 0; i < shadows.size(); i++) {
			if (unlikely(_budget_is_enabled() && _budget_exceeded())) {
				break;
			}
			_render_shadow_pass(p_render_data->render_shadows[shadows[i]].light, p_render_data->shadow_atlas, p_render_data->render_shadows[shadows[i]].pass, p_render_data->render_shadows[shadows[i]].instances, lod_distance_multiplier, p_render_data->screen_mesh_lod_threshold, p_render_data->render_info, p_viewport_size, p_render_data->cam_transform);
		}
	}
}

void RasterizerSceneGLES1::_render_shadow_pass(RID p_light, RID p_shadow_atlas, int p_pass, const PagedArray<RenderGeometryInstance *> &p_instances, float p_lod_distance_multiplier, float p_screen_mesh_lod_threshold, RenderingMethod::RenderInfo *p_render_info, const Size2i &p_viewport_size, const Transform3D &p_main_cam_transform) {
	GLES1::LightStorage *light_storage = GLES1::LightStorage::get_singleton();

	ERR_FAIL_COND(!light_storage->owns_light_instance(p_light));

	RID base = light_storage->light_instance_get_base_light(p_light);

	float zfar = 0.0f;
	bool use_pancake = false;
	float shadow_bias = 0.0f;
	bool reverse_cull = false;

	Projection light_projection;
	Transform3D light_transform;
	GLuint shadow_fb = 0;
	Rect2i atlas_rect;

	if (light_storage->light_get_type(base) == RS::LIGHT_DIRECTIONAL) {
		uint64_t last_scene_shadow_pass = light_storage->light_instance_get_shadow_pass(p_light);
		if (last_scene_shadow_pass != get_scene_pass()) {
			light_storage->light_instance_set_directional_rect(p_light, light_storage->get_directional_shadow_rect());
			light_storage->directional_shadow_increase_current_light();
			light_storage->light_instance_set_shadow_pass(p_light, get_scene_pass());
		}

		atlas_rect = light_storage->light_instance_get_directional_rect(p_light);

		if (light_storage->light_directional_get_shadow_mode(base) == RS::LIGHT_DIRECTIONAL_SHADOW_PARALLEL_4_SPLITS) {
			atlas_rect.size.width /= 2;
			atlas_rect.size.height /= 2;

			if (p_pass == 1) {
				atlas_rect.position.x += atlas_rect.size.width;
			} else if (p_pass == 2) {
				atlas_rect.position.y += atlas_rect.size.height;
			} else if (p_pass == 3) {
				atlas_rect.position += atlas_rect.size;
			}
		} else if (light_storage->light_directional_get_shadow_mode(base) == RS::LIGHT_DIRECTIONAL_SHADOW_PARALLEL_2_SPLITS) {
			atlas_rect.size.height /= 2;
			if (p_pass == 1) {
				atlas_rect.position.y += atlas_rect.size.height;
			}
		}

		use_pancake = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_PANCAKE_SIZE) > 0.0f;
		light_projection = light_storage->light_instance_get_shadow_camera(p_light, p_pass);
		light_transform = light_storage->light_instance_get_shadow_transform(p_light, p_pass);

		float directional_shadow_size = light_storage->directional_shadow_get_size();
		Rect2 atlas_rect_norm = atlas_rect;
		atlas_rect_norm.position /= directional_shadow_size;
		atlas_rect_norm.size /= directional_shadow_size;
		light_storage->light_instance_set_directional_shadow_atlas_rect(p_light, p_pass, atlas_rect_norm);

		zfar = RSG::light_storage->light_get_param(base, RS::LIGHT_PARAM_RANGE);
		shadow_fb = light_storage->direction_shadow_get_fb();
		reverse_cull = !light_storage->light_get_reverse_cull_face_mode(base);

		float bias_scale = light_storage->light_instance_get_shadow_bias_scale(p_light, p_pass);
		shadow_bias = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_BIAS) / 100.0f * bias_scale;

	} else {
		ERR_FAIL_COND(!light_storage->owns_shadow_atlas(p_shadow_atlas));
		ERR_FAIL_COND(!light_storage->shadow_atlas_owns_light_instance(p_shadow_atlas, p_light));

		uint32_t key = light_storage->shadow_atlas_get_light_instance_key(p_shadow_atlas, p_light);
		uint32_t quadrant = (key >> GLES1::LightStorage::QUADRANT_SHIFT) & 0x3;
		uint32_t shadow = key & GLES1::LightStorage::SHADOW_INDEX_MASK;

		ERR_FAIL_INDEX((int)shadow, light_storage->shadow_atlas_get_quadrant_shadows_length(p_shadow_atlas, quadrant));

		int shadow_size = light_storage->shadow_atlas_get_quadrant_shadow_size(p_shadow_atlas, quadrant);
		shadow_fb = light_storage->shadow_atlas_get_quadrant_shadow_fb(p_shadow_atlas, quadrant, shadow);

		zfar = light_storage->light_get_param(base, RS::LIGHT_PARAM_RANGE);
		reverse_cull = !light_storage->light_get_reverse_cull_face_mode(base);

		if (light_storage->light_get_type(base) == RS::LIGHT_OMNI) {
			if (light_storage->light_omni_get_shadow_mode(base) == RS::LIGHT_OMNI_SHADOW_CUBE && GLES1_CONFIG->support_cubemap) {
				light_projection = light_storage->light_instance_get_shadow_camera(p_light, p_pass);
				light_transform = light_storage->light_instance_get_shadow_transform(p_light, p_pass);
				shadow_size = shadow_size / 2;
			}
			shadow_bias = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_BIAS);
		} else if (light_storage->light_get_type(base) == RS::LIGHT_SPOT) {
			light_projection = light_storage->light_instance_get_shadow_camera(p_light, 0);
			light_transform = light_storage->light_instance_get_shadow_transform(p_light, 0);

			shadow_bias = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_BIAS) / 10.0f;
			shadow_bias *= light_storage->light_get_param(base, RS::LIGHT_PARAM_RANGE);
		}
		atlas_rect.position.x = 0;
		atlas_rect.position.y = 0;
		atlas_rect.size.width = shadow_size;
		atlas_rect.size.height = shadow_size;
	}

	RenderDataGLES1 render_data;
	render_data.cam_projection = light_projection;
	render_data.cam_transform = light_transform;
	render_data.inv_cam_transform = light_transform.affine_inverse();
	render_data.z_far = zfar;
	render_data.z_near = 0.0f;
	render_data.lod_distance_multiplier = p_lod_distance_multiplier;
	render_data.main_cam_transform = p_main_cam_transform;
	render_data.instances = &p_instances;
	render_data.render_info = p_render_info;

	_setup_environment(&render_data, true, p_viewport_size, false, Color(), use_pancake, shadow_bias);

	if (get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_DISABLE_LOD) {
		render_data.screen_mesh_lod_threshold = 0.0f;
	} else {
		render_data.screen_mesh_lod_threshold = p_screen_mesh_lod_threshold;
	}

	_fill_render_list<RENDER_LIST_SECONDARY, PASS_MODE_SHADOW>(&render_data);
	if (!bdata.settings_use_batching) {
		// When batching is enabled, the batcher already sorts these
		// naturally.
		render_list[RENDER_LIST_SECONDARY].sort_by_key();
	}

	GLES1::TextureStorage::get_singleton()->bind_framebuffer(shadow_fb);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_shadow_pass: glBindFramebufferOES");
	glViewport(atlas_rect.position.x, atlas_rect.position.y, atlas_rect.size.width, atlas_rect.size.height);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_shadow_pass: glViewport");

	scene_state.reset_gl_state();
	scene_state.enable_gl_depth_test(true);
	scene_state.enable_gl_depth_draw(true);
	glDepthFunc(GL_GREATER);

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GLES1::Router::clear_color(1.0f, 1.0f, 1.0f, 1.0f);
	GLES1::Router::clear_depth(0.0f);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_shadow_pass: clear_depth");

	scene_state.enable_gl_scissor_test(true);
	glScissor(atlas_rect.position.x, atlas_rect.position.y, atlas_rect.size.width, atlas_rect.size.height);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_shadow_pass: glScissor");

	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_shadow_pass: glClear");

	// Disable color writes to save memory bandwidth since FBO colour is a dummy
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);

	// Add insets on the sides for the shadow comparison functions
	GLint arx = atlas_rect.position.x + 1;
	GLint ary = atlas_rect.position.y + 1;
	GLint arw = atlas_rect.size.width - 2;
	GLint arh = atlas_rect.size.height - 2;
	glScissor(arx, ary, arw, arh);

	Projection correction;
	correction.set_depth_correction(false, true, false);

	GLMatrixScope proj_scope(GL_PROJECTION);
	GLES1::Router::load_matrix(_gl_load_projection(correction * render_data.cam_projection));
	GLMatrixScope mod_scope(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(render_data.inv_cam_transform));

	// Disable lighting and setup pure flat pass for shadow generation
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDisable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE1);
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (GLES1_CONFIG->max_texture_units > 2) {
			glActiveTexture(GL_TEXTURE2);
			glDisable(GL_TEXTURE_2D);
			glBindTexture(GL_TEXTURE_2D, 0);
		}
		glActiveTexture(GL_TEXTURE0);
	}

	float shadow_opacity = light_storage->light_get_param(base, RS::LIGHT_PARAM_SHADOW_OPACITY);
	float shadow_color = 1.0f - shadow_opacity;
	GLES1::Router::color4(shadow_color, shadow_color, shadow_color, 1.0f);

	RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), reverse_cull, 0, false);

	glEnable(GL_POLYGON_OFFSET_FILL);

	// Move the shadow slightly to avoid Z fights
	GLES1::Router::polygon_offset(-1.0f, -shadow_bias * 20000.0f);

	_render_list_template<PASS_MODE_SHADOW>(&render_list_params, &render_data, 0, render_list[RENDER_LIST_SECONDARY].elements.size(), false);

	glDisable(GL_POLYGON_OFFSET_FILL);
	scene_state.enable_gl_scissor_test(false);

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);
	scene_state.enable_gl_depth_test(false);
	glDisable(GL_CULL_FACE);
	scene_state.cull_mode = RS::CULL_MODE_DISABLED;
	GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_shadow_pass: cleanup");
}

void RasterizerSceneGLES1::render_scene(const Ref<RenderSceneBuffers> &p_render_buffers, const CameraData *p_camera_data, const CameraData *p_prev_camera_data, const PagedArray<RenderGeometryInstance *> &p_instances, const PagedArray<RID> &p_lights, const PagedArray<RID> &p_reflection_probes, const PagedArray<RID> &p_voxel_gi_instances, const PagedArray<RID> &p_decals, const PagedArray<RID> &p_lightmaps, const PagedArray<RID> &p_fog_volumes, RID p_environment, RID p_camera_attributes, RID p_compositor, RID p_shadow_atlas, RID p_occluder_debug_tex, RID p_reflection_atlas, RID p_reflection_probe, int p_reflection_probe_pass, float p_screen_mesh_lod_threshold, const RenderShadowData *p_render_shadows, int p_render_shadow_count, const RenderSDFGIData *p_render_sdfgi_regions, int p_render_sdfgi_region_count, const RenderSDFGIUpdateData *p_sdfgi_update_data, RenderingMethod::RenderInfo *r_render_info) {
	// Always reset budgets usage per scene render pass
	if (unlikely(_budget_is_enabled())) {
		scene_state.frame_vertices_submitted = 0;
		scene_state.frame_primitives_submitted = 0;
	}

	// Execute pending sky initializations cleanly before the rendering pipeline hijacks the GL state.
	_update_dirty_skys();

	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	RENDER_TIMESTAMP("Setup 3D Scene");

	bool apply_color_adjustments_in_post = false;
	bool is_reflection_probe = p_reflection_probe.is_valid();

	Ref<RenderSceneBuffersGLES1> rb = p_render_buffers;
	ERR_FAIL_COND(rb.is_null());

	if (rb->get_scaling_3d_mode() != RS::VIEWPORT_SCALING_3D_MODE_OFF) {
		// If we're scaling, we apply tonemapping etc. in post, so disable it during rendering
		apply_color_adjustments_in_post = true;
	}

	GLES1::RenderTarget *rt = nullptr;
	if (!is_reflection_probe) {
		rt = texture_storage->get_render_target(rb->render_target);
		ERR_FAIL_NULL(rt);
	}

	// Assign render data
	// Use the format from rendererRD
	RenderDataGLES1 render_data;
	{
		render_data.render_buffers = rb;
		if (rt) {
			render_data.transparent_bg = rt->is_transparent;
		}
		render_data.cam_transform = p_camera_data->main_transform;
		render_data.inv_cam_transform = render_data.cam_transform.affine_inverse();
		render_data.cam_projection = p_camera_data->main_projection;
		render_data.cam_orthogonal = p_camera_data->is_orthogonal;
		render_data.camera_visible_layers = p_camera_data->visible_layers;
		render_data.main_cam_transform = p_camera_data->main_transform;
		render_data.z_near = p_camera_data->main_projection.get_z_near();
		render_data.z_far = p_camera_data->main_projection.get_z_far();

		render_data.instances = &p_instances;
		render_data.lights = &p_lights;
		render_data.environment = p_environment;
		render_data.camera_attributes = p_camera_attributes;
		render_data.shadow_atlas = p_shadow_atlas;
		render_data.reflection_probe = p_reflection_probe;
		render_data.reflection_probe_pass = p_reflection_probe_pass;
		render_data.render_info = r_render_info;
		render_data.render_shadows = p_render_shadows;
		render_data.render_shadow_count = p_render_shadow_count;
	}

	PagedArray<RID> empty;

	if (get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_UNSHADED) {
		// Strip lights and reflection probes in unshaded debug mode
		// so base and additive passes skip lighting.
		render_data.lights = &empty;
		render_data.reflection_probes = &empty;
	}

	Color clear_color = texture_storage->get_default_clear_color();
	if (
		!is_reflection_probe &&
		rb.is_valid() &&
		rb->render_target.is_valid() &&
		texture_storage->render_target_is_clear_requested(rb->render_target)
	) {
		clear_color = texture_storage->render_target_get_clear_request_color(rb->render_target);
	}
	Size2i screen_size(1, 1);

	if (rb.is_valid()) {
		screen_size.width = rb->internal_size.width;
		screen_size.height = rb->internal_size.height;
	}

	bool reverse_cull = render_data.cam_transform.basis.determinant() < 0;
	bool use_wireframe = get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_WIREFRAME;

	// Tonemapping
	// Even though the driver doesn't support tonemapping, we still
	// track it for consistency and also to be able to warn.
	SceneState::TonemapUBO tonemap_ubo;
	if (render_data.environment.is_valid()) {
		bool use_bcs = environment_get_adjustments_enabled(render_data.environment);
		if (use_bcs) {
			apply_color_adjustments_in_post = true;
		}

		float exposure = environment_get_exposure(render_data.environment);
		float white = environment_get_white(render_data.environment);
		uint32_t tonemapper = int32_t(environment_get_tone_mapper(render_data.environment));
		float brightness = environment_get_adjustments_brightness(render_data.environment);
		float contrast = environment_get_adjustments_contrast(render_data.environment);
		float saturation = environment_get_adjustments_saturation(render_data.environment);

		tonemap_ubo.exposure = exposure;
		tonemap_ubo.white = white;
		tonemap_ubo.tonemapper = tonemapper;

		tonemap_ubo.brightness = brightness;
		tonemap_ubo.contrast = contrast;
		tonemap_ubo.saturation = saturation;

		// Only warn about tonemapping. The others we don't have to
		// mention about I don't think...
		if (tonemapper != 0) {
			WARN_PRINT_ONCE("Environment tonemapping is not supported in the Classic renderer");
		}
	}
	scene_state.tonemap_ubo = tonemap_ubo;

	bool draw_sky = false;
	bool draw_sky_fog_only = false;
	bool keep_color = false;
	float sky_energy_multiplier = 1.0;
	bool flip_y = !is_reflection_probe;

	if (rt && rt->overridden.color.is_valid()) {
		// If we've overridden the render target's color texture, then don't render upside down.
		// We're probably rendering directly to an XR device.
		flip_y = false;
	}

	if (GLES1_CONFIG->is_desktop_gl && GLES1_CONFIG->gl_minor_version < 5 && rt && rt->direct_to_screen) {
		// For OpenGL < 1.5, we must not flip as these expect
		// normal Y-up coordinates.
		flip_y = false;
	}

	if (!flip_y) {
		reverse_cull = !reverse_cull;
	}

	if (get_debug_draw_mode() == RS::VIEWPORT_DEBUG_DRAW_OVERDRAW) {
		clear_color = Color(0, 0, 0, 1);
	} else if (is_environment(render_data.environment)) {
		RS::EnvironmentBG bg_mode = environment_get_background(render_data.environment);
		float bg_energy_multiplier = environment_get_bg_energy_multiplier(render_data.environment);
		bg_energy_multiplier *= environment_get_bg_intensity(render_data.environment);

		if (render_data.camera_attributes.is_valid()) {
			bg_energy_multiplier *= RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(render_data.camera_attributes);
		}

		switch (bg_mode) {
			case RS::ENV_BG_CLEAR_COLOR: {
				clear_color.r *= bg_energy_multiplier;
				clear_color.g *= bg_energy_multiplier;
				clear_color.b *= bg_energy_multiplier;
				if (environment_get_fog_enabled(render_data.environment)) {
					draw_sky_fog_only = true;
					GLES1::MaterialStorage::get_singleton()->material_set_param(sky_globals.fog_material, "clear_color", Variant(clear_color));
				}
			} break;
			case RS::ENV_BG_COLOR: {
				clear_color = environment_get_bg_color(render_data.environment);
				clear_color.r *= bg_energy_multiplier;
				clear_color.g *= bg_energy_multiplier;
				clear_color.b *= bg_energy_multiplier;
				if (environment_get_fog_enabled(render_data.environment)) {
					draw_sky_fog_only = true;
					GLES1::MaterialStorage::get_singleton()->material_set_param(sky_globals.fog_material, "clear_color", Variant(clear_color));
				}
			} break;
			case RS::ENV_BG_SKY: {
				draw_sky = true;
			} break;
			case RS::ENV_BG_CANVAS:
			case RS::ENV_BG_KEEP: {
				keep_color = true;
			} break;
			default: {
			}
		}

		if (draw_sky || draw_sky_fog_only || environment_get_reflection_source(render_data.environment) == RS::ENV_REFLECTION_SOURCE_SKY || environment_get_ambient_source(render_data.environment) == RS::ENV_AMBIENT_SOURCE_SKY) {
			RENDER_TIMESTAMP("Setup Sky");
			Projection projection = render_data.cam_projection;
			if (render_data.reflection_probe.is_valid()) {
				Projection correction;
				correction.set_depth_correction(true, true, false);
				projection = correction * render_data.cam_projection;
			}

			sky_energy_multiplier *= bg_energy_multiplier;

			_setup_sky(&render_data, *render_data.lights, projection, render_data.cam_transform, screen_size);

			if (!environment_get_sky(render_data.environment).is_valid()) {
				draw_sky = false;
			}
		}
	} else {
		draw_sky = true;
		GLES1::MaterialStorage::get_singleton()->material_set_param(sky_globals.fog_material, "clear_color", Variant(clear_color));

		Projection sky_proj = render_data.cam_projection;
		_setup_sky(&render_data, *render_data.lights, sky_proj, render_data.cam_transform, screen_size);
	}

	// Shadows can only be rendered if we have access
	// for hardware depth comparisons.
	bool can_render_shadows = (
		GLES1_CONFIG->support_fbo &&
		GLES1_CONFIG->support_shadow &&
		GLES1_CONFIG->support_depth_texture &&
		get_debug_draw_mode() != RS::VIEWPORT_DEBUG_DRAW_UNSHADED
	);
	if (can_render_shadows) {
		_render_shadows(&render_data, screen_size);
	} else if (get_debug_draw_mode() != RS::VIEWPORT_DEBUG_DRAW_UNSHADED) {
		// Sorry...
		WARN_PRINT_ONCE("Shadows cannot be rendered on this device. Visual changes may occur.");
	}

	if (draw_sky || draw_sky_fog_only || (is_environment(render_data.environment) && (environment_get_reflection_source(render_data.environment) == RS::ENV_REFLECTION_SOURCE_SKY || environment_get_ambient_source(render_data.environment) == RS::ENV_AMBIENT_SOURCE_SKY || (environment_get_reflection_source(render_data.environment) == RS::ENV_REFLECTION_SOURCE_BG && environment_get_background(render_data.environment) == RS::ENV_BG_SKY)))) {
		Projection sky_proj = render_data.cam_projection;
		if (render_data.reflection_probe.is_valid()) {
			Projection correction;
			correction.set_depth_correction(true, true, false);
			sky_proj = correction * render_data.cam_projection;
		}

		if (
			is_environment(render_data.environment) &&
			environment_get_sky(render_data.environment).is_valid()
		) {
			_update_sky_radiance(render_data.environment, sky_proj, render_data.cam_transform, sky_energy_multiplier);
		}
	}

	_setup_lights(&render_data, can_render_shadows, render_data.directional_light_count, render_data.omni_light_count, render_data.spot_light_count, render_data.directional_shadow_count);
	_setup_environment(&render_data, is_reflection_probe, screen_size, flip_y, clear_color, false);

	_fill_render_list<RENDER_LIST_OPAQUE, PASS_MODE_COLOR>(&render_data);
	if (!bdata.settings_use_batching) {
		// When batching is enabled, the batcher already sorts these
		// naturally.
		render_list[RENDER_LIST_OPAQUE].sort_by_key();
		render_list[RENDER_LIST_ALPHA].sort_by_reverse_depth_and_priority();
	}

	scene_state.reset_gl_state();

	GLuint fbo = 0;
	if (is_reflection_probe) {
		if (!GLES1_CONFIG->support_fbo || !GLES1_CONFIG->support_cubemap) {
			return;
		}
		fbo = GLES1::LightStorage::get_singleton()->reflection_probe_instance_get_framebuffer(render_data.reflection_probe, render_data.reflection_probe_pass);
		if (fbo == 0) {
			return;
		}
		texture_storage->bind_framebuffer(fbo);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: bind reflection probe fbo");
	} else if (rb.is_valid()) {
		rb->set_apply_color_adjustments_in_post(apply_color_adjustments_in_post);
		fbo = rb->get_render_fbo();
		texture_storage->bind_framebuffer(fbo);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: bind render fbo");
	}
	glViewport(0, 0, screen_size.width, screen_size.height);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: glViewport");

	scene_state.enable_gl_depth_draw(true);

	if (!keep_color) {
		GLES1::Router::clear_color(clear_color.r, clear_color.g, clear_color.b, clear_color.a);
		// Reverse-Z, far clipping plane is 0.0
		GLES1::Router::clear_depth(0.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: glClear");
	} else {
		GLES1::Router::clear_depth(0.0f);
		glClear(GL_DEPTH_BUFFER_BIT);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: glClear");
	}

	if (!is_reflection_probe && rb.is_valid() && rb->render_target.is_valid()) {
		texture_storage->render_target_disable_clear_request(rb->render_target);
	}

	scene_state.enable_gl_depth_test(true);
	scene_state.enable_gl_depth_draw(true);

	// Near (1.0) is greater than far (0.0)
	glDepthFunc(GL_GREATER);

	uint64_t spec_constant_base_flags = 0;

	// Set up global camera state for FFP
	glMatrixMode(GL_PROJECTION);
	GLES1::Router::load_matrix(_gl_load_projection(render_data.cam_projection));
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: _gl_load_projection");

	glMatrixMode(GL_MODELVIEW);
	GLES1::Router::load_matrix(_gl_load_transform(render_data.inv_cam_transform));
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: _gl_load_transform inv_cam_transform");

	// ==================================
	// Opaque pass (base ambient)
	// ==================================
	RENDER_TIMESTAMP("Render Opaque Pass");
	_setup_base_lighting_pass(&render_data);

	scene_state.enable_gl_blend(false);
	RenderListParameters render_list_params(render_list[RENDER_LIST_OPAQUE].elements.ptr(), render_list[RENDER_LIST_OPAQUE].elements.size(), reverse_cull, spec_constant_base_flags, use_wireframe);
	_render_list_template<PASS_MODE_COLOR>(&render_list_params, &render_data, 0, render_list[RENDER_LIST_OPAQUE].elements.size());

	scene_state.enable_gl_depth_draw(false);

	// ==================================
	// Opaque additive light pass
	// ==================================
	RENDER_TIMESTAMP("Render 3D Opaque Additive Light Pass");
	_execute_scene_additive_light_pass<PASS_MODE_COLOR>(&render_list_params, &render_data, render_list[RENDER_LIST_OPAQUE].elements.size(), false);

	// ==================================
	// Sky background pass
	// ==================================
	if (draw_sky) {
		RENDER_TIMESTAMP("Render Sky");
		scene_state.enable_gl_depth_test(true);
		scene_state.enable_gl_blend(false);
		scene_state.set_gl_cull_mode(RS::CULL_MODE_BACK);

		Projection sky_projection = render_data.cam_projection;
		if (is_reflection_probe) {
			// Apply Y-flip projection
			Projection correction;
			correction.columns[1][1] = -1.0;
			sky_projection = correction * render_data.cam_projection;
		}

		_draw_sky(render_data.environment, sky_projection, render_data.cam_transform, sky_energy_multiplier, 1.0, false, flip_y, false);
	}

	// ==================================
	// Transparent pass
	// ==================================
	RENDER_TIMESTAMP("Render 3D Transparent Pass");
	glMatrixMode(GL_PROJECTION);
	GLES1::Router::load_matrix(_gl_load_projection(render_data.cam_projection));
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: restore camera projection for alpha base pass");

	_setup_base_lighting_pass(&render_data);

	scene_state.enable_gl_blend(true);
	if (GLES1_CONFIG->support_blend_subtract) {
		glBlendEquationOES(GL_FUNC_ADD_OES);
	}

	if (GLES1_CONFIG->support_blend_func_separate) {
		if (render_data.transparent_bg) {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glBlendFuncSeparateOES(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		}
	} else {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}

	RenderListParameters render_list_params_alpha(render_list[RENDER_LIST_ALPHA].elements.ptr(), render_list[RENDER_LIST_ALPHA].elements.size(), reverse_cull, spec_constant_base_flags, use_wireframe);
	_render_list_template<PASS_MODE_COLOR_TRANSPARENT>(&render_list_params_alpha, &render_data, 0, render_list[RENDER_LIST_ALPHA].elements.size(), true);

	// ==================================
	// Transparent additive light pass
	// ==================================
	if (likely(get_debug_draw_mode() != RS::VIEWPORT_DEBUG_DRAW_OVERDRAW)) {
		RENDER_TIMESTAMP("Render 3D Transparent Additive Light Pass");
		_execute_scene_additive_light_pass<PASS_MODE_COLOR_TRANSPARENT>(&render_list_params_alpha, &render_data, render_list[RENDER_LIST_ALPHA].elements.size(), true);
	}

	scene_state.is_additive_pass = false;
#ifdef TOOLS_ENABLED
	// Don't render when reflection probe is active
	// so editor overlays are not rendered into reflection
	// probe cubemaps
	if (!is_reflection_probe) {
		_draw_editor_lines(&render_data, flip_y);
		_draw_editor_grid(&render_data, flip_y);
		_draw_editor_gizmos(&render_data, flip_y);
	}
#endif

	// Rescue the 3D scene from the internal buffer if it was used.
	if (!is_reflection_probe) {
		_render_post_processing(&render_data);
	}

	// Clean up GL state
	scene_state.reset_gl_state();
	if (GLES1_CONFIG->support_vbo) {
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::render_scene: reset_gl_state cleanup");

	_batch_util_reset_vbo_pools();
}

void RasterizerSceneGLES1::_render_post_processing(const RenderDataGLES1 *p_render_data) {
	Ref<RenderSceneBuffersGLES1> rb = p_render_data->render_buffers;
	if (rb.is_null() || rb->internal3d.color == 0) {
		return; // We rendered directly to the RenderTarget, no blit required.
	}

	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();

	// Bind the final render target FBO
	GLuint rt_fbo = texture_storage->render_target_get_fbo(rb->render_target);
	texture_storage->bind_framebuffer(rt_fbo);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_post_processing: bind_framebuffer");

	// Set up pure blitting state
	glViewport(0, 0, rb->target_size.width, rb->target_size.height);
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
	glDepthMask(GL_FALSE);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, rb->internal3d.color);
	GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	GLES1::Router::color4(1.0f, 1.0f, 1.0f, 1.0f);

	if (rb->scaling_3d_mode == RS::VIEWPORT_SCALING_3D_MODE_BILINEAR) {
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	} else {
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	}

	GLES1::CopyEffects::get_singleton()->copy_to_rect(Rect2(0, 0, 1, 1));

	glBindTexture(GL_TEXTURE_2D, 0);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_post_processing: copy_to_rect");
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
	glDepthFunc(GL_GREATER); // Restore depth test for following passes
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

	// How big our array needs to be to fill all lights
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
		// 2D projective shadow passes on the first texture only apply to directional and spot lights.
		positional_active_lights.push_back({ RS::LIGHT_OMNI, i });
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

			if (GLES1_CONFIG->max_clip_planes > 1) {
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
		if (shadow_opacity > 0.0f && li->shadow_id >= 0) {
			shadow_idx = li->shadow_id;
		}
	}

	if (shadow_opacity <= 0.0f) {
		return;
	}

	// Capture and fill the shadows and light chunks
	scene_state.active_chunk_light_count = 1;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;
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
		} else {
			GLES1::LightInstance *li = (p_light.type == RS::LIGHT_OMNI) ? scene_state.omni_light_sort[p_light.index].instance : scene_state.spot_light_sort[p_light.index].instance;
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
		bool use_clip_planes = p_light.type == RS::LIGHT_DIRECTIONAL && max_clip_planes > 1;

		GLfloat plane_near[4] = { 0.0f, 0.0f, -1.0f, 0.0f };
		GLfloat plane_far[4] = { 0.0f, 0.0f, 1.0f, 0.0f };

		if (use_clip_planes) {
			const float split_near = split == 0 ? p_render_data->z_near : scene_state.directional_shadows[shadow_idx].shadow_split_offsets[split - 1];
			const float split_far = scene_state.directional_shadows[shadow_idx].shadow_split_offsets[split];

			plane_near[3] = -split_near;
			plane_far[3] = split_far;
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

		_render_list_template<p_pass_mode>(p_params, p_render_data, 0, p_element_count, p_alpha_pass, true);

		if (use_proj_tex) {
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_light_shadows: projective texturing execution");
		}
	}

	// Clean up
	scene_state.has_active_light_bounds = false;
	scene_state.active_chunk_light_count = 0;
	scene_state.active_chunk_directional_mask = 0;
	scene_state.active_chunk_positional_mask = 0;
	glMatrixMode(GL_MODELVIEW);

	_gl_set_light_chunk_state(0);
}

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
	if (unlikely(p_params->force_wireframe)) {
		bdata.pass_mode = p_pass_mode;
		_render_item_state.reset();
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

// HACK:
// Explicit instantiation for the lights rasteriser (used there but not here)
template void RasterizerSceneGLES1::_render_list_template<RasterizerSceneGLES1::PASS_MODE_LIGHT_PROJECTIVE>(RenderListParameters *p_params, const RenderDataGLES1 *p_render_data, uint32_t p_from_element, uint32_t p_to_element, bool p_alpha_pass, bool p_replay);

void RasterizerSceneGLES1::render_material(const Transform3D &p_cam_transform, const Projection &p_cam_projection, bool p_cam_orthogonal, const PagedArray<RenderGeometryInstance *> &p_instances, RID p_framebuffer, const Rect2i &p_region) {
}

void RasterizerSceneGLES1::render_particle_collider_heightfield(RID p_collider, const Transform3D &p_transform, const PagedArray<RenderGeometryInstance *> &p_instances) {

}

void RasterizerSceneGLES1::_render_uv2(const PagedArray<RenderGeometryInstance *> &p_instances, GLuint p_framebuffer, const Rect2i &p_region, const GLuint p_color_textures[4], const RID p_color_tex_rids[4]) {
	RENDER_TIMESTAMP("Setup Rendering UV2");

	RenderDataGLES1 render_data;
	render_data.instances = &p_instances;

	scene_state.ubo.emissive_exposure_normalization = -1.0;

	_setup_environment(&render_data, true, Size2i(1, 1), true, Color(), false);

	_fill_render_list<RENDER_LIST_SECONDARY, PASS_MODE_MATERIAL>(&render_data);
	if (!bdata.settings_use_batching) {
		// When batching is enabled, the batcher already sorts these
		// naturally.
		render_list[RENDER_LIST_SECONDARY].sort_by_key();
	}

	RENDER_TIMESTAMP("Render 3D Material");

	bool use_fbo = GLES1_CONFIG->support_fbo && p_framebuffer != 0;

	// Save state
	const bool can_query = GLES1_CONFIG->support_state_queries;
	GLint prev_fbo = 0;
	GLint prev_viewport[4] = { 0, 0, p_region.size.width, p_region.size.height };
	GLboolean prev_color_mask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	GLint prev_depth_func = GL_LESS;
	GLint prev_active_tex = GL_TEXTURE0;
	GLint prev_tex_2d = 0;

	if (can_query) {
		if (GLES1_CONFIG->support_fbo) {
			glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES, &prev_fbo);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glGetIntegerv GL_FRAMEBUFFER_BINDING_OES");
		}
		glGetIntegerv(GL_VIEWPORT, prev_viewport);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glGetIntegerv GL_VIEWPORT");

		glGetBooleanv(GL_COLOR_WRITEMASK, prev_color_mask);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glGetBooleanv GL_COLOR_WRITEMASK");

		glGetIntegerv(GL_DEPTH_FUNC, &prev_depth_func);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glGetIntegerv GL_DEPTH_FUNC");

		if (GLES1_CONFIG->max_texture_units > 1) {
			glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
			glActiveTexture(GL_TEXTURE0);
		}
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex_2d);
		if (GLES1_CONFIG->max_texture_units > 1) {
			glActiveTexture(prev_active_tex);
		}
	} else {
		// Just get the window size directly from display server.
		// TODO: Evaluate if this is even needed for an editor tool...
		Size2i win_size = DisplayServer::get_singleton()->window_get_size();
		prev_viewport[0] = 0;
		prev_viewport[1] = 0;
		prev_viewport[2] = MAX(1, win_size.width);
		prev_viewport[3] = MAX(1, win_size.height);
	}

	if (use_fbo) {
		GLES1::TextureStorage::get_singleton()->bind_framebuffer(p_framebuffer);
	} else if (GLES1_CONFIG->support_fbo) {
		GLES1::TextureStorage::get_singleton()->bind_framebuffer_system();
	}

	const uint64_t base_spec_constant = (
		SceneShaderGLES1::RENDER_MATERIAL |
		SceneShaderGLES1::DISABLE_FOG |
		SceneShaderGLES1::DISABLE_LIGHT_DIRECTIONAL |
		SceneShaderGLES1::DISABLE_LIGHT_OMNI |
		SceneShaderGLES1::DISABLE_LIGHT_SPOT |
		SceneShaderGLES1::DISABLE_LIGHTMAP
	);

	constexpr int UV_OFFSET_COUNT = 9;
	const Vector2 uv_offsets[UV_OFFSET_COUNT] = {
		Vector2(-1, 1),
		Vector2(1, 1),
		Vector2(1, -1),
		Vector2(-1, -1),
		Vector2(-1, 0),
		Vector2(1, 0),
		Vector2(0, -1),
		Vector2(0, 1),
		Vector2(0, 0),
	};

	if (use_fbo) {
		glViewport(p_region.position.x, p_region.position.y, p_region.size.x, p_region.size.y);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glViewport");

		// Run the single-attachment pass since we
		// cannot "just" use GL_COLOR_ATTACHMENT1..3
		for (int pass = 0; pass < MAXIMUM_COLOR_ATTACHMENT; pass++) {
			glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_2D, p_color_textures[pass], 0);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glFramebufferTexture2DOES");

			scene_state.reset_gl_state();
			scene_state.enable_gl_depth_test(true);
			scene_state.enable_gl_depth_draw(true);
			glDepthFunc(GL_GREATER);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glDepthFunc");

			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			GLES1::Router::clear_color(0.0f, 0.0f, 0.0f, 0.0f);
			GLES1::Router::clear_depth(0.0f);
			glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glClear");

			const uint64_t spec_constant = base_spec_constant | PASS_SPEC_FLAGS[pass];
			RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), false, spec_constant, true, Vector2(0, 0));

			for (int i = 0; i < UV_OFFSET_COUNT; i++) {
				Vector2 ofs = uv_offsets[i];
				ofs.x /= p_region.size.width;
				ofs.y /= p_region.size.height;
				render_list_params.uv_offset = ofs;
				_render_list_template<PASS_MODE_MATERIAL>(&render_list_params, &render_data, 0, render_list[RENDER_LIST_SECONDARY].elements.size(), false, (pass > 0) || (i > 0));
			}

			render_list_params.uv_offset = Vector2(0, 0);
			render_list_params.force_wireframe = false;
			_render_list_template<PASS_MODE_MATERIAL>(&render_list_params, &render_data, 0, render_list[RENDER_LIST_SECONDARY].elements.size(), false, true);
		}
	} else {
		// Fallback
		// Render directly to the active backbuffer in tiles (if target exceeds backbuffer dimensions),
		// transfer into the destination textures via glCopyTexSubImage2D, and synchronise `image_cache_2d`.
		GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
		int max_vp_w = MAX(1, prev_viewport[2]);
		int max_vp_h = MAX(1, prev_viewport[3]);
		int tile_w = MIN(p_region.size.width, max_vp_w);
		int tile_h = MIN(p_region.size.height, max_vp_h);

		for (int pass = 0; pass < MAXIMUM_COLOR_ATTACHMENT; pass++) {
			const uint64_t spec_constant = base_spec_constant | PASS_SPEC_FLAGS[pass];
			RID pass_tex_rid = p_color_tex_rids ? p_color_tex_rids[pass] : RID();
			GLES1::Texture *cpu_tex = pass_tex_rid.is_valid() ? texture_storage->get_texture(pass_tex_rid) : nullptr;

			Vector<uint8_t> pass_data;
			uint8_t *dst_ptr = nullptr;
			if (cpu_tex) {
				int data_size = Image::get_image_data_size(cpu_tex->alloc_width, cpu_tex->alloc_height, Image::FORMAT_RGBA8, false);
				pass_data.resize(data_size);
				pass_data.fill(0);
				dst_ptr = pass_data.ptrw();
			}

			for (int ty = 0; ty < p_region.size.height; ty += tile_h) {
				for (int tx = 0; tx < p_region.size.width; tx += tile_w) {
					int cur_w = MIN(tile_w, p_region.size.width - tx);
					int cur_h = MIN(tile_h, p_region.size.height - ty);

					// Set full virtual viewport offset negatively so
					// the tile [tx, ty] lands at backbuffer [0, 0]
					glViewport(p_region.position.x - tx, p_region.position.y - ty, p_region.size.width, p_region.size.height);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glViewport fallback");

					scene_state.reset_gl_state();
					scene_state.enable_gl_scissor_test(true);
					glScissor(0, 0, cur_w, cur_h);
					scene_state.enable_gl_depth_test(true);
					scene_state.enable_gl_depth_draw(true);
					glDepthFunc(GL_GREATER);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glDepthFunc fallback");

					glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
					GLES1::Router::clear_color(0.0f, 0.0f, 0.0f, 0.0f);
					GLES1::Router::clear_depth(0.0f);
					glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glClear fallback");

					RenderListParameters render_list_params(render_list[RENDER_LIST_SECONDARY].elements.ptr(), render_list[RENDER_LIST_SECONDARY].elements.size(), false, spec_constant, true, Vector2(0, 0));

					for (int i = 0; i < UV_OFFSET_COUNT; i++) {
						Vector2 ofs = uv_offsets[i];
						ofs.x /= p_region.size.width;
						ofs.y /= p_region.size.height;
						render_list_params.uv_offset = ofs;
						bool is_replay = (pass > 0) || (tx > 0) || (ty > 0) || (i > 0);
						_render_list_template<PASS_MODE_MATERIAL>(&render_list_params, &render_data, 0, render_list[RENDER_LIST_SECONDARY].elements.size(), false, is_replay);
					}

					render_list_params.uv_offset = Vector2(0, 0);
					render_list_params.force_wireframe = false;
					_render_list_template<PASS_MODE_MATERIAL>(&render_list_params, &render_data, 0, render_list[RENDER_LIST_SECONDARY].elements.size(), false, true);

					scene_state.enable_gl_scissor_test(false);

					if (pass_tex_rid.is_valid()) {
						cpu_tex = texture_storage->texture_bind_and_validate(pass_tex_rid, GL_TEXTURE0, RS::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RS::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
					} else {
						if (GLES1_CONFIG->max_texture_units > 1) {
							glActiveTexture(GL_TEXTURE0);
						}
						glBindTexture(GL_TEXTURE_2D, p_color_textures[pass]);
					}

					glCopyTexSubImage2D(GL_TEXTURE_2D, 0, tx, ty, 0, 0, cur_w, cur_h);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glCopyTexSubImage2D");

					if (dst_ptr && cpu_tex) {
						glPixelStorei(GL_PACK_ALIGNMENT, 1);
#if !defined(ANDROID_ENABLED) && !defined(IOS_ENABLED)
						glPixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);
#endif
						LocalVector<uint8_t> tile_pixels;
						tile_pixels.resize(cur_w * cur_h * 4);
						glReadPixels(0, 0, cur_w, cur_h, GL_RGBA, GL_UNSIGNED_BYTE, tile_pixels.ptr());
						glPixelStorei(GL_PACK_ALIGNMENT, 4);
						GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: glReadPixels fallback");

						const uint8_t *src_ptr = tile_pixels.ptr();
						int full_w = cpu_tex->alloc_width;
						for (int row = 0; row < cur_h; row++) {
							int dst_y = ty + row;
							memcpy(dst_ptr + (dst_y * full_w + tx) * 4, src_ptr + (row * cur_w) * 4, cur_w * 4);
						}
					}

					glBindTexture(GL_TEXTURE_2D, 0);
				}
			}

			if (cpu_tex && !pass_data.is_empty()) {
				Ref<Image> img = Image::create_from_data(cpu_tex->alloc_width, cpu_tex->alloc_height, false, Image::FORMAT_RGBA8, pass_data);
				if (img.is_valid() && !img->is_empty()) {
					if (cpu_tex->resize_to_po2 && (cpu_tex->width != cpu_tex->alloc_width || cpu_tex->height != cpu_tex->alloc_height)) {
						img->crop(cpu_tex->width, cpu_tex->height);
					}
					if (cpu_tex->format != Image::FORMAT_RGBA8) {
						img->convert(cpu_tex->format);
					}
					cpu_tex->image_cache_2d = img;
				}
			}
		}
	}

	// Restore state
	scene_state.reset_gl_state();
	glDepthFunc(prev_depth_func);
	glColorMask(prev_color_mask[0], prev_color_mask[1], prev_color_mask[2], prev_color_mask[3]);
	glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glBindTexture(GL_TEXTURE_2D, prev_tex_2d);
	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(prev_active_tex);
	}
	if (GLES1_CONFIG->support_fbo) {
		GLES1::TextureStorage::get_singleton()->bind_framebuffer(prev_fbo);
	}
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::_render_uv2: restore GL state");

	bdata.invalidate_vbo_cache();
}

void RasterizerSceneGLES1::set_time(double p_time, double p_step) {
	time = p_time;
	time_step = p_step;
}

void RasterizerSceneGLES1::set_debug_draw_mode(RS::ViewportDebugDraw p_debug_draw) {
	debug_draw = p_debug_draw;
}

Ref<RenderSceneBuffers> RasterizerSceneGLES1::render_buffers_create() {
	Ref<RenderSceneBuffersGLES1> rb;
	rb.instantiate();
	ERR_FAIL_COND_V(rb.is_null(), Ref<RenderSceneBuffers>());
	return rb;
}

void RasterizerSceneGLES1::_render_buffers_debug_draw(Ref<RenderSceneBuffersGLES1> p_render_buffers, RID p_shadow_atlas, GLuint p_fbo) {
}

void RasterizerSceneGLES1::gi_set_use_half_resolution(bool p_enable) {
}

void RasterizerSceneGLES1::screen_space_roughness_limiter_set_active(bool p_enable, float p_amount, float p_curve) {
}

bool RasterizerSceneGLES1::screen_space_roughness_limiter_is_active() const {
	return false;
}

void RasterizerSceneGLES1::sub_surface_scattering_set_quality(RS::SubSurfaceScatteringQuality p_quality) {
}

void RasterizerSceneGLES1::sub_surface_scattering_set_scale(float p_scale, float p_depth_scale) {
}

TypedArray<Image> RasterizerSceneGLES1::bake_render_uv2(RID p_base, const TypedArray<RID> &p_material_overrides, const Size2i &p_image_size) {
	ERR_FAIL_COND_V_MSG(p_image_size.width <= 0, TypedArray<Image>(), "Image width must be greater than 0.");
	ERR_FAIL_COND_V_MSG(p_image_size.height <= 0, TypedArray<Image>(), "Image height must be greater than 0.");

	GLES1::TextureStorage *texture_storage = GLES1::TextureStorage::get_singleton();
	GLES1::Utilities *utilities = GLES1::Utilities::get_singleton();

	bool use_fbo = GLES1_CONFIG->support_fbo;

	// Save states
	const bool can_query = GLES1_CONFIG->support_state_queries;
	GLint prev_fbo = 0;
	GLint prev_rbo = 0;
	if (use_fbo && can_query) {
		glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES, &prev_fbo);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glGetIntegerv GL_FRAMEBUFFER_BINDING_OES");

		glGetIntegerv(GL_RENDERBUFFER_BINDING_OES, &prev_rbo);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glGetIntegerv GL_RENDERBUFFER_BINDING_OES");
	}

	GLint prev_active_tex = GL_TEXTURE0;
	if (GLES1_CONFIG->max_texture_units > 1) {
		if (can_query) {
			glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glGetIntegerv GL_ACTIVE_TEXTURE");
		}
		glActiveTexture(GL_TEXTURE0);
	}

	GLint prev_tex_2d = 0;
	if (can_query) {
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex_2d);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glGetIntegerv GL_TEXTURE_BINDING_2D");
	}

	GLuint albedo_alpha_tex = 0;
	GLuint normal_tex = 0;
	GLuint orm_tex = 0;
	GLuint emission_tex = 0;
	GLuint depth_tex = 0;
	GLuint depth_rbo = 0;

	int alloc_w = p_image_size.width;
	int alloc_h = p_image_size.height;
	bool resize_to_po2 = false;
	if (!use_fbo && (!GLES1_CONFIG->support_npot_repeat_mipmap || (GLES1_CONFIG->is_desktop_gl && GLES1_CONFIG->gl_minor_version < 4))) {
		if (_gl_is_npot(alloc_w, alloc_h)) {
			alloc_w = next_power_of_2(p_image_size.width);
			alloc_h = next_power_of_2(p_image_size.height);
			resize_to_po2 = true;
		}
	}

	// Generate textures
	glGenTextures(1, &albedo_alpha_tex);
	glGenTextures(1, &normal_tex);
	glGenTextures(1, &orm_tex);
	glGenTextures(1, &emission_tex);
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glGenTextures");

	// Some drivers require non-null zeroed buffers when using glCopyTexSubImage2D
	Vector<uint8_t> zero_buffer;
	const uint8_t *init_ptr = nullptr;
	if (!use_fbo) {
		zero_buffer.resize(alloc_w * alloc_h * 4);
		zero_buffer.fill(0);
		init_ptr = zero_buffer.ptr();
	}

	// Bind and setup textures
	glBindTexture(GL_TEXTURE_2D, albedo_alpha_tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, alloc_w, alloc_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, init_ptr);
	_gl_setup_bake_uv2_tex_params();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D albedo_alpha_tex");
	utilities->texture_allocated_data(albedo_alpha_tex, alloc_w * alloc_h * 4, "Lightmap albedo texture");

	glBindTexture(GL_TEXTURE_2D, normal_tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, alloc_w, alloc_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, init_ptr);
	_gl_setup_bake_uv2_tex_params();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D normal_tex");
	utilities->texture_allocated_data(normal_tex, alloc_w * alloc_h * 4, "Lightmap normal texture");

	glBindTexture(GL_TEXTURE_2D, orm_tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, alloc_w, alloc_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, init_ptr);
	_gl_setup_bake_uv2_tex_params();
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D orm_tex");
	utilities->texture_allocated_data(orm_tex, alloc_w * alloc_h * 4, "Lightmap ORM texture");

	bool use_float_emission = use_fbo && GLES1_CONFIG->float_texture_supported;
	glBindTexture(GL_TEXTURE_2D, emission_tex);
	if (use_float_emission) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, alloc_w, alloc_h, 0, GL_RGBA, GL_FLOAT, nullptr);
		_gl_setup_bake_uv2_tex_params();
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D emission_tex float");
		utilities->texture_allocated_data(emission_tex, alloc_w * alloc_h * 16, "Lightmap emission texture");
	} else {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, alloc_w, alloc_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, init_ptr);
		_gl_setup_bake_uv2_tex_params();
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D emission_tex rgba8");
		utilities->texture_allocated_data(emission_tex, alloc_w * alloc_h * 4, "Lightmap emission texture");
	}

	GLuint fbo = 0;
	GLuint color_texs[4] = { albedo_alpha_tex, normal_tex, orm_tex, emission_tex };

#define CLEANUP_RESOURCES()                                   \
	if (GLES1_CONFIG->support_fbo) {                          \
		texture_storage->bind_framebuffer(prev_fbo);          \
		glBindRenderbufferOES(GL_RENDERBUFFER_OES, prev_rbo); \
	}                                                         \
	if (GLES1_CONFIG->max_texture_units > 1) {                \
		glActiveTexture(GL_TEXTURE0);                         \
	}                                                         \
	glBindTexture(GL_TEXTURE_2D, prev_tex_2d);                \
	if (GLES1_CONFIG->max_texture_units > 1) {                \
		glActiveTexture(prev_active_tex);                     \
	}                                                         \
	if (fbo != 0) {                                           \
		glDeleteFramebuffersOES(1, &fbo);                     \
	}                                                         \
	if (albedo_alpha_tex != 0) {                              \
		utilities->texture_free_data(albedo_alpha_tex);       \
	}                                                         \
	if (normal_tex != 0) {                                    \
		utilities->texture_free_data(normal_tex);             \
	}                                                         \
	if (orm_tex != 0) {                                       \
		utilities->texture_free_data(orm_tex);                \
	}                                                         \
	if (emission_tex != 0) {                                  \
		utilities->texture_free_data(emission_tex);           \
	}                                                         \
	if (depth_tex != 0) {                                     \
		utilities->texture_free_data(depth_tex);              \
	}                                                         \
	if (depth_rbo != 0) {                                     \
		utilities->render_buffer_free_data(depth_rbo);        \
	}                                                         \
	GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: cleanup_resources");

	if (use_fbo) {
		glGenFramebuffersOES(1, &fbo);
		GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glGenFramebuffersOES");
		texture_storage->bind_framebuffer(fbo);

		if (GLES1_CONFIG->support_depth_texture) {
			glGenTextures(1, &depth_tex);
			glBindTexture(GL_TEXTURE_2D, depth_tex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, p_image_size.width, p_image_size.height, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
			_gl_setup_bake_uv2_tex_params();
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D depth_tex");
			utilities->texture_allocated_data(depth_tex, p_image_size.width * p_image_size.height * 4, "Lightmap depth texture");

			glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_DEPTH_ATTACHMENT_OES, GL_TEXTURE_2D, depth_tex, 0);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glFramebufferTexture2DOES depth_tex");
		} else {
			glGenRenderbuffersOES(1, &depth_rbo);
			glBindRenderbufferOES(GL_RENDERBUFFER_OES, depth_rbo);
			glRenderbufferStorageOES(GL_RENDERBUFFER_OES, GL_DEPTH_COMPONENT16_OES, p_image_size.width, p_image_size.height);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glRenderbufferStorageOES depth_rbo");
			utilities->render_buffer_allocated_data(depth_rbo, p_image_size.width * p_image_size.height * 2, "Lightmap depth renderbuffer");

			glFramebufferRenderbufferOES(GL_FRAMEBUFFER_OES, GL_DEPTH_ATTACHMENT_OES, GL_RENDERBUFFER_OES, depth_rbo);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glFramebufferRenderbufferOES depth_rbo");
		}

		// Validate completeness across all color attachments (including float emission_tex)
		for (int i = 0; i < MAXIMUM_COLOR_ATTACHMENT; i++) {
			glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_2D, color_texs[i], 0);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glFramebufferTexture2DOES completeness check");
			GLenum status = glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES);
			if (status != GL_FRAMEBUFFER_COMPLETE_OES) {
				if (i == 3 && use_float_emission) {
					// Hardware supports sampling float textures but not rendering to them.
					// Fallback to RGBA8
					use_float_emission = false;
					glBindTexture(GL_TEXTURE_2D, emission_tex);
					glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p_image_size.width, p_image_size.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
					GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glTexImage2D emission_tex fallback");
					utilities->texture_resize_data(emission_tex, p_image_size.width * p_image_size.height * 4);
					glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_2D, emission_tex, 0);
					status = glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES);
				}
				if (status != GL_FRAMEBUFFER_COMPLETE_OES) {
					// Fallback to backbuffer + glCopyTexSubImage2D path.
					texture_storage->bind_framebuffer(prev_fbo);
					glBindRenderbufferOES(GL_RENDERBUFFER_OES, prev_rbo);
					glDeleteFramebuffersOES(1, &fbo);
					fbo = 0;
					if (depth_tex != 0) {
						utilities->texture_free_data(depth_tex);
						depth_tex = 0;
					}
					if (depth_rbo != 0) {
						utilities->render_buffer_free_data(depth_rbo);
						depth_rbo = 0;
					}

					zero_buffer.resize(alloc_w * alloc_h * 4);
					zero_buffer.fill(0);
					init_ptr = zero_buffer.ptr();

					if (resize_to_po2 || use_float_emission) {
						use_float_emission = false;
						for (int j = 0; j < MAXIMUM_COLOR_ATTACHMENT; j++) {
							glBindTexture(GL_TEXTURE_2D, color_texs[j]);
							glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, alloc_w, alloc_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, init_ptr);
							utilities->texture_resize_data(color_texs[j], alloc_w * alloc_h * 4);
						}
					}
					use_fbo = false;
					break;
				}
			}
		}
	}

	RenderGeometryInstance *gi_inst = geometry_instance_create(p_base);
	if (unlikely(!gi_inst)) {
		CLEANUP_RESOURCES();
		ERR_FAIL_V(TypedArray<Image>());
	}

	uint32_t sc = RSG::mesh_storage->mesh_get_surface_count(p_base);
	Vector<RID> materials;
	materials.resize(sc);

	for (uint32_t i = 0; i < sc; i++) {
		if (i < (uint32_t)p_material_overrides.size()) {
			materials.write[i] = p_material_overrides[i];
		}
	}

	gi_inst->set_surface_materials(materials);

	if (cull_argument.size() == 0) {
		cull_argument.push_back(nullptr);
	}
	cull_argument[0] = gi_inst;

	RID temp_tex_rids[4] = {};
	if (!use_fbo) {
		// Pre-register the entries with image_cache_2d for the fallback
		Ref<Image> blank_img = Image::create_from_data(alloc_w, alloc_h, false, Image::FORMAT_RGBA8, zero_buffer);
		for (int i = 0; i < MAXIMUM_COLOR_ATTACHMENT; i++) {
			temp_tex_rids[i] = texture_storage->texture_allocate();
			GLES1::Texture *existing = texture_storage->get_texture(temp_tex_rids[i]);
			if (existing && existing->tex_id != 0) {
				glDeleteTextures(1, &existing->tex_id);
				existing->tex_id = 0;
			}

			GLES1::Texture texture;
			texture.width = p_image_size.width;
			texture.height = p_image_size.height;
			texture.alloc_width = alloc_w;
			texture.alloc_height = alloc_h;
			texture.resize_to_po2 = resize_to_po2;
			texture.format = Image::FORMAT_RGBA8;
			texture.real_format = Image::FORMAT_RGBA8;
			texture.gl_format_cache = GL_RGBA;
			texture.gl_internal_format_cache = GL_RGBA;
			texture.gl_type_cache = GL_UNSIGNED_BYTE;
			texture.type = GLES1::Texture::TYPE_2D;
			texture.target = GL_TEXTURE_2D;
			texture.active = true;
			texture.is_render_target = false;
			texture.context_generation = GLES1_CONFIG->context_generation;
			texture.total_data_size = alloc_w * alloc_h * 4;
			texture.tex_id = color_texs[i];
			texture.image_cache_2d = blank_img.is_valid() ? blank_img->duplicate() : Ref<Resource>();

			texture_storage->texture_2d_initialize_from_texture(temp_tex_rids[i], texture);
		}
	}

	_render_uv2(cull_argument, fbo, Rect2i(0, 0, p_image_size.width, p_image_size.height), color_texs, use_fbo ? nullptr : temp_tex_rids);

	geometry_instance_free(gi_inst);

	TypedArray<Image> ret;

	if (use_fbo) {
		RID tex_rid = texture_storage->texture_allocate();
		GLES1::Texture *existing_tex = texture_storage->get_texture(tex_rid);
		if (existing_tex && existing_tex->tex_id != 0) {
			glDeleteTextures(1, &existing_tex->tex_id);
			existing_tex->tex_id = 0;
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::bake_render_uv2: glDeleteTextures dummy shell");
		}

		GLES1::Texture texture;
		texture.width = p_image_size.width;
		texture.height = p_image_size.height;
		texture.alloc_width = p_image_size.width;
		texture.alloc_height = p_image_size.height;
		texture.format = Image::FORMAT_RGBA8;
		texture.real_format = Image::FORMAT_RGBA8;
		texture.gl_format_cache = GL_RGBA;
		texture.gl_type_cache = GL_UNSIGNED_BYTE;
		texture.type = GLES1::Texture::TYPE_2D;
		texture.target = GL_TEXTURE_2D;
		texture.active = true;
		texture.is_render_target = true;

		texture_storage->texture_2d_initialize_from_texture(tex_rid, texture);
		GLES1::Texture *tex = texture_storage->get_texture(tex_rid);

		{
			tex->tex_id = albedo_alpha_tex;
			Ref<Image> img = texture_storage->texture_2d_get(tex_rid);
			utilities->texture_free_data(albedo_alpha_tex);
			albedo_alpha_tex = 0;
			ret.push_back(img);
		}

		{
			tex->tex_id = normal_tex;
			Ref<Image> img = texture_storage->texture_2d_get(tex_rid);
			utilities->texture_free_data(normal_tex);
			normal_tex = 0;
			ret.push_back(img);
		}

		{
			tex->tex_id = orm_tex;
			Ref<Image> img = texture_storage->texture_2d_get(tex_rid);
			utilities->texture_free_data(orm_tex);
			orm_tex = 0;
			ret.push_back(img);
		}

		{
			tex->tex_id = emission_tex;
			if (use_float_emission) {
				tex->format = Image::FORMAT_RGBAH;
				tex->real_format = Image::FORMAT_RGBAH;
				tex->gl_type_cache = GL_FLOAT;
			}
			Ref<Image> img = texture_storage->texture_2d_get(tex_rid);
			utilities->texture_free_data(emission_tex);
			emission_tex = 0;
			ret.push_back(img);
		}

		tex->is_render_target = false;
		tex->tex_id = 0;
		texture_storage->texture_free(tex_rid);
	} else {
		GLuint *tex_ptrs[4] = { &albedo_alpha_tex, &normal_tex, &orm_tex, &emission_tex };
		for (int i = 0; i < MAXIMUM_COLOR_ATTACHMENT; i++) {
			GLES1::Texture *tex = texture_storage->get_texture(temp_tex_rids[i]);
			Ref<Image> img = texture_storage->texture_2d_get(temp_tex_rids[i]);
			if (img.is_null() && tex && tex->image_cache_2d.is_valid()) {
				img = tex->image_cache_2d;
			}
			// If the texture was resurrected thanks to a context loss,
			// free the resurrected ID via `texture_free` and clean up any orphaned original handle.
			if (tex && tex->tex_id != *tex_ptrs[i] && *tex_ptrs[i] != 0) {
				utilities->texture_free_data(*tex_ptrs[i]);
			}
			*tex_ptrs[i] = 0;
			texture_storage->texture_free(temp_tex_rids[i]);
			ret.push_back(img);
		}
	}

	CLEANUP_RESOURCES();

#undef CLEANUP_RESOURCES

	return ret;
}

bool RasterizerSceneGLES1::free(RID p_rid) {
	if (is_environment(p_rid)) {
		environment_free(p_rid);
	} else if (sky_owner.owns(p_rid)) {
		Sky *sky = sky_owner.get_or_null(p_rid);
		ERR_FAIL_NULL_V(sky, false);
		_free_sky_data(sky);
		sky_owner.free(p_rid);
	} else if (GLES1::LightStorage::get_singleton()->owns_light_instance(p_rid)) {
		GLES1::LightStorage::get_singleton()->light_instance_free(p_rid);
	} else if (RSG::camera_attributes->owns_camera_attributes(p_rid)) {
		//not much to delete, just free it
		RSG::camera_attributes->camera_attributes_free(p_rid);
	} else if (is_compositor(p_rid)) {
		compositor_free(p_rid);
	} else if (is_compositor_effect(p_rid)) {
		compositor_effect_free(p_rid);
	} else {
		return false;
	}
	return true;
}

void RasterizerSceneGLES1::update() {
	_update_dirty_skys();
}

void RasterizerSceneGLES1::sdfgi_set_debug_probe_select(const Vector3 &p_position, const Vector3 &p_dir) {
}

void RasterizerSceneGLES1::decals_set_filter(RS::DecalFilter p_filter) {
}

void RasterizerSceneGLES1::light_projectors_set_filter(RS::LightProjectorFilter p_filter) {
}

void RasterizerSceneGLES1::lightmaps_set_bicubic_filter(bool p_enable) {
	lightmap_bicubic_upscale = p_enable;
}

RasterizerSceneGLES1::RasterizerSceneGLES1() {
	singleton = this;

	initialize();

	batch_constructor();
}

RasterizerSceneGLES1::~RasterizerSceneGLES1() {
	singleton = nullptr;

	// 3D batcher VBO pools
	if (GLES1_CONFIG->support_vbo) {
		GLES1::Utilities *utils = GLES1::Utilities::get_singleton();
		const uint64_t slab_bytes = static_cast<uint64_t>(bdata.hardware_limits.max_vbo_bytes) + static_cast<uint64_t>(bdata.indices.max_size() * sizeof(uint16_t));

		// Rings
		for (uint32_t i = 0; i < BatchType::BatchData3D::TRANSIENT_RING_SIZE; i++) {
			const bool had_buffers = (
				bdata.transient_vbo_ring[i].gl_vertex_buffer != 0 ||
				bdata.transient_vbo_ring[i].gl_index_buffer != 0
			);
			if (bdata.transient_vbo_ring[i].gl_vertex_buffer != 0) {
				glDeleteBuffers(1, &bdata.transient_vbo_ring[i].gl_vertex_buffer);
			}
			if (bdata.transient_vbo_ring[i].gl_index_buffer != 0) {
				glDeleteBuffers(1, &bdata.transient_vbo_ring[i].gl_index_buffer);
			}
			if (had_buffers) {
				utils->vram_gov_record_free(VRAM_DOMAIN_SCENE_TRANSIENT, slab_bytes);
			}
		}

		// Persistent VBO pools
		for (uint32_t i = 0; i < bdata.vbo_pool.size(); i++) {
			const bool had_buffers = (
				bdata.vbo_pool[i].gl_vertex_buffer != 0 ||
				bdata.vbo_pool[i].gl_index_buffer != 0
			);
			if (bdata.vbo_pool[i].gl_vertex_buffer != 0) {
				glDeleteBuffers(1, &bdata.vbo_pool[i].gl_vertex_buffer);
			}
			if (bdata.vbo_pool[i].gl_index_buffer != 0) {
				glDeleteBuffers(1, &bdata.vbo_pool[i].gl_index_buffer);
			}
			if (had_buffers) {
				utils->vram_gov_record_free(VRAM_DOMAIN_SCENE_PERSISTENT, slab_bytes);
			}
		}
		bdata.vbo_pool.clear();
	}

	// Scene Shader
	GLES1::MaterialStorage::get_singleton()->shaders.scene_shader.version_free(scene_globals.shader_default_version);
	RSG::material_storage->material_free(scene_globals.default_material);
	RSG::material_storage->shader_free(scene_globals.default_shader);

	// Light Shader
	memdelete_arr(scene_state.directional_lights);
	memdelete_arr(scene_state.omni_lights);
	memdelete_arr(scene_state.spot_lights);
	memdelete_arr(scene_state.omni_light_sort);
	memdelete_arr(scene_state.spot_light_sort);
	memdelete_arr(scene_state.positional_shadows);
	memdelete_arr(scene_state.directional_shadows);

	// Overdraw Shader
	RSG::material_storage->material_free(scene_globals.overdraw_material);
	RSG::material_storage->shader_free(scene_globals.overdraw_shader);

	// Sky Shader
	GLES1::MaterialStorage::get_singleton()->shaders.sky_shader.version_free(sky_globals.shader_default_version);
	RSG::material_storage->material_free(sky_globals.default_material);
	RSG::material_storage->shader_free(sky_globals.default_shader);
	RSG::material_storage->material_free(sky_globals.fog_material);
	RSG::material_storage->shader_free(sky_globals.fog_shader);
	memdelete_arr(sky_globals.directional_lights);
	memdelete_arr(sky_globals.last_frame_directional_lights);

	// Buffers
	GLES1::Utilities *utils = GLES1::Utilities::get_singleton();

	// Sky buffers
	if (sky_globals.screen_triangle != 0) {
		if (utils->has_buffer_data(sky_globals.screen_triangle)) {
			utils->buffer_free_data(sky_globals.screen_triangle);
		} else {
			glDeleteBuffers(1, &sky_globals.screen_triangle);
		}
		sky_globals.screen_triangle = 0;
	}
	if (sky_globals.fallback_sky_uvw_vbo != 0) {
		if (utils->has_buffer_data(sky_globals.fallback_sky_uvw_vbo)) {
			utils->buffer_free_data(sky_globals.fallback_sky_uvw_vbo);
		} else {
			glDeleteBuffers(1, &sky_globals.fallback_sky_uvw_vbo);
		}
		sky_globals.fallback_sky_uvw_vbo = 0;
	}

	if (sky_globals.radiance_verts) {
		memdelete_arr(sky_globals.radiance_verts);
	}
	if (sky_globals.radiance_uvw) {
		memdelete_arr(sky_globals.radiance_uvw);
	}
	if (sky_globals.radiance_colors) {
		memdelete_arr(sky_globals.radiance_colors);
	}
	if (sky_globals.radiance_verts_vbo != 0) {
		if (utils->has_buffer_data(sky_globals.radiance_verts_vbo)) {
			utils->buffer_free_data(sky_globals.radiance_verts_vbo);
		} else {
			glDeleteBuffers(1, &sky_globals.radiance_verts_vbo);
		}
		sky_globals.radiance_verts_vbo = 0;
	}
	if (sky_globals.radiance_uvw_vbo != 0) {
		if (utils->has_buffer_data(sky_globals.radiance_uvw_vbo)) {
			utils->buffer_free_data(sky_globals.radiance_uvw_vbo);
		} else {
			glDeleteBuffers(1, &sky_globals.radiance_uvw_vbo);
		}
		sky_globals.radiance_uvw_vbo = 0;
	}
	if (sky_globals.radiance_colors_vbo != 0) {
		if (utils->has_buffer_data(sky_globals.radiance_colors_vbo)) {
			utils->buffer_free_data(sky_globals.radiance_colors_vbo);
		} else {
			glDeleteBuffers(1, &sky_globals.radiance_colors_vbo);
		}
		sky_globals.radiance_colors_vbo = 0;
	}

	// PanoramaSkyMaterial equirectangular dome buffers.
	if (sky_globals.panorama_verts) {
		memdelete_arr(sky_globals.panorama_verts);
		sky_globals.panorama_verts = nullptr;
	}
	if (sky_globals.panorama_uvs) {
		memdelete_arr(sky_globals.panorama_uvs);
		sky_globals.panorama_uvs = nullptr;
	}
	if (sky_globals.panorama_verts_x) {
		memdelete_arr(sky_globals.panorama_verts_x);
		sky_globals.panorama_verts_x = nullptr;
	}
	if (sky_globals.panorama_uvs_x) {
		memdelete_arr(sky_globals.panorama_uvs_x);
		sky_globals.panorama_uvs_x = nullptr;
	}
	if (sky_globals.panorama_indices) {
		memdelete_arr(sky_globals.panorama_indices);
		sky_globals.panorama_indices = nullptr;
	}
	if (sky_globals.panorama_verts_vbo != 0) {
		if (utils->has_buffer_data(sky_globals.panorama_verts_vbo)) {
			utils->buffer_free_data(sky_globals.panorama_verts_vbo);
		} else {
			glDeleteBuffers(1, &sky_globals.panorama_verts_vbo);
		}
		sky_globals.panorama_verts_vbo = 0;
	}
	if (sky_globals.panorama_uvs_vbo != 0) {
		if (utils->has_buffer_data(sky_globals.panorama_uvs_vbo)) {
			utils->buffer_free_data(sky_globals.panorama_uvs_vbo);
		} else {
			glDeleteBuffers(1, &sky_globals.panorama_uvs_vbo);
		}
		sky_globals.panorama_uvs_vbo = 0;
	}
	if (sky_globals.panorama_indices_ibo != 0) {
		if (utils->has_buffer_data(sky_globals.panorama_indices_ibo)) {
			utils->buffer_free_data(sky_globals.panorama_indices_ibo);
		} else {
			glDeleteBuffers(1, &sky_globals.panorama_indices_ibo);
		}
		sky_globals.panorama_indices_ibo = 0;
	}

#ifdef TOOLS_ENABLED
	// Gizmos
	if (rotate_gizmo_border_vbo != 0) {
		glDeleteBuffers(1, &rotate_gizmo_border_vbo);
	}
	if (rotate_gizmo_border_verts) {
		memdelete_arr(rotate_gizmo_border_verts);
	}
	if (rotate_gizmo_ring_verts) {
		memdelete_arr(rotate_gizmo_ring_verts);
	}
#endif

	// Textures
	if (scene_state.z_bound_texture != 0) {
		if (utils->has_texture_data(scene_state.z_bound_texture)) {
			utils->texture_free_data(scene_state.z_bound_texture);
		} else {
			glDeleteTextures(1, &scene_state.z_bound_texture);
		}
		scene_state.z_bound_texture = 0;
	}
	_free_projective_light_luts();
}

#endif // GLES1_ENABLED
