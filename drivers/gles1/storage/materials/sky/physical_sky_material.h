/**************************************************************************/
/*  physical_sky_material.h                                               */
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

#ifndef PHYSICAL_SKY_MATERIAL_H
#define PHYSICAL_SKY_MATERIAL_H

#ifdef GLES1_ENABLED

#include "core/io/image.h"
#include "core/math/color.h"
#include "core/math/vector3.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/rid.h"
#include "core/variant/variant.h"

namespace GLES1 {

// Intercepted state for PhysicalSkyMaterial.
struct PhysicalSkyMaterialState {
	float rayleigh = 2.0f;
	Color rayleigh_color = Color(0.3f, 0.405f, 0.6f, 1.0f);
	float mie = 0.005f;
	float mie_eccentricity = 0.8f;
	Color mie_color = Color(0.69f, 0.729f, 0.812f, 1.0f);
	float turbidity = 10.0f;
	float sun_disk_scale = 1.0f;
	Color ground_color = Color(0.1f, 0.07f, 0.034f, 1.0f);
	float exposure = 1.0f;
	RID night_sky_tex;
};

class PhysicalSkyMaterialProcessor {
public:
	static bool detect_shader(const String &p_code);
	static void update_state(PhysicalSkyMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters);

	// Resolves the CPU image cache for the optional night_sky texture.
	static Ref<Image> get_night_sky_image(RID p_texture_rid);

	// Evaluates Preetham Rayleigh/Mie scattering for a single view direction.
	static Color evaluate_direction(
		const PhysicalSkyMaterialState &p_state,
		const Vector3 &p_eyedir,
		bool p_light0_enabled,
		const Vector3 &p_light0_dir,
		const Color &p_light0_color,
		float p_light0_energy,
		float p_light0_size,
		const Ref<Image> &p_night_sky_img
	);
};

} // namespace GLES1

#endif // GLES1_ENABLED

#endif // PHYSICAL_SKY_MATERIAL_H
