/**************************************************************************/
/*  particle_process_material_state.h                                     */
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

#ifndef PARTICLE_PROCESS_MATERIAL_STATE_H
#define PARTICLE_PROCESS_MATERIAL_STATE_H

#ifdef GLES1_ENABLED

#include "core/math/color.h"
#include "core/math/vector3.h"
#include "core/templates/hash_map.h"
#include "core/templates/rid.h"
#include "core/variant/variant.h"

namespace GLES1 {

struct ParticleProcessMaterialState {
	enum EmissionShape {
		EMISSION_SHAPE_POINT,
		EMISSION_SHAPE_SPHERE,
		EMISSION_SHAPE_SPHERE_SURFACE,
		EMISSION_SHAPE_BOX,
		EMISSION_SHAPE_RING,
	};

	// Direction & spread
	Vector3 direction = Vector3(1.0f, 0.0f, 0.0f);
	float spread = 45.0f;
	float flatness = 0.0f;

	// Kinematics & forces
	Vector3 gravity = Vector3(0.0f, -9.8f, 0.0f);
	float initial_linear_velocity_min = 0.0f;
	float initial_linear_velocity_max = 0.0f;
	float angular_velocity_min = 0.0f;
	float angular_velocity_max = 0.0f;
	float damping_min = 0.0f;
	float damping_max = 0.0f;

	// Scale & lifetime
	float scale_min = 1.0f;
	float scale_max = 1.0f;
	float lifetime_randomness = 0.0f;

	// Emission shape parameters
	EmissionShape emission_shape = EMISSION_SHAPE_POINT;
	float emission_sphere_radius = 1.0f;
	Vector3 emission_box_extents = Vector3(1.0f, 1.0f, 1.0f);
	Vector3 emission_ring_axis = Vector3(0.0f, 0.0f, 1.0f);
	float emission_ring_height = 1.0f;
	float emission_ring_radius = 1.0f;
	float emission_ring_inner_radius = 0.0f;

	// Color & curve texture RIDs
	Color color_value = Color(1.0f, 1.0f, 1.0f, 1.0f);
	RID color_ramp_tex;
	RID color_initial_ramp_tex;
	RID scale_curve_tex;
	RID alpha_curve_tex;

	// Compile-time flags
	bool particle_flag_rotate_y = false;
	bool particle_flag_align_y = false;
	bool particle_flag_disable_z = false;
};

class ParticleProcessMaterialProcessor {
public:
	static void update_state(ParticleProcessMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters);
	static Color sample_color_ramp(RID p_texture_rid, float p_t);
	static float sample_curve(RID p_texture_rid, float p_t, float p_default = 1.0f);
};

} // namespace GLES1

#endif // GLES1_ENABLED

#endif // PARTICLE_PROCESS_MATERIAL_STATE_H
