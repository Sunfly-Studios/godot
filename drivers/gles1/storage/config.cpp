/**************************************************************************/
/*  config.cpp                                                            */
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

#ifdef GLES1_ENABLED

#include "config.h"

#include "drivers/gles1/polyfill_gles1.h" // For routing everything through it
#include "drivers/gles1/rasterizer_gles1.h"
#include "drivers/gles_common/error_macros.h"
#include "drivers/gles_common/common_defines.h"

using namespace GLES1;

#define _GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF

Config *Config::singleton = nullptr;

bool Config::_probe_cubemap() {
	_flush_gl_errors();

	GLuint tex = 0;
	glGenTextures(1, &tex);
	if (glGetError() != GL_NO_ERROR || tex == 0) {
		_flush_gl_errors();
		return false;
	}

	const uint8_t px[4 * 4 * 4] = {};
	glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
	glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
	const bool ok = (glGetError() == GL_NO_ERROR);

	glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	glDeleteTextures(1, &tex);
	_flush_gl_errors();
	return ok;
}

bool Config::_probe_depth_texture() {
	_flush_gl_errors();

	GLuint tex = 0;
	glGenTextures(1, &tex);
	if (glGetError() != GL_NO_ERROR || tex == 0) {
		_flush_gl_errors();
		return false;
	}

	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, nullptr);
	const bool ok = (glGetError() == GL_NO_ERROR);

	glBindTexture(GL_TEXTURE_2D, 0);
	glDeleteTextures(1, &tex);
	_flush_gl_errors();
	return ok;
}

bool Config::_probe_npot() {
	_flush_gl_errors();

	GLuint tex = 0;
	glGenTextures(1, &tex);
	if (glGetError() != GL_NO_ERROR || tex == 0) {
		_flush_gl_errors();
		return false;
	}

	const uint8_t px[3 * 5 * 4] = {};
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 3, 5, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
	const bool ok = (glGetError() == GL_NO_ERROR);

	glBindTexture(GL_TEXTURE_2D, 0);
	glDeleteTextures(1, &tex);
	_flush_gl_errors();
	return ok;
}

bool Config::_probe_matrix_palette(int &r_max_vertex_units, int &r_max_palette_matrices) {
	_flush_gl_errors();

	GLint v_units = 0;
	GLint p_mats = 0;
	glGetIntegerv(GL_MAX_VERTEX_UNITS_OES, &v_units);
	if (glGetError() != GL_NO_ERROR || v_units < 1) {
		_flush_gl_errors();
		return false;
	}

	glGetIntegerv(GL_MAX_PALETTE_MATRICES_OES, &p_mats);
	if (glGetError() != GL_NO_ERROR || p_mats < 2) {
		_flush_gl_errors();
		return false;
	}

	glEnable(GL_MATRIX_PALETTE_OES);
	const bool ok = (glGetError() == GL_NO_ERROR);
	glDisable(GL_MATRIX_PALETTE_OES);
	_flush_gl_errors();

	if (ok) {
		// Guaranteed minimum is 3, some increase up to 4. I set max up to 6 just in case
		r_max_vertex_units = CLAMP(v_units, 3, 6);

		// Guaranteed minimum is 9, extended implementations up to 32.
		r_max_palette_matrices = CLAMP(p_mats, 9, 32);
	}
	return ok;
}

bool Config::_probe_texture_parameterf(GLenum p_target, GLenum p_pname, GLfloat p_param) {
	_flush_gl_errors();

	GLuint dummy_tex = 0;
	glGenTextures(1, &dummy_tex);
	glBindTexture(p_target, dummy_tex);

	if (is_common_lite) {
		if (!Polyfill::texParameterx) {
			glBindTexture(p_target, 0);
			glDeleteTextures(1, &dummy_tex);
			_flush_gl_errors();
			return false;
		}
		const GLfloat clamped = CLAMP(p_param, -32768.0f, 32767.99998f);
		Polyfill::texParameterx(p_target, p_pname, static_cast<GLfixed_t>(clamped * 65536.0f));
	} else {
		glTexParameterf(p_target, p_pname, p_param);
	}
	bool supported = (glGetError() == GL_NO_ERROR);

	glBindTexture(p_target, 0);
	glDeleteTextures(1, &dummy_tex);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_texture_parameteri(GLenum p_target, GLenum p_pname, GLint p_param) {
	_flush_gl_errors();

	GLuint dummy_tex = 0;
	glGenTextures(1, &dummy_tex);
	glBindTexture(p_target, dummy_tex);

	if (is_common_lite) {
		if (!Polyfill::texParameterx) {
			glBindTexture(p_target, 0);
			glDeleteTextures(1, &dummy_tex);
			_flush_gl_errors();
			return false;
		}
		// Enumerant values are passed directly as GLfixed without 16.16 shifting.
		Polyfill::texParameterx(p_target, p_pname, static_cast<GLfixed_t>(p_param));
	} else if (!support_tex_param_int) {
		glTexParameterf(p_target, p_pname, static_cast<GLfloat>(p_param));
	} else {
		glTexParameteri(p_target, p_pname, p_param);
	}
	bool supported = (glGetError() == GL_NO_ERROR);

	glBindTexture(p_target, 0);
	glDeleteTextures(1, &dummy_tex);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_texture_envi(GLenum p_target, GLenum p_pname, GLint p_param) {
	_flush_gl_errors();

	if (is_common_lite) {
		if (!Polyfill::texEnvx) {
			return false;
		}
		Polyfill::texEnvx(p_target, p_pname, static_cast<GLfixed_t>(p_param));
	} else if (!support_tex_param_int) {
		glTexEnvf(p_target, p_pname, static_cast<GLfloat>(p_param));
	} else {
		glTexEnvi(p_target, p_pname, p_param);
	}
	bool supported = (glGetError() == GL_NO_ERROR);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_alpha_func() {
	_flush_gl_errors();

	if (is_common_lite) {
		if (!Polyfill::alphaFuncx) {
			return false;
		}
		Polyfill::alphaFuncx(GL_ALWAYS, 0);
	} else {
		glAlphaFunc(GL_ALWAYS, 0.0f);
	}
	bool supported = (glGetError() == GL_NO_ERROR);

	_flush_gl_errors();
	return supported;
}

void Config::_flush_gl_errors() {
	while (glGetError() != GL_NO_ERROR) {
		// Flush the error state
	}
}

Config::Config() {
	singleton = this;

	_flush_gl_errors();

	// Emulating GLES1 over desktop GL
	is_desktop_gl = RasterizerGLES1::is_gles_over_gl();

	const GLubyte *extension_string = glGetString(GL_EXTENSIONS);
	GL_CHECK_ERROR("GLES1::Config::setup: glGetString(GL_EXTENSIONS)");
	if (extension_string) {
		PackedStringArray ext_array = String((const char *)extension_string).split(" ", false);
		for (int i = 0; i < ext_array.size(); i++) {
			extensions.insert(ext_array[i]);
		}
	}

	const GLubyte *renderer_str = glGetString(GL_RENDERER);
	const GLubyte *version_str = glGetString(GL_VERSION);
	GLenum err_render = glGetError();

	String rendering_device_name = "Unknown";
	String version_string = "Unknown";

	if (err_render == GL_NO_ERROR) {
		if (renderer_str != nullptr) {
			rendering_device_name = String::utf8((const char *)renderer_str);
		}
		if (version_str != nullptr) {
			version_string = String::utf8((const char *)version_str);
		}
	}

	// If running over desktop OpenGL, we require at least
	// OpenGL 1.5 for VBOs, FBOs and proper engine functionality,
	// and OpenGL 1.2 for runtime (games) support (at the expense of no SubViewport nodes or similar VBO/FBO functionality)
	// Legacy contexts may advertise these extensions but lack proper functional support.
	int parsed_major = 1;
	int parsed_minor = 0;
	{
		int version_start = -1;
		for (int i = 0; i < version_string.length(); i++) {
			if (version_string[i] >= '0' && version_string[i] <= '9') {
				version_start = i;
				break;
			}
		}

		if (version_start >= 0) {
			String gl_ver = version_string.substr(version_start).get_slice(" ", 0);
			PackedStringArray gl_ver_parts = gl_ver.split(".");
			if (gl_ver_parts.size() >= 2) {
				parsed_major = gl_ver_parts[0].to_int();
				parsed_minor = gl_ver_parts[1].to_int();
			}
		}
	}

	if (is_desktop_gl) {
		if (parsed_major >= 2) {
			// If the driver returns a higher number (e.g., 2.1, 3.0),
			// it's a Compatibility Context. Treat it as fully supporting 1.5 capabilities.
			gl_minor_version = 5;
		} else {
			gl_minor_version = (parsed_major >= 1) ? static_cast<uint32_t>(MAX(parsed_minor, 0)) : 0;
		}
		is_gles_1_0 = false;
		is_common_lite = false;
		support_state_queries = true;
		support_tex_param_int = true;
	} else {
		// Mobile. Handle ES 1.0 and ES 1.1
		gl_minor_version = (parsed_major >= 1) ? static_cast<uint32_t>(CLAMP(parsed_minor, 0, 1)) : 0;
		is_gles_1_0 = (gl_minor_version == 0);
		is_common_lite = (
			version_string.begins_with("OpenGL ES-CL ") ||

			// The usual sign that this is a CL context
			(Polyfill::depthRangef == nullptr && Polyfill::depthRangex != nullptr)
		);
		support_state_queries = !is_gles_1_0;
		support_tex_param_int = !is_gles_1_0;
	}

	// Fixed-Function / Context Limitations
	GLint result = 0;
	GLint result_2[2] = { 0, 0 };

	_flush_gl_errors();
	glGetIntegerv(GL_MAX_TEXTURE_UNITS, &result);
	if (glGetError() == GL_NO_ERROR && result >= 1) {
		max_texture_units = result;
	} else {
		max_texture_units = is_desktop_gl ? 1 : 2; // Minimum 2 texture units required by spec
	}
	max_texture_image_units = max_texture_units;

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &result);
	max_texture_size = (glGetError() == GL_NO_ERROR && result > 0) ? MAX(result, 1024) : 1024;

	_flush_gl_errors();
	glGetIntegerv(GL_MAX_VIEWPORT_DIMS, result_2);
	if (glGetError() == GL_NO_ERROR) {
		max_viewport_size[0] = MAX(result_2[0], 1024);
		max_viewport_size[1] = MAX(result_2[1], 1024);
	} else {
		max_viewport_size[0] = 1024;
		max_viewport_size[1] = 1024;
	}

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_LIGHTS, &result);
	max_lights = (glGetError() == GL_NO_ERROR && result >= 1) ? result : 1; // Minimum 1 light guaranteed by spec.

	if (!is_gles_1_0) {
		_flush_gl_errors();
		result = 0;
		glGetIntegerv(GL_MAX_CLIP_PLANES, &result);
		max_clip_planes = (glGetError() == GL_NO_ERROR && result >= 1) ? result : 0;
		support_clip_planes = (max_clip_planes > 0);
	} else {
		max_clip_planes = 0;
		support_clip_planes = false;
	}

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_MODELVIEW_STACK_DEPTH, &result);
	max_modelview_stack_depth = (glGetError() == GL_NO_ERROR && result > 0) ? MAX(result, 16) : 16;

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_PROJECTION_STACK_DEPTH, &result);
	max_projection_stack_depth = (glGetError() == GL_NO_ERROR && result > 0) ? MAX(result, 2) : 2;

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_TEXTURE_STACK_DEPTH, &result);
	max_texture_stack_depth = (glGetError() == GL_NO_ERROR && result > 0) ? MAX(result, 2) : 2;

	_flush_gl_errors();

	// GLES1 doesn't support UBOs
	max_uniform_buffer_size = 0;

	// Core & extension probes
	if (is_desktop_gl) {
		support_vbo = (gl_minor_version >= 5 || extensions.has("GL_ARB_vertex_buffer_object"));
		support_fbo = (extensions.has("GL_ARB_framebuffer_object") || extensions.has("GL_EXT_framebuffer_object"));
		support_generate_mipmap = (support_fbo || extensions.has("GL_SGIS_generate_mipmap"));
		support_blend_func_separate = (gl_minor_version >= 4 || extensions.has("GL_EXT_blend_func_separate") || extensions.has("GL_ARB_draw_buffers_blend"));
		support_blend_subtract = (gl_minor_version >= 4 || extensions.has("GL_EXT_blend_subtract"));
		support_blend_equation_separate = (parsed_major >= 2 || extensions.has("GL_EXT_blend_equation_separate"));
		support_matrix_palette = false;
		support_draw_texture = false;
		support_point_size_array = false;
		support_depth24 = false;
		support_depth32 = false;
		support_packed_depth_stencil = extensions.has("GL_EXT_packed_depth_stencil");
		support_32_bits_indices = true;
		support_mapbuffer = support_vbo && (extensions.has("GL_ARB_map_buffer_range") || extensions.has("GL_NV_copy_buffer") || gl_minor_version >= 5);
		srgb_framebuffer_supported = extensions.has("GL_ARB_framebuffer_sRGB") || extensions.has("GL_EXT_framebuffer_sRGB");
		support_disjoint_timer_query = extensions.has("GL_ARB_timer_query") || extensions.has("GL_EXT_timer_query");
		support_vertex_half_float = extensions.has("GL_ARB_half_float_pixel") || extensions.has("GL_ARB_half_float_vertex");
		support_point_sprite = extensions.has("GL_ARB_point_sprite") || extensions.has("GL_NV_point_sprite") || parsed_major >= 2;

		support_texture_compression = extensions.has("GL_ARB_texture_compression") || gl_minor_version >= 3;
		float_texture_supported = extensions.has("GL_ARB_texture_float") || extensions.has("GL_ATI_texture_float");
		etc1_supported = extensions.has("GL_OES_compressed_ETC1_RGB8_texture");
		pvrtc_supported = extensions.has("GL_IMG_texture_compression_pvrtc");
		s3tc_supported = support_texture_compression && (extensions.has("GL_EXT_texture_compression_s3tc") || extensions.has("GL_S3_s3tc"));
		bptc_supported = support_texture_compression && extensions.has("GL_ARB_texture_compression_bptc");
		rgtc_supported = support_texture_compression && (extensions.has("GL_ARB_texture_compression_rgtc") || extensions.has("GL_EXT_texture_compression_rgtc"));
		support_3d_textures = extensions.has("GL_EXT_texture3D") || extensions.has("GL_ARB_texture3D") || gl_minor_version >= 2;

		if (gl_minor_version < 5) {
			if (support_fbo) {
				WARN_PRINT("GLES1: OpenGL version is lower than 1.5. Disabling FBOs.");
				support_fbo = false;
			}
			if (support_vbo) {
				WARN_PRINT("GLES1: OpenGL version is lower than 1.5. Disabling VBOs.");
				support_vbo = false;
			}
		}
	} else { // Mobile
		const bool has_vbo_procs = (
			Polyfill::genBuffers != nullptr &&
			Polyfill::bindBuffer != nullptr &&
			Polyfill::bufferData != nullptr &&
			Polyfill::bufferSubData != nullptr &&
			Polyfill::deleteBuffers != nullptr
		);
		const bool has_fbo_procs = (
			Polyfill::genFrameBuffers != nullptr &&
			Polyfill::bindFramebuffer != nullptr &&
			Polyfill::framebufferTexture2D != nullptr &&
			Polyfill::checkFrameBufferStatus != nullptr
		);

		support_vbo = has_vbo_procs && (gl_minor_version >= 1 || extensions.has("GL_OES_vertex_buffer_object") || extensions.has("GL_ARB_vertex_buffer_object"));
		support_fbo = has_fbo_procs && extensions.has("GL_OES_framebuffer_object");
		support_generate_mipmap = support_fbo;
		support_blend_func_separate = extensions.has("GL_OES_blend_func_separate");
		support_blend_subtract = extensions.has("GL_OES_blend_subtract");
		support_blend_equation_separate = extensions.has("GL_OES_blend_equation_separate");
		support_matrix_palette = (extensions.has("GL_OES_matrix_palette") || extensions.has("GL_OES_extended_matrix_palette")) && _probe_matrix_palette(max_vertex_units, max_palette_matrices);
		support_draw_texture = extensions.has("GL_OES_draw_texture");
		support_point_size_array = extensions.has("GL_OES_point_size_array");
		support_depth24 = extensions.has("GL_OES_depth24");
		support_depth32 = extensions.has("GL_OES_depth32");
		support_packed_depth_stencil = extensions.has("GL_OES_packed_depth_stencil");
		support_32_bits_indices = extensions.has("GL_OES_element_index_uint");
		support_mapbuffer = support_vbo && extensions.has("GL_OES_mapbuffer");
		srgb_framebuffer_supported = extensions.has("GL_EXT_sRGB");
		support_disjoint_timer_query = extensions.has("GL_EXT_disjoint_timer_query");
		support_vertex_half_float = extensions.has("GL_OES_vertex_half_float");
		support_point_sprite = (gl_minor_version >= 1 || extensions.has("GL_OES_point_sprite"));

		support_texture_compression = true;
		float_texture_supported = extensions.has("GL_OES_texture_float") || extensions.has("GL_EXT_color_buffer_float");
		etc1_supported = extensions.has("GL_OES_compressed_ETC1_RGB8_texture");
		pvrtc_supported = extensions.has("GL_IMG_texture_compression_pvrtc");
		support_3d_textures = extensions.has("GL_OES_texture_3D");

#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
		s3tc_supported = false; // Usually not supported on Mobile
#else
		s3tc_supported = extensions.has("GL_EXT_texture_compression_dxt1") || extensions.has("GL_EXT_texture_compression_s3tc");
#endif
	}

	if (!support_matrix_palette) {
		max_vertex_units = 0;
		max_palette_matrices = 0;
	}

	// Direct state probes
	support_cubemap = _probe_cubemap();
	support_depth_texture = _probe_depth_texture();
	support_shadow = support_depth_texture && _probe_texture_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
	support_npot_repeat_mipmap = _probe_npot();
	support_mirrored_repeat = _probe_texture_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
	support_texture_env_add = _probe_texture_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
	if (!is_gles_1_0 || extensions.has("GL_OES_texture_env_crossbar") || extensions.has("GL_ARB_texture_env_combine")) {
		support_texture_env_combine = _probe_texture_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
	} else {
		support_texture_env_combine = false;
	}
	if (support_texture_env_combine) {
		support_texture_env_dot3 = _probe_texture_envi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
		_probe_texture_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	} else {
		support_texture_env_dot3 = false;
	}
	support_alpha_test = _probe_alpha_func();

	support_anisotropic_filter = extensions.has("GL_EXT_texture_filter_anisotropic");
	if (support_anisotropic_filter) {
		if (_probe_texture_parameterf(GL_TEXTURE_2D, _GL_TEXTURE_MAX_ANISOTROPY_EXT, 1.0f)) {
			if (is_common_lite) {
				if (Polyfill::getFixedv) {
					GLfixed_t aniso_x = 65536;
					Polyfill::getFixedv(_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &aniso_x);
					GL_CHECK_ERROR("GLES1::Config::setup: glGetFixedv Anisotropic");
					anisotropic_level = static_cast<float>(aniso_x) / 65536.0f;
				} else {
					anisotropic_level = 1.0f;
				}
			} else if (support_state_queries) {
				glGetFloatv(_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &anisotropic_level);
				GL_CHECK_ERROR("GLES1::Config::setup: glGetFloatv Anisotropic");
			} else {
				anisotropic_level = 1.0f;
			}
			anisotropic_level = MIN(float(1 << int(GLOBAL_GET("rendering/textures/default_filters/anisotropic_filtering_level"))), anisotropic_level);
		} else {
			support_anisotropic_filter = false;
			anisotropic_level = 1.0f;
		}
	}

	// Project Settings
	force_vertex_shading = GLOBAL_GET("rendering/shading/overrides/force_vertex_shading");
	use_nearest_mip_filter = GLOBAL_GET("rendering/textures/default_filters/use_nearest_mipmap_filter");

	// Maximum values
	max_renderable_elements = GLOBAL_GET("rendering/limits/opengl/max_renderable_elements");
	max_renderable_lights = GLOBAL_GET("rendering/limits/opengl/max_renderable_lights");
	max_lights_per_object = GLOBAL_GET("rendering/limits/opengl/max_lights_per_object");

	// 2D and 3D batcher limits
	const bool is_low_tier = (
		is_gles_1_0 ||
		is_common_lite ||
		!support_vbo ||
		(!is_desktop_gl && max_texture_size <= 2048)
	);
	const bool is_high_tier = (
		!is_low_tier &&
		max_texture_size >= 8192 &&
		support_vbo &&
		support_fbo
	);

	const uint32_t auto_frame_verts = is_low_tier ? 131072U : (is_high_tier ? 0U : 524288U);
	const uint32_t auto_frame_prims = is_low_tier ? 65536U : (is_high_tier ? 0U : 262144U);
	const int64_t auto_vram_mb = is_low_tier ? ((max_texture_size <= 1024) ? 8 : 16) : (is_high_tier ? 64 : 32);
	const int64_t auto_canvas_poly_kb = is_low_tier ? 512 : (is_high_tier ? 2048 : 1024);

	const int64_t cfg_frame_verts = GLOBAL_GET("rendering/limits/opengl/max_frame_vertices");
	const int64_t cfg_frame_prims = GLOBAL_GET("rendering/limits/opengl/max_frame_primitives");
	const int64_t cfg_vram_mb = GLOBAL_GET("rendering/limits/opengl/max_batcher_vram_mb");
	const int64_t cfg_canvas_poly_kb = GLOBAL_GET("rendering/limits/opengl/max_canvas_polygon_buffer_kb");

	// 0 = Auto (hardware-derived), -1 = Unlimited, >0 = Explicit user override.
	if (cfg_frame_verts < 0) {
		max_frame_vertices = 0U;
	} else if (cfg_frame_verts == 0) {
		max_frame_vertices = auto_frame_verts;
	} else {
		max_frame_vertices = static_cast<uint32_t>(MIN(cfg_frame_verts, static_cast<int64_t>(UINT32_MAX)));
	}

	if (cfg_frame_prims < 0) {
		max_frame_primitives = 0U;
	} else if (cfg_frame_prims == 0) {
		max_frame_primitives = auto_frame_prims;
	} else {
		max_frame_primitives = static_cast<uint32_t>(MIN(cfg_frame_prims, static_cast<int64_t>(UINT32_MAX)));
	}

	const int64_t resolved_vram_mb = (cfg_vram_mb <= 0) ? auto_vram_mb : cfg_vram_mb;
	const int64_t resolved_canvas_poly_kb = (cfg_canvas_poly_kb <= 0) ? auto_canvas_poly_kb : cfg_canvas_poly_kb;

	max_batcher_vram_bytes = static_cast<uint64_t>(CLAMP(resolved_vram_mb, static_cast<int64_t>(4), static_cast<int64_t>(256))) * 1024ULL * 1024ULL;
	max_canvas_polygon_buffer_bytes = static_cast<uint32_t>(CLAMP(resolved_canvas_poly_kb, static_cast<int64_t>(128), static_cast<int64_t>(16384))) * 1024U;

	// Workarounds
	if (rendering_device_name.left(13) == "Adreno (TM) 3") {
		adreno_3xx_compatibility = true;
	}

	is_android_emulator = (
		rendering_device_name.contains("Android Emulator") ||
		rendering_device_name.contains("SwiftShader") ||
		rendering_device_name.contains("Goldfish")
	);
	
	if (rendering_device_name.contains("Apple Software")) {
		// Apple Software GPU renderer crashes while reporting it has it available
		support_disjoint_timer_query = false;
	}

	if (is_android_emulator) {
		// Force a simpler 2-unit pipeline
		max_texture_units = MIN(max_texture_units, 2);
		max_texture_image_units = MIN(max_texture_image_units, 2);
		support_vbo = false;
	}

	if (OS::get_singleton()->get_current_rendering_driver_name() == "opengl1_angle") {
		polyfill_half2float = false;
	}
}

Config::~Config() {
	singleton = nullptr;
}

#endif // GLES1_ENABLED
