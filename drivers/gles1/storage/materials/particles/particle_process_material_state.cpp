/**************************************************************************/
/*  particle_process_material_state.cpp                                   */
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

#include "particle_process_material_state.h"

#include "drivers/gles1/storage/texture_storage.h"

namespace GLES1 {

// Helpers
static _FORCE_INLINE_ float _get_param_float(const HashMap<StringName, Variant> &p_parameters, const StringName &p_name, float p_default) {
	const Variant *v = p_parameters.getptr(p_name);
	if (v && (v->get_type() == Variant::FLOAT || v->get_type() == Variant::INT)) {
		return static_cast<float>(*v);
	}
	return p_default;
}

static _FORCE_INLINE_ Vector3 _get_param_vec3(const HashMap<StringName, Variant> &p_parameters, const StringName &p_name, const Vector3 &p_default) {
	const Variant *v = p_parameters.getptr(p_name);
	if (v && v->get_type() == Variant::VECTOR3) {
		return *v;
	}
	return p_default;
}

static _FORCE_INLINE_ RID _get_param_rid(const HashMap<StringName, Variant> &p_parameters, const StringName &p_name) {
	const Variant *v = p_parameters.getptr(p_name);
	if (v && v->get_type() == Variant::RID) {
		return *v;
	}
	return RID();
}

void ParticleProcessMaterialProcessor::update_state(ParticleProcessMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters) {
	// Direction & spread
	r_state.direction = _get_param_vec3(p_parameters, "direction", Vector3(1.0f, 0.0f, 0.0f));
	r_state.spread = _get_param_float(p_parameters, "spread", 45.0f);
	r_state.flatness = _get_param_float(p_parameters, "flatness", 0.0f);

	// Kinematics & forces
	r_state.gravity = _get_param_vec3(p_parameters, "gravity", Vector3(0.0f, -9.8f, 0.0f));
	r_state.initial_linear_velocity_min = _get_param_float(p_parameters, "initial_linear_velocity_min", 0.0f);
	r_state.initial_linear_velocity_max = _get_param_float(p_parameters, "initial_linear_velocity_max", 0.0f);
	r_state.angular_velocity_min = _get_param_float(p_parameters, "angular_velocity_min", 0.0f);
	r_state.angular_velocity_max = _get_param_float(p_parameters, "angular_velocity_max", 0.0f);
	r_state.damping_min = _get_param_float(p_parameters, "damping_min", 0.0f);
	r_state.damping_max = _get_param_float(p_parameters, "damping_max", 0.0f);

	// Scale & lifetime
	r_state.scale_min = _get_param_float(p_parameters, "scale_min", 1.0f);
	r_state.scale_max = _get_param_float(p_parameters, "scale_max", 1.0f);
	r_state.lifetime_randomness = _get_param_float(p_parameters, "lifetime_randomness", 0.0f);

	// Emission shape parameters
	r_state.emission_sphere_radius = _get_param_float(p_parameters, "emission_sphere_radius", 1.0f);
	r_state.emission_box_extents = _get_param_vec3(p_parameters, "emission_box_extents", Vector3(1.0f, 1.0f, 1.0f));
	r_state.emission_ring_axis = _get_param_vec3(p_parameters, "emission_ring_axis", Vector3(0.0f, 0.0f, 1.0f));
	r_state.emission_ring_height = _get_param_float(p_parameters, "emission_ring_height", 1.0f);
	r_state.emission_ring_radius = _get_param_float(p_parameters, "emission_ring_radius", 1.0f);
	r_state.emission_ring_inner_radius = _get_param_float(p_parameters, "emission_ring_inner_radius", 0.0f);

	// Base color
	const Variant *col_v = p_parameters.getptr("color_value");
	if (col_v && col_v->get_type() == Variant::COLOR) {
		r_state.color_value = *col_v;
	} else {
		r_state.color_value = Color(1.0f, 1.0f, 1.0f, 1.0f);
	}

	// Curve & ramp texture RIDs
	r_state.color_ramp_tex = _get_param_rid(p_parameters, "color_ramp");
	r_state.color_initial_ramp_tex = _get_param_rid(p_parameters, "color_initial_ramp");
	r_state.scale_curve_tex = _get_param_rid(p_parameters, "scale_texture");
	if (!r_state.scale_curve_tex.is_valid()) {
		r_state.scale_curve_tex = _get_param_rid(p_parameters, "scale_curve");
	}
	r_state.alpha_curve_tex = _get_param_rid(p_parameters, "alpha_curve");
}

Color ParticleProcessMaterialProcessor::sample_color_ramp(RID p_texture_rid, float p_t) {
	if (!p_texture_rid.is_valid()) {
		return Color(1.0f, 1.0f, 1.0f, 1.0f);
	}

	TextureStorage *tex_storage = TextureStorage::get_singleton();
	if (!tex_storage) {
		return Color(1.0f, 1.0f, 1.0f, 1.0f);
	}

	// Sample directly from the CPU image cache
	Texture *tex = tex_storage->get_texture(p_texture_rid);
	if (!tex || tex->image_cache_2d.is_null() || tex->image_cache_2d->is_empty()) {
		return Color(1.0f, 1.0f, 1.0f, 1.0f);
	}

	const Ref<Image> &img = tex->image_cache_2d;
	const int w = img->get_width();
	if (w <= 0 || img->get_height() <= 0) {
		return Color(1.0f, 1.0f, 1.0f, 1.0f);
	}

	const float t = CLAMP(p_t, 0.0f, 1.0f);
	const float fx = t * static_cast<float>(w - 1);
	const int x0 = CLAMP(static_cast<int>(fx), 0, w - 1);
	const int x1 = MIN(x0 + 1, w - 1);
	const float frac = fx - static_cast<float>(x0);

	const Color c0 = img->get_pixel(x0, 0);
	const Color c1 = img->get_pixel(x1, 0);
	return c0.lerp(c1, frac);
}

float ParticleProcessMaterialProcessor::sample_curve(RID p_texture_rid, float p_t, float p_default) {
	if (!p_texture_rid.is_valid()) {
		return p_default;
	}

	TextureStorage *tex_storage = TextureStorage::get_singleton();
	if (!tex_storage) {
		return p_default;
	}

	// Sample directly from the CPU image cache
	Texture *tex = tex_storage->get_texture(p_texture_rid);
	if (!tex || tex->image_cache_2d.is_null() || tex->image_cache_2d->is_empty()) {
		return p_default;
	}

	const Ref<Image> &img = tex->image_cache_2d;
	const int w = img->get_width();
	if (w <= 0 || img->get_height() <= 0) {
		return p_default;
	}

	const float t = CLAMP(p_t, 0.0f, 1.0f);
	const float fx = t * static_cast<float>(w - 1);
	const int x0 = CLAMP(static_cast<int>(fx), 0, w - 1);
	const int x1 = MIN(x0 + 1, w - 1);
	const float frac = fx - static_cast<float>(x0);

	const float v0 = img->get_pixel(x0, 0).r;
	const float v1 = img->get_pixel(x1, 0).r;
	return Math::lerp(v0, v1, frac);
}

} // namespace GLES1

#endif // GLES1_ENABLED
