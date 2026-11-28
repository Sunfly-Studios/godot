/**************************************************************************/
/*  directional_sun_material_2d.cpp                                       */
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

#include "core/math/color.h"
#include "core/math/math_funcs.h"
#include "core/object/object.h"
#include "core/templates/vector.h"

#include "directional_sun_material_2d.h"

#include "drivers/gles1/storage/config.h"
#include "drivers/gles_common/common_defines.h"
#include "drivers/gles_common/error_macros.h"

namespace GLES1 {

bool DirectionalSunMaterialProcessor::detect_shader(const String &p_code) {
	if (p_code.find("// 3D editor Preview Sun direction shader.") != -1) {
		return true;
	}
	if (p_code.find("uniform vec3 sun_direction;") != -1 && p_code.find("uniform vec3 sun_color;") != -1) {
		return true;
	}
	return false;
}

void DirectionalSunMaterialProcessor::update_state(DirectionalSunMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters) {
	if (p_parameters.has("sun_direction")) {
		r_state.sun_direction = p_parameters["sun_direction"];
	} else {
		r_state.sun_direction = Vector3(0.0f, 0.0f, 1.0f);
	}

	if (p_parameters.has("sun_color")) {
		const Variant &col_var = p_parameters["sun_color"];
		if (col_var.get_type() == Variant::COLOR) {
			Color c = col_var;
			r_state.sun_color = Vector3(c.r, c.g, c.b);
		} else {
			r_state.sun_color = col_var;
		}
	} else {
		r_state.sun_color = Vector3(1.0f, 1.0f, 1.0f);
	}
}

void DirectionalSunMaterialProcessor::_generate_texture(DirectionalSunMaterialState &r_state) {
	constexpr int TEX_SIZE = 256;
	const int size = (GLES1_CONFIG->max_texture_size > 0) ? MIN(TEX_SIZE, (int)GLES1_CONFIG->max_texture_size) : TEX_SIZE;
	ERR_FAIL_COND(size <= 0);

	Vector<uint8_t> pixels;
	pixels.resize(size * size * 4);
	uint8_t *ptr = pixels.ptrw();
	ERR_FAIL_NULL(ptr);

	const float inv_size = 1.0f / static_cast<float>(size);
	const float sx = static_cast<float>(r_state.sun_direction.x);
	const float sy = static_cast<float>(r_state.sun_direction.y);
	const float sz = static_cast<float>(r_state.sun_direction.z);

	// Replicate the shader math manually.
	for (int iy = 0; iy < size; iy++) {
		const float uv_y = (static_cast<float>(iy) + 0.5f) * inv_size;
		const float ny = uv_y * 2.0f - 1.0f;
		const float ny_sq = ny * ny;

		for (int ix = 0; ix < size; ix++) {
			const float uv_x = (static_cast<float>(ix) + 0.5f) * inv_size;
			const float nx = uv_x * 2.0f - 1.0f;
			const float len_sq = nx * nx + ny_sq;
			const float nz = Math::sqrt(MAX(0.0f, 1.0f - len_sq));

			const float ndotl = CLAMP(nx * sx + ny * sy + nz * sz, 0.0f, 1.0f);
			const float len = Math::sqrt(len_sq);
			const float t = CLAMP((len - 0.99f) / (1.0f - 0.99f), 0.0f, 1.0f);
			const float alpha = 1.0f - (t * t * (3.0f - 2.0f * t));

			const uint8_t shade = static_cast<uint8_t>(CLAMP(ndotl * 255.0f + 0.5f, 0.0f, 255.0f));
			const int idx = (iy * size + ix) * 4;
			ptr[idx + 0] = shade;
			ptr[idx + 1] = shade;
			ptr[idx + 2] = shade;
			ptr[idx + 3] = static_cast<uint8_t>(CLAMP(alpha * 255.0f + 0.5f, 0.0f, 255.0f));
		}
	}

	const uint32_t current_gen = GLES1_CONFIG->context_generation;
	bool is_new = false;

	if (r_state.tex_id != 0 && r_state.context_generation != current_gen) {
		r_state.tex_id = 0;
	}

	if (r_state.tex_id == 0) {
		glGenTextures(1, &r_state.tex_id);
		GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::_generate_texture: glGenTextures");
		r_state.context_generation = current_gen;
		is_new = true;
	}

	ERR_FAIL_COND(r_state.tex_id == 0);

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glBindTexture(GL_TEXTURE_2D, r_state.tex_id);
	GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::_generate_texture: glBindTexture");

	if (is_new) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
		GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::_generate_texture: glTexImage2D");
	} else {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, ptr);
		GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::_generate_texture: glTexSubImage2D");
	}
}

void DirectionalSunMaterialProcessor::bind_state(DirectionalSunMaterialState &r_state) {
	const bool needs_bake = (
		!r_state.baked ||
		r_state.tex_id == 0 ||
		r_state.context_generation != GLES1_CONFIG->context_generation ||
		!r_state.baked_sun_direction.is_equal_approx(r_state.sun_direction)
	);

	if (needs_bake) {
		_generate_texture(r_state);
		r_state.baked_sun_direction = r_state.sun_direction;
		r_state.baked = true;
	}

	if (GLES1_CONFIG->max_texture_units > 1) {
		glActiveTexture(GL_TEXTURE0);
	}
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, r_state.tex_id);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::bind_state: glBindTexture");

	glColor4f(
		CLAMP(static_cast<float>(r_state.sun_color.x), 0.0f, 1.0f),
		CLAMP(static_cast<float>(r_state.sun_color.y), 0.0f, 1.0f),
		CLAMP(static_cast<float>(r_state.sun_color.z), 0.0f, 1.0f),
		1.0f
	);
	GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::bind_state: glColor4f");
}

void DirectionalSunMaterialProcessor::free_state(DirectionalSunMaterialState &r_state) {
	if (r_state.tex_id != 0) {
		if (r_state.context_generation == GLES1_CONFIG->context_generation) {
			glDeleteTextures(1, &r_state.tex_id);
			GL_CHECK_ERROR("GLES1::DirectionalSunMaterialProcessor::free_state: glDeleteTextures");
		}
		r_state.tex_id = 0;
		r_state.baked = false;
	}
}

} // namespace GLES1

#endif // GLES1_ENABLED
