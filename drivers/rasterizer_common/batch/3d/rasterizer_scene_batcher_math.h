/**************************************************************************/
/*  rasterizer_scene_batcher_math.h                                       */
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

#ifndef RASTERIZER_SCENE_BATCHER_MATH_H
#define RASTERIZER_SCENE_BATCHER_MATH_H

#include "core/math/math_funcs.h"
#include "rasterizer_scene_batcher_types.h"
#include "servers/rendering_server.h"

namespace SceneBatcher3D {

// Evaluates the 3D transform once per instance to determine whether software vertex
// expansion can skip the 3x3 basis multiplication and normal cofactor generation.
_FORCE_INLINE_ TransformMode3D _find_transform_mode_3d(const Transform3D &p_tr, float *r_inv_scale = nullptr) {
	const Basis &b = p_tr.basis;
	const bool is_identity_basis = (
		b.rows[0][0] == 1.0f && b.rows[0][1] == 0.0f && b.rows[0][2] == 0.0f &&
		b.rows[1][0] == 0.0f && b.rows[1][1] == 1.0f && b.rows[1][2] == 0.0f &&
		b.rows[2][0] == 0.0f && b.rows[2][1] == 0.0f && b.rows[2][2] == 1.0f
	);
	if (is_identity_basis) {
		if (r_inv_scale) {
			*r_inv_scale = 1.0f;
		}
		if (p_tr.origin.x == 0.0f && p_tr.origin.y == 0.0f && p_tr.origin.z == 0.0f) {
			return TM_3D_NONE;
		}
		return TM_3D_TRANSLATE;
	}

	const Vector3 c0 = b.get_column(0);
	const Vector3 c1 = b.get_column(1);
	const Vector3 c2 = b.get_column(2);

	const float l0_sq = c0.length_squared();
	const float l1_sq = c1.length_squared();
	const float l2_sq = c2.length_squared();

	if (
		l0_sq > 1e-8f &&
		Math::is_equal_approx(l0_sq, l1_sq) &&
		Math::is_equal_approx(l0_sq, l2_sq)
	) {
		const float tol = l0_sq * 1e-4f;
		if (
			Math::abs(c0.dot(c1)) <= tol &&
			Math::abs(c0.dot(c2)) <= tol &&
			Math::abs(c1.dot(c2)) <= tol
		) {
			if (Math::is_equal_approx(l0_sq, 1.0f)) {
				if (r_inv_scale) {
					*r_inv_scale = 1.0f;
				}
				return TM_3D_ORTHOGONAL;
			}
			if (r_inv_scale) {
				*r_inv_scale = 1.0f / Math::sqrt(l0_sq);
			}
			return TM_3D_UNIFORM_SCALE;
		}
	}

	return TM_3D_ALL;
}

_FORCE_INLINE_ Basis _compute_normal_cofactor(const Basis &p_basis) {
	Basis cofactor;
	// Normals must be transformed by the inverse-transpose of the basis matrix
	// to avoid distortion when the instance has non-uniform scaling.
	cofactor.set_column(0, p_basis.get_column(1).cross(p_basis.get_column(2)));
	cofactor.set_column(1, p_basis.get_column(2).cross(p_basis.get_column(0)));
	cofactor.set_column(2, p_basis.get_column(0).cross(p_basis.get_column(1)));
	return cofactor;
}

// XORs the owner node's negative-determinant flag into each per-instance winding flip entry for hardware-transformed triangle lists.
_FORCE_INLINE_ void _batch_apply_owner_winding_flip(uint8_t *RESTRICT r_flip_dst, int p_instances, bool p_use_hardware_transform, bool p_owner_flip_winding, RS::PrimitiveType p_primitive) {
	if (r_flip_dst && p_use_hardware_transform && p_owner_flip_winding && p_primitive == RS::PRIMITIVE_TRIANGLES) {
		for (int inst = 0; inst < p_instances; inst++) {
			r_flip_dst[inst] ^= 1U;
		}
	}
}

// Builds a world-space record from cached light fields.
_FORCE_INLINE_ PositionalLightCullData _make_positional_light_cull_data(const Vector3 &p_position, const Vector3 &p_forward_dir, float p_inv_radius, float p_cos_angle, float p_sin_angle, bool p_is_spot) {
	PositionalLightCullData data;
	data.position = p_position;
	data.direction = p_forward_dir;
	data.radius = (p_inv_radius > 0.0f) ? (1.0f / p_inv_radius) : 0.0f;
	data.radius_sq = data.radius * data.radius;
	data.cos_angle = p_cos_angle;
	data.sin_angle = p_sin_angle;
	data.is_spot = p_is_spot;
	return data;
}

// Exact sphere-vs-AABB intersection test using clamped closest-point squared distance.
_FORCE_INLINE_ bool _sphere_intersects_aabb(const Vector3 &p_center, float p_radius_sq, const AABB &p_aabb) {
	const Vector3 aabb_min = p_aabb.position;
	const Vector3 aabb_max = p_aabb.position + p_aabb.size;
	const Vector3 closest(
		CLAMP(p_center.x, aabb_min.x, aabb_max.x),
		CLAMP(p_center.y, aabb_min.y, aabb_max.y),
		CLAMP(p_center.z, aabb_min.z, aabb_max.z)
	);
	return (closest - p_center).length_squared() <= p_radius_sq;
}

// Tests a world-space AABB against a positional light sphere, adding a cone-vs-bounding-sphere test for narrow spotlights (< 90 deg half-angle).
_FORCE_INLINE_ bool _positional_light_intersects_aabb(const PositionalLightCullData &p_light, const AABB &p_aabb) {
	if (p_light.radius <= 0.0f) {
		return false;
	}
	if (!_sphere_intersects_aabb(p_light.position, p_light.radius_sq, p_aabb)) {
		return false;
	}
	if (!p_light.is_spot || p_light.cos_angle <= 0.0f) {
		return true;
	}

	const Vector3 half_extents = p_aabb.size * 0.5f;
	const Vector3 sphere_center = p_aabb.position + half_extents;
	const float sphere_radius = half_extents.length();
	const Vector3 to_sphere = sphere_center - p_light.position;
	const float dist_sq = to_sphere.length_squared();
	if (dist_sq <= (sphere_radius * sphere_radius)) {
		return true;
	}

	const float axis_proj = to_sphere.dot(p_light.direction);
	if (axis_proj < -sphere_radius || axis_proj > (sphere_radius + p_light.radius)) {
		return false;
	}

	const float radial_dist = Math::sqrt(MAX(0.0f, dist_sq - (axis_proj * axis_proj)));
	const float cone_dist = (p_light.cos_angle * radial_dist) - (axis_proj * p_light.sin_angle);
	return cone_dist <= sphere_radius;
}

_FORCE_INLINE_ uint32_t _hash_transform_3d(const Transform3D &p_tr) {
	const uint8_t *bytes = reinterpret_cast<const uint8_t *>(&p_tr);
	uint32_t h = FNV1A_32_OFFSET_BASIS;
#ifdef REAL_T_IS_DOUBLE
	for (uint32_t i = 0; i < (sizeof(Transform3D) / sizeof(uint64_t)); i++) {
		uint64_t w = unaligned_read<uint64_t>(bytes + i * sizeof(uint64_t));
		if (w == 0x8000000000000000ULL) {
			w = 0ULL; // Normalise -0.0 to +0.0
		}
		h = (h ^ static_cast<uint32_t>(w)) * FNV1A_32_PRIME;
		h = (h ^ static_cast<uint32_t>(w >> 32)) * FNV1A_32_PRIME;
	}
#else
	for (uint32_t i = 0; i < (sizeof(Transform3D) / sizeof(uint32_t)); i++) {
		uint32_t w = unaligned_read<uint32_t>(bytes + i * sizeof(uint32_t));
		if (w == 0x80000000U) {
			w = 0U; // Normalise -0.0f to +0.0f
		}
		h = (h ^ w) * FNV1A_32_PRIME;
	}
#endif
	return h == 0U ? 1U : h;
}

_FORCE_INLINE_ uint64_t _fnv1a_64_mix(uint64_t p_hash, uint64_t p_val) {
	p_hash ^= p_val;
	p_hash *= FNV1A_64_PRIME;
	return p_hash;
}

// Decodes a packed MultiMesh instance transform and optional RGBA color from the CPU data cache.
_FORCE_INLINE_ void _decode_multimesh_instance(const float *p_data, RS::MultimeshTransformFormat p_format, bool p_uses_colors, uint32_t p_color_offset, Transform3D &r_xform, Color &r_color) {
	if (p_format == RS::MULTIMESH_TRANSFORM_3D) {
		r_xform.basis.rows[0] = Vector3(p_data[0], p_data[1], p_data[2]);
		r_xform.origin.x = p_data[3];
		r_xform.basis.rows[1] = Vector3(p_data[4], p_data[5], p_data[6]);
		r_xform.origin.y = p_data[7];
		r_xform.basis.rows[2] = Vector3(p_data[8], p_data[9], p_data[10]);
		r_xform.origin.z = p_data[11];
	} else {
		r_xform.basis.rows[0] = Vector3(p_data[0], p_data[1], 0.0f);
		r_xform.origin.x = p_data[3];
		r_xform.basis.rows[1] = Vector3(p_data[4], p_data[5], 0.0f);
		r_xform.origin.y = p_data[7];
	}

	if (p_uses_colors) {
		const float *cdata = p_data + p_color_offset;
		r_color = Color(cdata[0], cdata[1], cdata[2], cdata[3]);
	} else {
		r_color = Color(1.0f, 1.0f, 1.0f, 1.0f);
	}
}

} // namespace SceneBatcher3D

#endif // RASTERIZER_SCENE_BATCHER_MATH_H
