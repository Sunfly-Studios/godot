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

#ifdef GLES2_ENABLED

#include "config.h"

#include "drivers/gles2/rasterizer_gles2.h"
#include "drivers/gles2/shaders/s3tc_endianess_check.glsl.gen.h"

#include "drivers/gles_common/error_macros.h"

#ifdef WEB_ENABLED
#include <emscripten/html5_webgl.h>
#endif

using namespace GLES2;

#define _GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#define _EXT_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1

Config *Config::singleton = nullptr;

void Config::_flush_gl_errors() {
	while (glGetError() != GL_NO_ERROR) {
		// Flush the error state
	}
}

bool Config::_probe_texture_parameterf(GLenum p_target, GLenum p_pname, GLfloat p_param) {
	_flush_gl_errors();

	GLuint dummy_tex;
	glGenTextures(1, &dummy_tex);
	glBindTexture(p_target, dummy_tex);

	glTexParameterf(p_target, p_pname, p_param);
	bool supported = (glGetError() == GL_NO_ERROR);

	glBindTexture(p_target, 0);
	glDeleteTextures(1, &dummy_tex);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_texture_parameteri(GLenum p_target, GLenum p_pname, GLint p_param) {
	_flush_gl_errors();

	GLuint dummy_tex;
	glGenTextures(1, &dummy_tex);
	glBindTexture(p_target, dummy_tex);

	glTexParameteri(p_target, p_pname, p_param);
	bool supported = (glGetError() == GL_NO_ERROR);

	glBindTexture(p_target, 0);
	glDeleteTextures(1, &dummy_tex);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_depth_texture_support() {
	_flush_gl_errors();

	GLuint dummy_tex;
	glGenTextures(1, &dummy_tex);
	glBindTexture(GL_TEXTURE_2D, dummy_tex);

	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 4, 4, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, nullptr);
	bool supported = (glGetError() == GL_NO_ERROR);

	glBindTexture(GL_TEXTURE_2D, 0);
	glDeleteTextures(1, &dummy_tex);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_unpack_pack_swap_bytes() {
	_flush_gl_errors();

#ifdef GL_API_ENABLED
	// Test both
	bool ok = false;
	glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE);
	ok = (glGetError() == GL_NO_ERROR);
	
	_flush_gl_errors();

	glPixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);

	ok = (glGetError() == GL_NO_ERROR);

	_flush_gl_errors();

	return ok;
#else
	// ES does not support either of the above
	return false;
#endif
}

bool Config::_probe_disjoint_timer_query_support() {
	_flush_gl_errors();

	GLint test_val;
	glGetIntegerv(GL_GPU_DISJOINT_EXT, &test_val);
	bool supported = (glGetError() == GL_NO_ERROR);

	_flush_gl_errors();
	return supported;
}

bool Config::_probe_npot() {
	_flush_gl_errors();

	GLint prev_tex = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);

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

	glBindTexture(GL_TEXTURE_2D, prev_tex);
	glDeleteTextures(1, &tex);
	_flush_gl_errors();
	return ok;
}

bool Config::_probe_float_texture() {
	_flush_gl_errors();

	GLint prev_tex = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);

	GLuint tex = 0;
	glGenTextures(1, &tex);
	if (glGetError() != GL_NO_ERROR || tex == 0) {
		_flush_gl_errors();
		return false;
	}

	const float px[4 * 4 * 4] = {};
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_FLOAT, px);
	const bool ok = (glGetError() == GL_NO_ERROR);

	glBindTexture(GL_TEXTURE_2D, prev_tex);
	glDeleteTextures(1, &tex);
	_flush_gl_errors();
	return ok;
}

bool Config::_probe_s3tc_endianness() {
	_flush_gl_errors();

	// Save GL state
	GLint prev_program = 0;
	GLint prev_fbo = 0;
	GLint prev_viewport[4] = { 0, 0, 0, 0 };
	GLint prev_active_tex = GL_TEXTURE0;
	GLint prev_tex_2d = 0;
	GLint prev_array_buf = 0;
	GLint prev_vao = 0;
	GLint prev_pack_align = 4;
	GLint prev_unpack_align = 4;
	GLboolean prev_scissor = GL_FALSE;
	GLboolean prev_blend = GL_FALSE;
	GLboolean prev_depth = GL_FALSE;
	GLboolean prev_cull = GL_FALSE;
	GLboolean prev_color_mask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	GLfloat prev_clear_color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

	glGetIntegerv(GL_CURRENT_PROGRAM, &prev_program);
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
	glGetIntegerv(GL_VIEWPORT, prev_viewport);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
	glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex_2d);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_array_buf);
	if (support_vao) {
		glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
	}
	glGetIntegerv(GL_PACK_ALIGNMENT, &prev_pack_align);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_unpack_align);
	prev_scissor = glIsEnabled(GL_SCISSOR_TEST);
	prev_blend = glIsEnabled(GL_BLEND);
	prev_depth = glIsEnabled(GL_DEPTH_TEST);
	prev_cull = glIsEnabled(GL_CULL_FACE);
	glGetBooleanv(GL_COLOR_WRITEMASK, prev_color_mask);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, prev_clear_color);
	_flush_gl_errors();

	GLuint fbo = 0;
	GLuint color_tex = 0;
	GLuint dxt_tex = 0;
	GLuint vbo = 0;
	bool result = false;

	glGenFramebuffers(1, &fbo);
	glGenTextures(1, &color_tex);
	glGenTextures(1, &dxt_tex);
	glGenBuffers(1, &vbo);

	if (fbo != 0 && color_tex != 0 && dxt_tex != 0 && vbo != 0) {
		glBindTexture(GL_TEXTURE_2D, color_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_tex, 0);

		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
			glViewport(0, 0, 1, 1);
			glDisable(GL_SCISSOR_TEST);
			glDisable(GL_BLEND);
			glDisable(GL_DEPTH_TEST);
			glDisable(GL_CULL_FACE);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

			// Verify glClear + glReadPixels channel order before testing S3TC
			glClearColor(1.0f, 0.25f, 0.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			uint8_t px[4] = { 0, 0, 0, 0 };
			glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
			const bool readback_ok = (glGetError() == GL_NO_ERROR) && (px[0] > 230 && px[1] > 40 && px[1] < 90 && px[2] < 25 && px[3] > 230);

			if (readback_ok) {
				S3TcEndianessCheckShaderGLES2 probe_shader;
				probe_shader.initialize();
				RID probe_version = probe_shader.version_create();

				if (probe_version.is_valid() && probe_shader.version_bind_shader(probe_version, S3TcEndianessCheckShaderGLES2::MODE_DEFAULT)) {
					static constexpr float TRI[6] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };
					if (support_vao) {
						glBindVertexArray(0);
					}
					glBindBuffer(GL_ARRAY_BUFFER, vbo);
					glBufferData(GL_ARRAY_BUFFER, sizeof(TRI), TRI, GL_STATIC_DRAW);
					glEnableVertexAttribArray(0);
					glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

					glBindTexture(GL_TEXTURE_2D, dxt_tex);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

					// Asymmetric RGB565 red (0xF800) in little-endian vs byte-swapped order
					static constexpr uint8_t DXT1_RAW[8] = { 0x00, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
					static constexpr uint8_t DXT1_SWAPPED[8] = { 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

					_flush_gl_errors();
					glCompressedTexImage2D(GL_TEXTURE_2D, 0, _EXT_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, 0, 8, DXT1_RAW);
					if (glGetError() == GL_NO_ERROR) {
						glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
						glClear(GL_COLOR_BUFFER_BIT);
						glDrawArrays(GL_TRIANGLES, 0, 3);
						memset(px, 0, sizeof(px));
						glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
						if (glGetError() == GL_NO_ERROR && px[0] > 230 && px[1] < 25 && px[2] < 25) {
							s3tc_swap_bytes = false;
							result = true;
						}
					}

					if (!result) {
						_flush_gl_errors();
						glCompressedTexImage2D(GL_TEXTURE_2D, 0, _EXT_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, 0, 8, DXT1_SWAPPED);
						if (glGetError() == GL_NO_ERROR) {
							glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
							glClear(GL_COLOR_BUFFER_BIT);
							glDrawArrays(GL_TRIANGLES, 0, 3);
							memset(px, 0, sizeof(px));
							glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
							if (glGetError() == GL_NO_ERROR && px[0] > 230 && px[1] < 25 && px[2] < 25) {
								s3tc_swap_bytes = true;
								result = true;
							}
						}
					}

					glDisableVertexAttribArray(0);
				}

				if (probe_version.is_valid()) {
					probe_shader.version_free(probe_version);
				}
			}
		}
	}

	// Cleanup temporary objects
	if (vbo != 0) {
		glDeleteBuffers(1, &vbo);
	}
	if (dxt_tex != 0) {
		glDeleteTextures(1, &dxt_tex);
	}
	if (color_tex != 0) {
		glDeleteTextures(1, &color_tex);
	}
	if (fbo != 0) {
		glDeleteFramebuffers(1, &fbo);
	}

	// Restore GL state
	glUseProgram(prev_program);
	glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo);
	glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
	if (prev_scissor) {
		glEnable(GL_SCISSOR_TEST);
	} else {
		glDisable(GL_SCISSOR_TEST);
	}
	if (prev_blend) {
		glEnable(GL_BLEND);
	} else {
		glDisable(GL_BLEND);
	}
	if (prev_depth) {
		glEnable(GL_DEPTH_TEST);
	} else {
		glDisable(GL_DEPTH_TEST);
	}
	if (prev_cull) {
		glEnable(GL_CULL_FACE);
	} else {
		glDisable(GL_CULL_FACE);
	}
	glColorMask(prev_color_mask[0], prev_color_mask[1], prev_color_mask[2], prev_color_mask[3]);
	glClearColor(prev_clear_color[0], prev_clear_color[1], prev_clear_color[2], prev_clear_color[3]);
	glPixelStorei(GL_PACK_ALIGNMENT, prev_pack_align);
	glPixelStorei(GL_UNPACK_ALIGNMENT, prev_unpack_align);
	glBindBuffer(GL_ARRAY_BUFFER, prev_array_buf);
	if (support_vao) {
		glBindVertexArray(prev_vao);
	}
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, prev_tex_2d);
	glActiveTexture(prev_active_tex);
	_flush_gl_errors();
	return result;
}

Config::Config() {
	singleton = this;

	_flush_gl_errors();

	is_desktop_gl = RasterizerGLES2::is_gles_over_gl();

#ifdef WEB_ENABLED
	{
		char *extension_array_string = emscripten_webgl_get_supported_extensions();
		PackedStringArray extension_array = String((const char *)extension_array_string).split(" ");
		extensions.reserve(extension_array.size() * 2);
		for (const String &s : extension_array) {
			extensions.insert(s);
			extensions.insert("GL_" + s);
		}
		free(extension_array_string);
	}
#else
	const GLubyte *extension_string = glGetString(GL_EXTENSIONS);
	GL_CHECK_ERROR("GLES2::Config::setup: glGetString(GL_EXTENSIONS)");
	if (extension_string != nullptr) {
		const GLubyte *start = extension_string;
		const GLubyte *end = extension_string + strlen((const char *)extension_string);
		const GLubyte *current = start;

		while (current < end) {
			if (*current == ' ' || *current == '\0') {
				extensions.insert(String((const char *)start, (int)(current - start)));
				start = current + 1;
			}
			current++;
		}
	}
#endif

	_flush_gl_errors();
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

	int parsed_major = 2;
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
		gl_minor_version = (parsed_major >= 3) ? 1U : static_cast<uint32_t>(MAX(parsed_minor, 0));
	} else {
		gl_minor_version = static_cast<uint32_t>(MAX(parsed_minor, 0));
	}

	// Base extensions
	bptc_supported = extensions.has("GL_ARB_texture_compression_bptc") || extensions.has("EXT_texture_compression_bptc");
	astc_supported = extensions.has("GL_KHR_texture_compression_astc") || extensions.has("GL_OES_texture_compression_astc") || extensions.has("GL_KHR_texture_compression_astc_ldr") || extensions.has("GL_KHR_texture_compression_astc_hdr");
	astc_hdr_supported = extensions.has("GL_KHR_texture_compression_astc_hdr");
	astc_layered_supported = extensions.has("GL_KHR_texture_compression_astc_sliced_3d");
	rgtc_supported = extensions.has("GL_EXT_texture_compression_rgtc") || extensions.has("GL_ARB_texture_compression_rgtc") || extensions.has("EXT_texture_compression_rgtc");
	support_instancing = extensions.has("GL_EXT_draw_instanced") || extensions.has("GL_ANGLE_instanced_arrays") || extensions.has("GL_ARB_draw_instanced");
	support_frag_depth = extensions.has("GL_EXT_frag_depth");
	texture_lod_supported = extensions.has("GL_EXT_shader_texture_lod");

	// More extensions
	support_vao = extensions.has("GL_OES_vertex_array_object") || extensions.has("GL_ARB_vertex_array_object");
	support_vertex_half_float = extensions.has("GL_OES_vertex_half_float");
	support_texture_half_float = extensions.has("GL_OES_texture_half_float");
	support_depth24 = extensions.has("GL_OES_depth24");
	support_depth32 = extensions.has("GL_OES_depth32");
	support_packed_depth_stencil = extensions.has("GL_OES_packed_depth_stencil");
	support_blend_equation_separate = extensions.has("GL_OES_blend_equation_separate");
	support_depth_texture = (
		extensions.has("GL_OES_depth_texture") ||
		extensions.has("GL_ARB_depth_texture") ||
		extensions.has("GL_ANGLE_depth_texture")
	) && _probe_depth_texture_support();
	support_draw_buffers = extensions.has("GL_EXT_draw_buffers");
	support_texture_rg = extensions.has("GL_EXT_texture_rg");
	external_texture_supported = extensions.has("GL_OES_EGL_image_external");
	support_transform_feedback = extensions.has("GL_EXT_transform_feedback") || extensions.has("GL_NV_transform_feedback") || extensions.has("GL_ARB_transform_feedback2");
	support_mapbuffer = extensions.has("GL_OES_mapbuffer");
	support_disjoint_timer_query = (
		extensions.has("GL_EXT_disjoint_timer_query") ||
		extensions.has("GL_ARB_timer_query") ||
		extensions.has("GL_EXT_timer_query")
	) && _probe_disjoint_timer_query_support();
	support_unpack_pack_swap_bytes = _probe_unpack_pack_swap_bytes();

	if (is_desktop_gl) {
		float_texture_supported = (parsed_major >= 3 || extensions.has("GL_ARB_texture_float") || extensions.has("GL_ATI_texture_float")) && _probe_float_texture();
		etc2_supported = extensions.has("GL_ARB_ES3_compatibility");
		s3tc_supported = extensions.has("GL_EXT_texture_compression_s3tc") || extensions.has("GL_S3_s3tc");
		support_npot_repeat_mipmap = (parsed_major >= 2 || extensions.has("GL_ARB_texture_non_power_of_two")) && _probe_npot();
		support_32_bits_indices = true;
		texture_lod_supported = (parsed_major >= 2 || extensions.has("GL_ARB_shader_texture_lod"));

		// Desktop OpenGL almost universally supports these
		support_depth24 = true;
		support_packed_depth_stencil = (parsed_major >= 3 || extensions.has("GL_EXT_packed_depth_stencil") || extensions.has("GL_ARB_framebuffer_object"));
		support_blend_equation_separate = (parsed_major >= 2 || extensions.has("GL_EXT_blend_equation_separate"));
		support_depth_texture = (parsed_major >= 2 || extensions.has("GL_ARB_depth_texture")) && _probe_depth_texture_support();
		support_draw_buffers = (parsed_major >= 2 || extensions.has("GL_ARB_draw_buffers"));
		support_mapbuffer = (parsed_major >= 2 || extensions.has("GL_ARB_vertex_buffer_object"));
	} else {
		float_texture_supported = (extensions.has("GL_OES_texture_float") || extensions.has("GL_EXT_color_buffer_float")) && _probe_float_texture();
		etc2_supported = (parsed_major >= 3 || extensions.has("GL_OES_compressed_ETC2_RGB8_texture"));
#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
		// Some Android devices report support for S3TC but we don't expect that
		// and don't export the textures.
		s3tc_supported = false;
		support_mapbuffer = false;
#else
		s3tc_supported = extensions.has("GL_EXT_texture_compression_dxt1") || extensions.has("GL_EXT_texture_compression_s3tc") || extensions.has("WEBGL_compressed_texture_s3tc");
#endif
		support_npot_repeat_mipmap = extensions.has("GL_OES_texture_npot") && _probe_npot();
		support_32_bits_indices = extensions.has("GL_OES_element_index_uint");
	}

	GLint result = 0;
	GLint result_2[2] = { 0, 0 };

	_flush_gl_errors();
	glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &result);
	max_vertex_texture_image_units = (glGetError() == GL_NO_ERROR && result >= 0) ? result : 0;

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &result);
	max_texture_image_units = (glGetError() == GL_NO_ERROR && result >= 8) ? result : 8;

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &result);
	max_texture_size = (glGetError() == GL_NO_ERROR && result >= 64) ? result : 2048;

	_flush_gl_errors();
	glGetIntegerv(GL_MAX_VIEWPORT_DIMS, result_2);
	if (glGetError() == GL_NO_ERROR) {
		max_viewport_size[0] = (result_2[0] >= 64) ? result_2[0] : 2048;
		max_viewport_size[1] = (result_2[1] >= 64) ? result_2[1] : 2048;
	} else {
		max_viewport_size[0] = 2048;
		max_viewport_size[1] = 2048;
	}

	_flush_gl_errors();
	result = 0;
	glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &result);
	max_vertex_attribs = (glGetError() == GL_NO_ERROR && result >= 8) ? result : 8;

	GL_CHECK_ERROR("GLES2::Config::setup: Base glGetIntegerv limits");

	max_attrib_limit = MIN(static_cast<uint32_t>(RS::ARRAY_INDEX), static_cast<uint32_t>(max_vertex_attribs));

	// GLES2 does not support UBO
	max_uniform_buffer_size = 0;

	constexpr GLint DEFAULT_MAX_ELEMENTS_VERTICES = 65535;
	constexpr GLint DEFAULT_MAX_ELEMENTS_INDICES = 131072;

	if (RasterizerGLES2::is_gles_over_gl()) {
		_flush_gl_errors();
		result = 0;
		glGetIntegerv(GL_MAX_ELEMENTS_VERTICES, &result);
		max_elements_vertices = (glGetError() == GL_NO_ERROR && result > 0) ? result : DEFAULT_MAX_ELEMENTS_VERTICES;

		_flush_gl_errors();
		result = 0;
		glGetIntegerv(GL_MAX_ELEMENTS_INDICES, &result);
		max_elements_indices = (glGetError() == GL_NO_ERROR && result > 0) ? result : DEFAULT_MAX_ELEMENTS_INDICES;
		_flush_gl_errors();
	} else {
		max_elements_vertices = DEFAULT_MAX_ELEMENTS_VERTICES;
		max_elements_indices = DEFAULT_MAX_ELEMENTS_INDICES;
	}

	GLint max_varyings = 0;
	if (RasterizerGLES2::is_gles_over_gl()) {
		glGetIntegerv(GL_MAX_VARYING_FLOATS, &max_varyings);
		max_varyings /= 4; // Convert floats to vectors
	} else {
		glGetIntegerv(GL_MAX_VARYING_VECTORS, &max_varyings);
	}
	GL_CHECK_ERROR("GLES2::Config::setup: glGetIntegerv(MAX_VARYING)");
	max_shader_varyings = (uint32_t)max_varyings;

	GLint max_vert_uniform_vectors = 128;
	if (RasterizerGLES2::is_gles_over_gl()) {
		GLint max_vert_uniform_components = 0;
		glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &max_vert_uniform_components);
		GL_CHECK_ERROR("GLES2::Config::setup: glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS)");
		if (max_vert_uniform_components >= 512) {
			max_vert_uniform_vectors = max_vert_uniform_components / 4;
		}
	} else {
		GLint queried_vectors = 0;
		glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &queried_vectors);
		GL_CHECK_ERROR("GLES2::Config::setup: glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS)");
		if (queried_vectors >= 128) {
			max_vert_uniform_vectors = queried_vectors;
		}
	}
	// Reserve 64 vec4s for scene/camera/shadow/material uniforms.
	// Each MPI instance uses 4 vec4s (3 xform + 1 color).
	const GLint available_mpi_vectors = MAX(max_vert_uniform_vectors - 64, 32);
	max_mpi_instances = static_cast<uint32_t>(CLAMP(available_mpi_vectors / 4, 8, 32));

	support_anisotropic_filter = extensions.has("GL_EXT_texture_filter_anisotropic");
	if (support_anisotropic_filter) {
		// Probe Anisotropic filter support to ensure
		// it doesn't crash despite the extension string
		if (_probe_texture_parameterf(GL_TEXTURE_2D, _GL_TEXTURE_MAX_ANISOTROPY_EXT, 1.0f)) {
			glGetFloatv(_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &anisotropic_level);
			GL_CHECK_ERROR("GLES2::Config::setup: glGetFloatv Anisotropic");
			anisotropic_level = MIN(float(1 << int(GLOBAL_GET("rendering/textures/default_filters/anisotropic_filtering_level"))), anisotropic_level);
		} else {
			support_anisotropic_filter = false;
			anisotropic_level = 1.0f;
		}
	}

	// Cache 3D texture support
	// Some drivers expose it under the ARB or
	// standard GL string if they are desktop wrappers
	support_3d_textures = extensions.has("GL_OES_texture_3D") || extensions.has("GL_EXT_texture3D") || extensions.has("GL_ARB_texture3D");

#ifdef WEB_ENABLED
	msaa_supported = false;
#else
	msaa_supported = extensions.has("GL_EXT_framebuffer_multisample");
	if (msaa_supported) {
		glGetIntegerv(GL_MAX_SAMPLES, &msaa_max_samples);
	} else {
		msaa_max_samples = 0;
	}
#endif

	force_vertex_shading = GLOBAL_GET("rendering/shading/overrides/force_vertex_shading");
	use_nearest_mip_filter = GLOBAL_GET("rendering/textures/default_filters/use_nearest_mipmap_filter");

	max_renderable_elements = GLOBAL_GET("rendering/limits/opengl/max_renderable_elements");
	max_renderable_lights = GLOBAL_GET("rendering/limits/opengl/max_renderable_lights");
	max_lights_per_object = GLOBAL_GET("rendering/limits/opengl/max_lights_per_object");
	vram_budget_mb = GLOBAL_GET("rendering/limits/opengl/vram_budget_mb");
	max_frame_vertices = GLOBAL_GET("rendering/limits/opengl/max_frame_vertices");
	max_frame_primitives = GLOBAL_GET("rendering/limits/opengl/max_frame_primitives");

	// Adreno 3xx Compatibility / Workarounds
	if (rendering_device_name.left(13) == "Adreno (TM) 3") {
		adreno_3xx_compatibility = true;
	} else if (rendering_device_name.contains("PowerVR")) {
		disable_transform_feedback_shader_cache = true;
	}
	
	// Liar compilers workaround

	// Mesa 9 GLSL compiler liar workaround
	const bool is_llvmpipe = rendering_device_name.contains("llvmpipe");
	if (is_llvmpipe) {
		if (version_string.contains("Mesa 9")) {
			support_instancing = false;
			texture_lod_supported = false;
		}

		if (version_string.contains("Mesa 7")) {
			texture_lod_supported = false;
		}
	}

	if (rendering_device_name.contains("Mali")) {
		// Mali GPUs in GLES2 mode often report false positives for float support
		float_texture_supported = false;
	}

	bool depth_support_blacklist = (
		rendering_device_name.contains("VMware")
	);
	if (rendering_device_name.contains("ANGLE") && depth_support_blacklist) {
		// "Technically supported" in the front-end,
		// usually not in the back-end.
		support_depth_texture = false;
	}

	is_android_emulator = (
		rendering_device_name.contains("Android Emulator") ||
		rendering_device_name.contains("SwiftShader") ||
		rendering_device_name.contains("Goldfish")
	);
	
	if (OS::get_singleton()->get_current_rendering_driver_name() == "opengl2_angle" || OS::get_singleton()->has_feature("web")) {
		polyfill_half2float = false;
	}

	if (s3tc_supported) {
		s3tc_supported = _probe_s3tc_endianness();
	}
}

Config::~Config() {
	singleton = nullptr;
}

#endif // GLES2_ENABLED
