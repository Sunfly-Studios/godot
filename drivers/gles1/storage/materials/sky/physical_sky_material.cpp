/**************************************************************************/
/*  physical_sky_material.cpp                                             */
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

#include "physical_sky_material.h"

#include "drivers/gles1/storage/texture_storage.h"

namespace GLES1 {

// Parameter extraction helpers.
static _FORCE_INLINE_ float _get_sky_param_float(const HashMap<StringName, Variant> &p_parameters, const StringName &p_name, float p_default) {
	const Variant *v = p_parameters.getptr(p_name);
	if (v && (v->get_type() == Variant::FLOAT || v->get_type() == Variant::INT)) {
		return static_cast<float>(*v);
	}
	return p_default;
}

static _FORCE_INLINE_ Color _get_sky_param_color(const HashMap<StringName, Variant> &p_parameters, const StringName &p_name, const Color &p_default) {
	const Variant *v = p_parameters.getptr(p_name);
	if (v && v->get_type() == Variant::COLOR) {
		return *v;
	}
	return p_default;
}

static _FORCE_INLINE_ RID _get_sky_param_rid(const HashMap<StringName, Variant> &p_parameters, const StringName &p_name) {
	const Variant *v = p_parameters.getptr(p_name);
	if (v && v->get_type() == Variant::RID) {
		return *v;
	}
	return RID();
}

// Henyey-Greenstein phase function matching the sky material.
static _FORCE_INLINE_ float _henyey_greenstein(float p_cos_theta, float p_g) {
	constexpr float K = 0.0795774715459f;
	const float g2 = p_g * p_g;
	const float denom = MAX(1.0f + g2 - 2.0f * p_g * p_cos_theta, 1e-6f);
	return K * (1.0f - g2) / Math::pow(denom, 1.5f);
}

// Samples the optional night sky texture using equirectangular SKY_COORDS.
static _FORCE_INLINE_ Color _sample_night_sky_equirect(const Ref<Image> &p_img, const Vector3 &p_eyedir) {
	if (p_img.is_null() || p_img->is_empty()) {
		return Color(0.0f, 0.0f, 0.0f, 1.0f);
	}

	const int w = p_img->get_width();
	const int h = p_img->get_height();
	if (w <= 0 || h <= 0) {
		return Color(0.0f, 0.0f, 0.0f, 1.0f);
	}

	float u = Math::atan2(p_eyedir.x, -p_eyedir.z);
	if (u < 0.0f) {
		u += static_cast<float>(Math_TAU);
	}
	u /= static_cast<float>(Math_TAU);
	const float v = Math::acos(CLAMP(p_eyedir.y, -1.0f, 1.0f)) / static_cast<float>(Math_PI);

	const int px = CLAMP(static_cast<int>(u * static_cast<float>(w)), 0, w - 1);
	const int py = CLAMP(static_cast<int>(v * static_cast<float>(h)), 0, h - 1);
	return p_img->get_pixel(px, py);
}

bool PhysicalSkyMaterialProcessor::detect_shader(const String &p_code) {
	if (p_code.is_empty()) {
		return false;
	}

	// Match PhysicalSkyMaterial's generated shader signature.
	return (
		p_code.find("rayleigh_zenith_size") != -1 &&
		p_code.find("mie_zenith_size") != -1 &&
		p_code.find("henyey_greenstein") != -1
	);
}

void PhysicalSkyMaterialProcessor::update_state(PhysicalSkyMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters) {
	r_state.rayleigh = _get_sky_param_float(p_parameters, "rayleigh", 2.0f);
	r_state.rayleigh_color = _get_sky_param_color(p_parameters, "rayleigh_color", Color(0.3f, 0.405f, 0.6f, 1.0f));
	r_state.mie = _get_sky_param_float(p_parameters, "mie", 0.005f);
	r_state.mie_eccentricity = _get_sky_param_float(p_parameters, "mie_eccentricity", 0.8f);
	r_state.mie_color = _get_sky_param_color(p_parameters, "mie_color", Color(0.69f, 0.729f, 0.812f, 1.0f));
	r_state.turbidity = _get_sky_param_float(p_parameters, "turbidity", 10.0f);
	r_state.sun_disk_scale = _get_sky_param_float(p_parameters, "sun_disk_scale", 1.0f);
	r_state.ground_color = _get_sky_param_color(p_parameters, "ground_color", Color(0.1f, 0.07f, 0.034f, 1.0f));
	r_state.exposure = MAX(0.0f, _get_sky_param_float(p_parameters, "exposure", 1.0f));
	r_state.night_sky_tex = _get_sky_param_rid(p_parameters, "night_sky");
}

Ref<Image> PhysicalSkyMaterialProcessor::get_night_sky_image(RID p_texture_rid) {
	if (!p_texture_rid.is_valid()) {
		return Ref<Image>();
	}

	TextureStorage *tex_storage = TextureStorage::get_singleton();
	if (!tex_storage) {
		return Ref<Image>();
	}

	Texture *tex = tex_storage->get_texture(p_texture_rid);
	if (!tex || tex->image_cache_2d.is_null() || tex->image_cache_2d->is_empty()) {
		return Ref<Image>();
	}

	return tex->image_cache_2d;
}

Color PhysicalSkyMaterialProcessor::evaluate_direction(
	const PhysicalSkyMaterialState &p_state,
	const Vector3 &p_eyedir,
	bool p_light0_enabled,
	const Vector3 &p_light0_dir,
	const Color &p_light0_color,
	float p_light0_energy,
	float p_light0_size,
	const Ref<Image> &p_night_sky_img
) {
	if (!p_light0_enabled) {
		// No sun active. Display the night sky scaled by exposure
		const Color night = _sample_night_sky_equirect(p_night_sky_img, p_eyedir);
		return Color(night.r * p_state.exposure, night.g * p_state.exposure, night.b * p_state.exposure, 1.0f);
	}

	constexpr float RAYLEIGH_ZENITH_SIZE = 8.4e3f;
	constexpr float MIE_ZENITH_SIZE = 1.25e3f;

	Vector3 light_dir = p_light0_dir;
	if (light_dir.length_squared() > 1e-8f) {
		light_dir.normalize();
	} else {
		light_dir = Vector3(0.0f, 1.0f, 0.0f);
	}

	const float zenith_angle = CLAMP(light_dir.y, -1.0f, 1.0f);
	const float sun_energy = MAX(0.0f, 1.0f - Math::exp(-((static_cast<float>(Math_PI) * 0.5f) - Math::acos(zenith_angle)))) * p_light0_energy;
	const float sun_fade = 1.0f - CLAMP(1.0f - Math::exp(p_light0_dir.y), 0.0f, 1.0f);

	// Rayleigh and Mie scattering coefficients
	const float rayleigh_coeff = p_state.rayleigh - (1.0f * (1.0f - sun_fade));
	const Vector3 rayleigh_beta(
		rayleigh_coeff * p_state.rayleigh_color.r * 0.0001f,
		rayleigh_coeff * p_state.rayleigh_color.g * 0.0001f,
		rayleigh_coeff * p_state.rayleigh_color.b * 0.0001f
	);
	const Vector3 mie_beta(
		p_state.turbidity * p_state.mie * p_state.mie_color.r * 0.000434f,
		p_state.turbidity * p_state.mie * p_state.mie_color.g * 0.000434f,
		p_state.turbidity * p_state.mie * p_state.mie_color.b * 0.000434f
	);

	// Optical length
	const float zenith = Math::acos(MAX(0.0f, CLAMP(p_eyedir.y, -1.0f, 1.0f)));
	const float optical_denom = Math::cos(zenith) + 0.15f * Math::pow(MAX(93.885f - Math::rad_to_deg(zenith), 1e-4f), -1.253f);
	const float optical_mass = 1.0f / MAX(optical_denom, 1e-4f);
	const float rayleigh_scatter = RAYLEIGH_ZENITH_SIZE * optical_mass;
	const float mie_scatter = MIE_ZENITH_SIZE * optical_mass;

	// Atmospheric extinction
	const Vector3 extinction(
		Math::exp(-(rayleigh_beta.x * rayleigh_scatter + mie_beta.x * mie_scatter)),
		Math::exp(-(rayleigh_beta.y * rayleigh_scatter + mie_beta.y * mie_scatter)),
		Math::exp(-(rayleigh_beta.z * rayleigh_scatter + mie_beta.z * mie_scatter))
	);

	// In-scattering phase functions
	const float cos_theta = CLAMP(p_eyedir.dot(light_dir), -1.0f, 1.0f);
	const float rayleigh_phase = (3.0f / (16.0f * static_cast<float>(Math_PI))) * (1.0f + Math::pow(cos_theta * 0.5f + 0.5f, 2.0f));
	const float mie_phase = _henyey_greenstein(cos_theta, p_state.mie_eccentricity);

	const Vector3 beta_r_theta = rayleigh_beta * rayleigh_phase;
	const Vector3 beta_m_theta = mie_beta * mie_phase;
	const Vector3 beta_sum(
		MAX(rayleigh_beta.x + mie_beta.x, 1e-8f),
		MAX(rayleigh_beta.y + mie_beta.y, 1e-8f),
		MAX(rayleigh_beta.z + mie_beta.z, 1e-8f)
	);

	Vector3 lin(
		Math::pow(MAX(0.0f, sun_energy * ((beta_r_theta.x + beta_m_theta.x) / beta_sum.x) * (1.0f - extinction.x)), 1.5f),
		Math::pow(MAX(0.0f, sun_energy * ((beta_r_theta.y + beta_m_theta.y) / beta_sum.y) * (1.0f - extinction.y)), 1.5f),
		Math::pow(MAX(0.0f, sun_energy * ((beta_r_theta.z + beta_m_theta.z) / beta_sum.z) * (1.0f - extinction.z)), 1.5f)
	);

	const float horizon_mix = CLAMP(Math::pow(MAX(0.0f, 1.0f - zenith_angle), 5.0f), 0.0f, 1.0f);
	const Vector3 lin_ext(
		Math::pow(MAX(0.0f, sun_energy * ((beta_r_theta.x + beta_m_theta.x) / beta_sum.x) * extinction.x), 0.5f),
		Math::pow(MAX(0.0f, sun_energy * ((beta_r_theta.y + beta_m_theta.y) / beta_sum.y) * extinction.y), 0.5f),
		Math::pow(MAX(0.0f, sun_energy * ((beta_r_theta.z + beta_m_theta.z) / beta_sum.z) * extinction.z), 0.5f)
	);
	lin.x *= Math::lerp(1.0f, lin_ext.x, horizon_mix);
	lin.y *= Math::lerp(1.0f, lin_ext.y, horizon_mix);
	lin.z *= Math::lerp(1.0f, lin_ext.z, horizon_mix);

	// Blend ground color below the horizon
	const float ground_mix = Math::smoothstep(-0.1f, 0.1f, static_cast<float>(p_eyedir.y));
	lin.x *= Math::lerp(p_state.ground_color.r, 1.0f, ground_mix);
	lin.y *= Math::lerp(p_state.ground_color.g, 1.0f, ground_mix);
	lin.z *= Math::lerp(p_state.ground_color.b, 1.0f, ground_mix);

	// Solar disk and night sky out-scattering
	const float sun_cos_outer = Math::cos(p_light0_size * p_state.sun_disk_scale);
	const float sun_cos_inner = Math::cos(p_light0_size * p_state.sun_disk_scale * 0.5f);
	const float sun_disk = Math::smoothstep(sun_cos_outer, sun_cos_inner, cos_theta);

	Vector3 l0(
		(sun_energy * extinction.x) * sun_disk * p_light0_color.r,
		(sun_energy * extinction.y) * sun_disk * p_light0_color.g,
		(sun_energy * extinction.z) * sun_disk * p_light0_color.b
	);

	if (p_night_sky_img.is_valid()) {
		const Color night = _sample_night_sky_equirect(p_night_sky_img, p_eyedir);
		l0.x += night.r * extinction.x;
		l0.y += night.g * extinction.y;
		l0.z += night.b * extinction.z;
	}

	const float gamma_exp = 1.0f / (1.2f + (1.2f * sun_fade));
	const float out_r = Math::pow(MAX(0.0f, lin.x + l0.x), gamma_exp) * p_state.exposure;
	const float out_g = Math::pow(MAX(0.0f, lin.y + l0.y), gamma_exp) * p_state.exposure;
	const float out_b = Math::pow(MAX(0.0f, lin.z + l0.z), gamma_exp) * p_state.exposure;

	return Color(out_r, out_g, out_b, 1.0f);
}

} // namespace GLES1

#endif // GLES1_ENABLED
