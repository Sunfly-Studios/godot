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
#define _EXT_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1

Config *Config::singleton = nullptr;

#ifdef BIG_ENDIAN_ENABLED

static bool _probe_draw_dxt1_and_check_red(GLuint p_tex, const uint8_t p_block[8], bool p_is_common_lite) {
	static const GLfloat QUAD_POS[8] = {
		-1.0f, -1.0f,
		1.0f, -1.0f,
		-1.0f, 1.0f,
		1.0f, 1.0f
	};
	static const GLfloat QUAD_UV[8] = {
		0.0f, 0.0f,
		1.0f, 0.0f,
		0.0f, 1.0f,
		1.0f, 1.0f
	};
	static const GLfixed_t QUAD_POS_X[8] = {
		-65536, -65536,
		65536, -65536,
		-65536, 65536,
		65536, 65536
	};
	static const GLfixed_t QUAD_UV_X[8] = {
		0, 0,
		65536, 0,
		0, 65536,
		65536, 65536
	};

	glBindTexture(GL_TEXTURE_2D, p_tex);
	glCompressedTexImage2D(GL_TEXTURE_2D, 0, _EXT_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, 0, 8, p_block);
	if (glGetError() != GL_NO_ERROR) {
		return false;
	}

	if (p_is_common_lite) {
		if (Polyfill::clearColorx) {
			Polyfill::clearColorx(0, 0, 0, 65536);
		}
		if (Polyfill::color4x) {
			Polyfill::color4x(65536, 65536, 65536, 65536);
		}
		glVertexPointer(2, GL_FIXED, 0, QUAD_POS_X);
		glTexCoordPointer(2, GL_FIXED, 0, QUAD_UV_X);
	} else {
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
		glVertexPointer(2, GL_FLOAT, 0, QUAD_POS);
		glTexCoordPointer(2, GL_FLOAT, 0, QUAD_UV);
	}

	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

	uint8_t px[4] = { 0, 0, 0, 0 };
	glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	if (glGetError() != GL_NO_ERROR) {
		return false;
	}

	return (px[0] > 200 && px[1] < 30 && px[2] < 30);
}

#endif // BIG_ENDIAN_ENABLED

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

void Config::_probe_s3tc_endianness() {
	s3tc_swap_bytes = false;

	if (!support_texture_compression || !s3tc_supported) {
		return;
	}

#ifdef BIG_ENDIAN_ENABLED
	if (!support_fbo) {
		// Use CPU decompression right away
		s3tc_supported = false;
		return;
	}

	_flush_gl_errors();

	// Save all of the state since we're going to be mutating it all
	GLint prev_fbo = 0;
	GLint prev_viewport[4] = { 0, 0, 0, 0 };
	GLboolean prev_scissor = GL_FALSE;
	GLboolean prev_depth_test = GL_FALSE;
	GLboolean prev_depth_mask = GL_TRUE;
	GLboolean prev_cull = GL_FALSE;
	GLboolean prev_blend = GL_FALSE;
	GLboolean prev_lighting = GL_FALSE;
	GLboolean prev_fog = GL_FALSE;
	GLboolean prev_alpha_test = GL_FALSE;
	GLboolean prev_color_mask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	GLfloat prev_clear_color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	GLint prev_active_tex = GL_TEXTURE0;
	GLint prev_client_active_tex = GL_TEXTURE0;
	GLint prev_tex_2d = 0;
	GLboolean prev_tex_2d_enabled = GL_FALSE;
	GLint prev_vbo = 0;
	GLint prev_ibo = 0;

	if (support_state_queries) {
		glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES, &prev_fbo);
		glGetIntegerv(GL_VIEWPORT, prev_viewport);
		glGetBooleanv(GL_SCISSOR_TEST, &prev_scissor);
		glGetBooleanv(GL_DEPTH_TEST, &prev_depth_test);
		glGetBooleanv(GL_DEPTH_WRITEMASK, &prev_depth_mask);
		glGetBooleanv(GL_CULL_FACE, &prev_cull);
		glGetBooleanv(GL_BLEND, &prev_blend);
		glGetBooleanv(GL_LIGHTING, &prev_lighting);
		glGetBooleanv(GL_FOG, &prev_fog);
		glGetBooleanv(GL_ALPHA_TEST, &prev_alpha_test);
		glGetBooleanv(GL_COLOR_WRITEMASK, prev_color_mask);
		if (!is_common_lite) {
			glGetFloatv(GL_COLOR_CLEAR_VALUE, prev_clear_color);
		}
		if (max_texture_units > 1) {
			glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
			glGetIntegerv(GL_CLIENT_ACTIVE_TEXTURE, &prev_client_active_tex);
			glActiveTexture(GL_TEXTURE0);
			glClientActiveTexture(GL_TEXTURE0);
		}
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex_2d);
		glGetBooleanv(GL_TEXTURE_2D, &prev_tex_2d_enabled);
		if (support_vbo) {
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_vbo);
			glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &prev_ibo);
		}
		GL_CHECK_ERROR("GLES1::Config::_probe_s3tc_endianness: state capture");
	} else if (max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
	}

	GLuint fbo = 0;
	GLuint color_tex = 0;
	GLuint dxt_tex = 0;

	// Generate the dummies
	glGenFramebuffersOES(1, &fbo);
	glGenTextures(1, &color_tex);
	glGenTextures(1, &dxt_tex);

	bool probe_ready = (fbo != 0 && color_tex != 0 && dxt_tex != 0 && glGetError() == GL_NO_ERROR);
	if (probe_ready) {
		// Generate a single 4x4 solid-colour DXT1 block
		glBindTexture(GL_TEXTURE_2D, color_tex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		if (is_common_lite && Polyfill::texParameterx) {
			Polyfill::texParameterx(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			Polyfill::texParameterx(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		} else if (!support_tex_param_int) {
			glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLfloat>(GL_NEAREST));
			glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLfloat>(GL_NEAREST));
		} else {
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		}

		// Render it into the 1x1 FBO
		glBindFramebufferOES(GL_FRAMEBUFFER_OES, fbo);
		glFramebufferTexture2DOES(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_2D, color_tex, 0);
		probe_ready = (glCheckFramebufferStatusOES(GL_FRAMEBUFFER_OES) == GL_FRAMEBUFFER_COMPLETE_OES);
	}

	if (!probe_ready) {
		// Use CPU if that failed
		s3tc_supported = false;
	} else {
		glViewport(0, 0, 1, 1);
		glDisable(GL_SCISSOR_TEST);
		glDisable(GL_DEPTH_TEST);
		glDepthMask(GL_FALSE);
		glDisable(GL_CULL_FACE);
		glDisable(GL_BLEND);
		glDisable(GL_LIGHTING);
		glDisable(GL_FOG);
		glDisable(GL_ALPHA_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		if (is_desktop_gl) {
			glPixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);

			if (support_unpack_pack_swap_bytes) {
				glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE);
			}
		}

		// Verify glReadPixels channel ordering with an asymmetric clear color.
		if (is_common_lite && Polyfill::clearColorx) {
			Polyfill::clearColorx(65536, 16384, 0, 65536);
		} else {
			glClearColor(1.0f, 0.25f, 0.0f, 1.0f);
		}
		glClear(GL_COLOR_BUFFER_BIT);

		// Read it back
		uint8_t readback_px[4] = { 0, 0, 0, 0 };
		glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, readback_px);
		const bool readback_ok = (
			glGetError() == GL_NO_ERROR &&
			readback_px[0] > 200 &&
			readback_px[1] > 30 && readback_px[1] < 100 &&
			readback_px[2] < 30 &&
			readback_px[3] > 200
		);

		if (!readback_ok) {
			s3tc_supported = false;
			s3tc_swap_bytes = false;
		} else {
			// Setup the matricies
			glMatrixMode(GL_PROJECTION);
			glPushMatrix();
			glLoadIdentity();
			glMatrixMode(GL_MODELVIEW);
			glPushMatrix();
			glLoadIdentity();
			glMatrixMode(GL_TEXTURE);
			glPushMatrix();
			glLoadIdentity();
			glMatrixMode(GL_MODELVIEW);

			if (support_vbo) {
				glBindBuffer(GL_ARRAY_BUFFER, 0);
				glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			}

			glEnable(GL_TEXTURE_2D);
			glBindTexture(GL_TEXTURE_2D, dxt_tex);
			if (is_common_lite && Polyfill::texParameterx) {
				Polyfill::texParameterx(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				Polyfill::texParameterx(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				Polyfill::texParameterx(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				Polyfill::texParameterx(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			} else if (!support_tex_param_int) {
				glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLfloat>(GL_NEAREST));
				glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLfloat>(GL_NEAREST));
				glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLfloat>(GL_CLAMP_TO_EDGE));
				glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLfloat>(GL_CLAMP_TO_EDGE));
			} else {
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			}

			if (is_common_lite && Polyfill::texEnvx) {
				Polyfill::texEnvx(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
			} else if (!support_tex_param_int) {
				glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, static_cast<GLfloat>(GL_REPLACE));
			} else {
				glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
			}

			glEnableClientState(GL_VERTEX_ARRAY);
			glEnableClientState(GL_TEXTURE_COORD_ARRAY);
			glDisableClientState(GL_COLOR_ARRAY);
			glDisableClientState(GL_NORMAL_ARRAY);

			// Solid red RGB565 (0xF800) in standard little-endian S3TC block layout.
			const uint8_t dxt1_red_raw[8] = { 0x00, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
			// Byte-swapped 16-bit endpoint words for legacy Big Endian drivers expecting swapped words.
			const uint8_t dxt1_red_swapped[8] = { 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

			if (_probe_draw_dxt1_and_check_red(dxt_tex, dxt1_red_raw, is_common_lite)) {
				s3tc_supported = true;
				s3tc_swap_bytes = false;
			} else if (_probe_draw_dxt1_and_check_red(dxt_tex, dxt1_red_swapped, is_common_lite)) {
				s3tc_supported = true;
				s3tc_swap_bytes = true;
			} else {
				s3tc_supported = false;
				s3tc_swap_bytes = false;
			}

			glDisableClientState(GL_VERTEX_ARRAY);
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);

			if (is_common_lite && Polyfill::texEnvx) {
				Polyfill::texEnvx(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
			} else if (!support_tex_param_int) {
				glTexEnvf(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, static_cast<GLfloat>(GL_MODULATE));
			} else {
				glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
			}

			glMatrixMode(GL_TEXTURE);
			glPopMatrix();
			glMatrixMode(GL_PROJECTION);
			glPopMatrix();
			glMatrixMode(GL_MODELVIEW);
			glPopMatrix();
		}

		glPixelStorei(GL_PACK_ALIGNMENT, 4);
	}

	// Restore everything now
	glBindFramebufferOES(GL_FRAMEBUFFER_OES, prev_fbo);
	if (dxt_tex != 0) {
		glDeleteTextures(1, &dxt_tex);
	}
	if (color_tex != 0) {
		glDeleteTextures(1, &color_tex);
	}
	if (fbo != 0) {
		glDeleteFramebuffersOES(1, &fbo);
	}

	if (support_state_queries) {
		glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
		if (prev_scissor) {
			glEnable(GL_SCISSOR_TEST);
		}
		if (prev_depth_test) {
			glEnable(GL_DEPTH_TEST);
		}
		glDepthMask(prev_depth_mask);
		if (prev_cull) {
			glEnable(GL_CULL_FACE);
		}
		if (prev_blend) {
			glEnable(GL_BLEND);
		}
		if (prev_lighting) {
			glEnable(GL_LIGHTING);
		}
		if (prev_fog) {
			glEnable(GL_FOG);
		}
		if (prev_alpha_test) {
			glEnable(GL_ALPHA_TEST);
		}
		glColorMask(prev_color_mask[0], prev_color_mask[1], prev_color_mask[2], prev_color_mask[3]);
		if (!is_common_lite) {
			glClearColor(prev_clear_color[0], prev_clear_color[1], prev_clear_color[2], prev_clear_color[3]);
		}
		glBindTexture(GL_TEXTURE_2D, prev_tex_2d);
		if (prev_tex_2d_enabled) {
			glEnable(GL_TEXTURE_2D);
		} else {
			glDisable(GL_TEXTURE_2D);
		}
		if (support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, prev_vbo);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, prev_ibo);
		}
		if (max_texture_units > 1) {
			glActiveTexture(prev_active_tex);
			glClientActiveTexture(prev_client_active_tex);
		}
	} else {
		glBindTexture(GL_TEXTURE_2D, 0);
		glDisable(GL_TEXTURE_2D);
		if (support_vbo) {
			glBindBuffer(GL_ARRAY_BUFFER, 0);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		}
	}

	// Final flush
	_flush_gl_errors();
#endif // BIG_ENDIAN_ENABLED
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

	constexpr int DEFAULT_MAX_ELEMENTS_VERTICES = 65535;
	constexpr int DEFAULT_MAX_ELEMENTS_INDICIES = 131072;

	if (is_desktop_gl && gl_minor_version >= 2 && support_state_queries) {
		result = 0;
		glGetIntegerv(GL_MAX_ELEMENTS_VERTICES, &result);
		max_elements_vertices = (glGetError() == GL_NO_ERROR && result > 0) ? result : DEFAULT_MAX_ELEMENTS_VERTICES;

		_flush_gl_errors();
		result = 0;
		glGetIntegerv(GL_MAX_ELEMENTS_INDICES, &result);
		max_elements_indices = (glGetError() == GL_NO_ERROR && result > 0) ? result : DEFAULT_MAX_ELEMENTS_INDICIES;
	} else {
		// Safe (?) default values we hope...
		max_elements_vertices = DEFAULT_MAX_ELEMENTS_VERTICES;
		max_elements_indices = DEFAULT_MAX_ELEMENTS_INDICIES;
	}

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
	support_unpack_pack_swap_bytes = _probe_unpack_pack_swap_bytes();
	support_shadow = support_depth_texture && _probe_texture_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
	if (is_desktop_gl) {
		support_npot_repeat_mipmap = (parsed_major >= 2 || extensions.has("GL_ARB_texture_non_power_of_two")) && _probe_npot();
	} else {
		support_npot_repeat_mipmap = extensions.has("GL_OES_texture_npot") && _probe_npot();
	}
	support_mirrored_repeat = _probe_texture_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
	support_texture_border_clamp = is_desktop_gl && (
		extensions.has("GL_ARB_texture_border_clamp") ||
		extensions.has("GL_EXT_texture_border_clamp") ||
		extensions.has("GL_OES_texture_border_clamp")
	) && _probe_texture_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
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
	_probe_s3tc_endianness();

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

	max_renderable_elements = GLOBAL_GET("rendering/limits/opengl/max_renderable_elements");
	max_renderable_lights = GLOBAL_GET("rendering/limits/opengl/max_renderable_lights");
	max_lights_per_object = GLOBAL_GET("rendering/limits/opengl/max_lights_per_object");
	vram_budget_mb = GLOBAL_GET("rendering/limits/opengl/vram_budget_mb");
	max_frame_vertices = GLOBAL_GET("rendering/limits/opengl/max_frame_vertices");
	max_frame_primitives = GLOBAL_GET("rendering/limits/opengl/max_frame_primitives");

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

	String driver_name = OS::get_singleton()->get_current_rendering_driver_name();
	if (driver_name == "opengl1_angle" || driver_name == "opengl1_vincent") {
		polyfill_half2float = false;
	}
}

Config::~Config() {
	singleton = nullptr;
}

#endif // GLES1_ENABLED
