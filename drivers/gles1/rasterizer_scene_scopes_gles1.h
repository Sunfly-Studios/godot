/**************************************************************************/
/*  rasterizer_scene_scopes_gles1.h                                       */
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

#ifndef RASTERIZER_SCENE_SCOPES_GLES1_H
#define RASTERIZER_SCENE_SCOPES_GLES1_H

#ifdef GLES1_ENABLED

#include "core/math/vector2.h"
#include "drivers/gles_common/common_functions.h"
#include "drivers/gles_common/common_math.h"
#include "drivers/rasterizer_common/batch/rasterizer_batcher_enum.h"
#include "functions/function_router_gles1.h"
#include "storage/config.h"

// Standalone RAII GL state scopes and stateless vertex/projection helpers for RasterizerSceneGLES1.
namespace GLES1Scene {

// RAII like data structures to manage these matrix
// stacks a bit easier.
struct GLMatrixScope {
	bool active = false;
	GLenum mode = GL_INVALID_ENUM;
	_FORCE_INLINE_ GLMatrixScope(GLenum p_mode, bool p_active = true) {
		active = p_active;
		if (!active) {
			return;
		}
		mode = p_mode;
		glMatrixMode(mode);
		glPushMatrix();
		GL_CHECK_ERROR("GLES1::GLMatrixScope::GLMatrixScope: glPushMatrix");
	}
	_FORCE_INLINE_ ~GLMatrixScope() {
		if (!active) {
			return;
		}
		glMatrixMode(mode);
		glPopMatrix();
		GL_CHECK_ERROR("GLES1::GLMatrixScope::~GLMatrixScope: glPopMatrix");
	}
};

struct GLProjectiveTextureScope {
	bool active = false;
	GLenum texture_unit = GL_INVALID_ENUM;
	_FORCE_INLINE_ GLProjectiveTextureScope(bool p_active, GLenum p_texture_unit) {
		active = p_active;
		if (!active) {
			return;
		}
		texture_unit = p_texture_unit;
		glActiveTexture(texture_unit);
		glClientActiveTexture(texture_unit);
		glEnable(GL_TEXTURE_2D);

		glMatrixMode(GL_TEXTURE);
		glPushMatrix();
	}
	_FORCE_INLINE_ ~GLProjectiveTextureScope() {
		if (!active) {
			return;
		}
		glActiveTexture(texture_unit);
		glClientActiveTexture(texture_unit);

		if (GLES1_CONFIG->support_shadow) {
			GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
		}

		glMatrixMode(GL_TEXTURE);
		glPopMatrix();

		glBindTexture(GL_TEXTURE_2D, 0);
		glDisable(GL_TEXTURE_2D);

		glMatrixMode(GL_MODELVIEW);
		glActiveTexture(GL_TEXTURE0);
		glClientActiveTexture(GL_TEXTURE0);
	}
};

struct GLClipPlaneScope {
	bool active = false;
	_FORCE_INLINE_ GLClipPlaneScope(bool p_active, const GLfloat *p_near, const GLfloat *p_far) {
		if (p_active) {
			enable(p_near, p_far);
		}
	}
	_FORCE_INLINE_ void enable(const GLfloat *p_near, const GLfloat *p_far) {
		active = true;
		glEnable(GL_CLIP_PLANE0);
		glEnable(GL_CLIP_PLANE1);

		GLES1::Router::clip_plane(GL_CLIP_PLANE0, p_near);
		GLES1::Router::clip_plane(GL_CLIP_PLANE1, p_far);
	}
	_FORCE_INLINE_ ~GLClipPlaneScope() {
		if (active) {
			glDisable(GL_CLIP_PLANE0);
			glDisable(GL_CLIP_PLANE1);
		}
	}
};

struct GLOmniClipPlaneScope {
	bool active = false;
	_FORCE_INLINE_ GLOmniClipPlaneScope(bool p_active, const GLfloat p_planes[4][4]) {
		if (p_active && GLES1_CONFIG->support_clip_planes && GLES1_CONFIG->max_clip_planes >= 4) {
			enable(p_planes);
		}
	}
	_FORCE_INLINE_ void enable(const GLfloat p_planes[4][4]) {
		active = true;
		for (int i = 0; i < 4; i++) {
			glEnable(GL_CLIP_PLANE0 + i);
			GLES1::Router::clip_plane(GL_CLIP_PLANE0 + i, p_planes[i]);
		}
		GL_CHECK_ERROR("GLES1::GLOmniClipPlaneScope::enable: glClipPlanef");
	}
	_FORCE_INLINE_ ~GLOmniClipPlaneScope() {
		if (active) {
			for (int i = 0; i < 4; i++) {
				glDisable(GL_CLIP_PLANE0 + i);
			}
			GL_CHECK_ERROR("GLES1::GLOmniClipPlaneScope::~GLOmniClipPlaneScope: glDisable");
		}
	}
};

struct GLMatrixPaletteScope {
	bool active = false;
	bool *state_flag = nullptr;
	_FORCE_INLINE_ GLMatrixPaletteScope(bool p_enable, bool *p_state_flag) {
		state_flag = p_state_flag;
		if (p_enable && GLES1_CONFIG->support_matrix_palette) {
			active = true;
			if (state_flag) {
				*state_flag = true;
			}
			glEnable(GL_MATRIX_PALETTE_OES);
			glEnableClientState(GL_MATRIX_INDEX_ARRAY_OES);
			glEnableClientState(GL_WEIGHT_ARRAY_OES);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::GLMatrixPaletteScope: enable");
		}
	}
	_FORCE_INLINE_ ~GLMatrixPaletteScope() {
		if (active) {
			if (state_flag) {
				*state_flag = false;
			}
			glMatrixMode(GL_MODELVIEW);
			glDisable(GL_MATRIX_PALETTE_OES);
			glDisableClientState(GL_MATRIX_INDEX_ARRAY_OES);
			glDisableClientState(GL_WEIGHT_ARRAY_OES);
			GL_CHECK_ERROR("GLES1::RasterizerSceneGLES1::GLMatrixPaletteScope: disable");
		}
	}
};

enum GLClientStateFlags {
	GL_CLIENT_STATE_VERTEX = 1 << 0,
	GL_CLIENT_STATE_COLOR = 1 << 1,
	GL_CLIENT_STATE_NORMAL = 1 << 2,
	GL_CLIENT_STATE_TEXCOORD = 1 << 3,
};

// Synchronizes core vertex/color/normal/texcoord client array enable bits on the active client texture unit.
_FORCE_INLINE_ void _gl_set_client_states(uint32_t p_flags) {
	if (p_flags & GL_CLIENT_STATE_VERTEX) {
		glEnableClientState(GL_VERTEX_ARRAY);
	} else {
		glDisableClientState(GL_VERTEX_ARRAY);
	}

	if (p_flags & GL_CLIENT_STATE_COLOR) {
		glEnableClientState(GL_COLOR_ARRAY);
	} else {
		glDisableClientState(GL_COLOR_ARRAY);
	}

	if (p_flags & GL_CLIENT_STATE_NORMAL) {
		glEnableClientState(GL_NORMAL_ARRAY);
	} else {
		glDisableClientState(GL_NORMAL_ARRAY);
	}

	if (p_flags & GL_CLIENT_STATE_TEXCOORD) {
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	} else {
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	}
}

// Scrubs texture units from p_from_tu to max_texture_units - 1, resetting bindings,
// optional texture environment/combiner scales, and optional client texcoord arrays.
_FORCE_INLINE_ void _gl_scrub_texture_units(int p_from_tu, bool p_reset_env, bool p_disable_client_arrays) {
	const int max_tu = GLES1_CONFIG->max_texture_units;
	const int start_tu = MAX(0, p_from_tu);
	for (int i = start_tu; i < max_tu; i++) {
		if (max_tu > 1) {
			glActiveTexture(GL_TEXTURE0 + i);
			if (p_disable_client_arrays) {
				glClientActiveTexture(GL_TEXTURE0 + i);
			}
		}
		if (p_reset_env) {
			GLES1::Router::tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
			if (GLES1_CONFIG->support_texture_env_combine) {
				// Reset combiner scaling factors so high-energy light passes
				// cannot leak into subsequent draws.
				GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
				GLES1::Router::tex_envf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, 1.0f);
			}
		}
		glDisable(GL_TEXTURE_2D);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (GLES1_CONFIG->support_cubemap) {
			glDisable(GL_TEXTURE_CUBE_MAP);
			glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		}
		if (p_disable_client_arrays) {
			glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		}
	}
	if (max_tu > 1) {
		glActiveTexture(GL_TEXTURE0);
		if (p_disable_client_arrays) {
			glClientActiveTexture(GL_TEXTURE0);
		}
	}
	GL_CHECK_ERROR("GLES1::GLES1Scene::_gl_scrub_texture_units: scrub");
}

// Configures nearest-neighbor, edge-clamped sampling for UV2 bake render targets.
_FORCE_INLINE_ void _gl_setup_bake_uv2_tex_params() {
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	GLES1::Router::tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

_FORCE_INLINE_ void _gl_setup_uv2_projection(const Vector2 &p_uv_offset) {
	// gl_Position = vec4((uv2_attrib.xy + uv_offset) * 2.0 - 1.0, 0.0, 1.0)
	// Since in PASS_MODE_MATERIAL the vertex array is fed UV2 (z = 0),
	// an orthographic projection with scale (2, 2, 1) and translation
	// (2 * offset.x - 1, 2 * offset.y - 1, 0) maps [0, 1] UVs to [-1, 1] NDC.
	const float m[16] = {
		2.0f, 0.0f, 0.0f, 0.0f,
		0.0f, 2.0f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		static_cast<float>((p_uv_offset.x * 2.0f) - 1.0f), static_cast<float>((p_uv_offset.y * 2.0f) - 1.0f), 0.0f, 1.0f
	};
	glMatrixMode(GL_PROJECTION);
	GLES1::Router::load_matrix(m);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
}

// Converts staged floating-point 3D batch vertex attributes in-place to 16.16 GLfixed for Common-Lite profiles.
_FORCE_INLINE_ void _gl_convert_3d_batch_verts_to_fixed(uint8_t *p_base, uint32_t p_vert_count, uint32_t p_stride, BatcherEnums::FVF p_fvf, size_t p_pos_ofs, size_t p_uv_ofs, size_t p_uv2_ofs, size_t p_weight_ofs, bool p_has_uv, bool p_has_uv2, bool p_has_weight) {
	for (uint32_t i = 0; i < p_vert_count; i++) {
		uint8_t *v = p_base + (i * p_stride);
		uint8_t *pos_p = v + p_pos_ofs;
		unaligned_write<GLES1::GLfixed_t>(pos_p + 0, _gl_float_to_fixed16(unaligned_read<float>(pos_p + 0)));
		unaligned_write<GLES1::GLfixed_t>(pos_p + 4, _gl_float_to_fixed16(unaligned_read<float>(pos_p + 4)));
		unaligned_write<GLES1::GLfixed_t>(pos_p + 8, _gl_float_to_fixed16(unaligned_read<float>(pos_p + 8)));

		if (p_has_uv) {
			uint8_t *uv_p = v + p_uv_ofs;
			unaligned_write<GLES1::GLfixed_t>(uv_p + 0, _gl_float_to_fixed16(unaligned_read<float>(uv_p + 0)));
			unaligned_write<GLES1::GLfixed_t>(uv_p + 4, _gl_float_to_fixed16(unaligned_read<float>(uv_p + 4)));
		}

		if (p_has_uv2) {
			uint8_t *uv2_p = v + p_uv2_ofs;
			unaligned_write<GLES1::GLfixed_t>(uv2_p + 0, _gl_float_to_fixed16(unaligned_read<float>(uv2_p + 0)));
			unaligned_write<GLES1::GLfixed_t>(uv2_p + 4, _gl_float_to_fixed16(unaligned_read<float>(uv2_p + 4)));
		}

		if (p_has_weight) {
			uint8_t *w_p = v + p_weight_ofs;
			unaligned_write<GLES1::GLfixed_t>(w_p + 0, _gl_float_to_fixed16(unaligned_read<float>(w_p + 0)));
		}
	}
}

} // namespace GLES1Scene

#endif // GLES1_ENABLED

#endif // RASTERIZER_SCENE_SCOPES_GLES1_H
