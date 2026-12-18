/**************************************************************************/
/*  panorama_sky_material.cpp                                             */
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

#include "panorama_sky_material.h"

#include "drivers/gles1/storage/texture_storage.h"

namespace GLES1 {

bool PanoramaSkyMaterialProcessor::detect_shader(const String &p_code, bool &r_filter_linear) {
	r_filter_linear = true;
	if (p_code.is_empty()) {
		return false;
	}

	// Match PanoramaSkyMaterial's generated shader signature.
	const bool is_panorama = (
		p_code.find("source_panorama") != -1 &&
		p_code.find("SKY_COORDS") != -1
	);
	if (!is_panorama) {
		return false;
	}

	if (p_code.find("filter_nearest") != -1) {
		r_filter_linear = false;
	} else {
		r_filter_linear = true;
	}

	return true;
}

void PanoramaSkyMaterialProcessor::update_state(PanoramaSkyMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters, bool p_filter_linear) {
	r_state.filter_linear = p_filter_linear;

	// Fetch the panorama texture RID if assigned.
	const Variant *tex_v = p_parameters.getptr("source_panorama");
	if (tex_v && tex_v->get_type() == Variant::RID) {
		r_state.panorama_tex = *tex_v;
	} else {
		r_state.panorama_tex = RID();
	}

	// Fetch the exposure multiplier (defaults to 1.0).
	const Variant *exp_v = p_parameters.getptr("exposure");
	if (exp_v && (exp_v->get_type() == Variant::FLOAT || exp_v->get_type() == Variant::INT)) {
		r_state.exposure = MAX(0.0f, static_cast<float>(*exp_v));
	} else {
		r_state.exposure = 1.0f;
	}
}

void PanoramaSkyMaterialProcessor::compute_hemisphere_ambient(RID p_texture_rid, float p_exposure, Color &r_ambient, Color &r_sky_top, Color &r_ground_bottom) {
	// Default to black when no panorama texture is bound matching black.
	r_ambient = Color(0.0f, 0.0f, 0.0f, 1.0f);
	r_sky_top = Color(0.0f, 0.0f, 0.0f, 1.0f);
	r_ground_bottom = Color(0.0f, 0.0f, 0.0f, 1.0f);

	if (!p_texture_rid.is_valid()) {
		return;
	}

	TextureStorage *tex_storage = TextureStorage::get_singleton();
	if (!tex_storage) {
		return;
	}

	Texture *tex = tex_storage->get_texture(p_texture_rid);
	if (!tex || tex->image_cache_2d.is_null() || tex->image_cache_2d->is_empty()) {
		return;
	}

	const Ref<Image> &img = tex->image_cache_2d;
	const int w = img->get_width();
	const int h = img->get_height();
	if (w <= 0 || h <= 0) {
		return;
	}

	// Sample a coarse 16x8 equirectangular grid on CPU to derive upper/lower hemisphere averages.
	constexpr int SAMPLE_COLS = 16;
	constexpr int SAMPLE_ROWS = 8;

	Color top_accum(0.0f, 0.0f, 0.0f, 0.0f);
	Color bottom_accum(0.0f, 0.0f, 0.0f, 0.0f);
	int top_count = 0;
	int bottom_count = 0;

	for (int sy = 0; sy < SAMPLE_ROWS; sy++) {
		const int py = CLAMP(static_cast<int>(((static_cast<float>(sy) + 0.5f) / static_cast<float>(SAMPLE_ROWS)) * static_cast<float>(h)), 0, h - 1);
		const bool is_upper = (sy < (SAMPLE_ROWS / 2));

		for (int sx = 0; sx < SAMPLE_COLS; sx++) {
			const int px = CLAMP(static_cast<int>(((static_cast<float>(sx) + 0.5f) / static_cast<float>(SAMPLE_COLS)) * static_cast<float>(w)), 0, w - 1);
			const Color c = img->get_pixel(px, py);

			if (is_upper) {
				top_accum.r += c.r;
				top_accum.g += c.g;
				top_accum.b += c.b;
				top_count++;
			} else {
				bottom_accum.r += c.r;
				bottom_accum.g += c.g;
				bottom_accum.b += c.b;
				bottom_count++;
			}
		}
	}

	if (top_count > 0) {
		const float inv_top = p_exposure / static_cast<float>(top_count);
		r_sky_top = Color(top_accum.r * inv_top, top_accum.g * inv_top, top_accum.b * inv_top, 1.0f);
	}
	if (bottom_count > 0) {
		const float inv_bot = p_exposure / static_cast<float>(bottom_count);
		r_ground_bottom = Color(bottom_accum.r * inv_bot, bottom_accum.g * inv_bot, bottom_accum.b * inv_bot, 1.0f);
	}
	r_ambient = Color(
		(r_sky_top.r + r_ground_bottom.r) * 0.5f,
		(r_sky_top.g + r_ground_bottom.g) * 0.5f,
		(r_sky_top.b + r_ground_bottom.b) * 0.5f,
		1.0f
	);
}

} // namespace GLES1

#endif // GLES1_ENABLED
