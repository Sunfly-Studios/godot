/**************************************************************************/
/*  particles_storage.cpp                                                 */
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

#include "particles_storage.h"

#include "config.h"
#include "material_storage.h"
#include "mesh_storage.h"
#include "texture_storage.h"
#include "utilities.h"

#include "servers/rendering/rendering_server_globals.h"

using namespace GLES1;

/* STATIC */

// Does one step of processing particles by reading from the back buffer to the front buffer
static _FORCE_INLINE_ uint32_t _particles_hash(uint32_t p_x) {
	p_x = ((p_x >> 16) ^ p_x) * 73244475U;
	p_x = ((p_x >> 16) ^ p_x) * 73244475U;
	p_x = (p_x >> 16) ^ p_x;
	return p_x;
}

static _FORCE_INLINE_ float _particles_rand_from_seed(uint32_t &r_seed) {
	int k = int(r_seed) / 127773;
	int s = 16807 * (int(r_seed) - k * 127773) - 2836 * k;
	if (s < 0) {
		s += 2147483647;
	}
	r_seed = uint32_t(s);
	return float(r_seed % 65536U) / 65535.0f;
}

ParticlesStorage *ParticlesStorage::singleton = nullptr;

ParticlesStorage *ParticlesStorage::get_singleton() {
	return singleton;
}

ParticlesStorage::ParticlesStorage() {
	singleton = this;
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();

	ERR_FAIL_NULL(material_storage);
	{
		String global_defines;
		global_defines += "#define MAX_GLOBAL_SHADER_UNIFORMS 256\n"; // TODO: this is arbitrary for now
		material_storage->shaders.particles_process_shader.initialize(global_defines, 1);
		particles_shader.default_shader_version = material_storage->shaders.particles_process_shader.version_create();
	}
	{
		// default material and shader for particles shader
		particles_shader.default_shader = material_storage->shader_allocate();
		material_storage->shader_initialize(particles_shader.default_shader);
		material_storage->shader_set_code(particles_shader.default_shader, R"(
// Default particles shader.

shader_type particles;

void process() {
	COLOR = vec4(1.0);
}
)");
		particles_shader.default_material = material_storage->material_allocate();
		material_storage->material_initialize(particles_shader.default_material);
		material_storage->material_set_shader(particles_shader.default_material, particles_shader.default_shader);
	}
	{
		particles_shader.copy_shader.initialize();
		particles_shader.copy_shader_version = particles_shader.copy_shader.version_create();
	}
}

ParticlesStorage::~ParticlesStorage() {
	singleton = nullptr;
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();

	if (material_storage) {
		material_storage->material_free(particles_shader.default_material);
		material_storage->shader_free(particles_shader.default_shader);

		if (particles_shader.default_shader_version.is_valid()) {
			material_storage->shaders.particles_process_shader.version_free(particles_shader.default_shader_version);
		}
	}

	particles_shader.copy_shader.version_free(particles_shader.copy_shader_version);
}

/* PARTICLES */

RID ParticlesStorage::particles_allocate() {
	return particles_owner.allocate_rid();
}

void ParticlesStorage::particles_initialize(RID p_rid) {
	particles_owner.initialize_rid(p_rid);
}

void ParticlesStorage::particles_free(RID p_rid) {
	Particles *particles = particles_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(particles);

	particles->dependency.deleted_notify(p_rid);
	particles->update_list.remove_from_list();

	_particles_free_data(particles);
	particles_owner.free(p_rid);
}

void ParticlesStorage::particles_set_mode(RID p_particles, RS::ParticlesMode p_mode) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	if (particles->mode == p_mode) {
		return;
	}

	_particles_free_data(particles);
	particles->mode = p_mode;
}

void ParticlesStorage::particles_set_emitting(RID p_particles, bool p_emitting) {
	ERR_FAIL_COND_MSG(GLES1_CONFIG->disable_particles_workaround, "Due to driver bugs, GPUParticles are not supported on this device. Please use CPUParticles instead.");

	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	particles->emitting = p_emitting;
}

bool ParticlesStorage::particles_get_emitting(RID p_particles) {
	if (GLES1_CONFIG->disable_particles_workaround) {
		return false;
	}

	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, false);

	return particles->emitting;
}

void ParticlesStorage::_particles_free_data(Particles *particles) {
	ERR_FAIL_NULL(particles);

	particles->userdata_count = 0;
	particles->instance_buffer_size_cache = 0;
	particles->instance_buffer_stride_cache = 0;
	particles->num_attrib_arrays_cache = 0;
	particles->process_buffer_stride_cache = 0;

	particles->cpu_particles.clear();
	particles->cpu_instance_data_3d.clear();
	particles->cpu_instance_data_2d.clear();
	particles->sort_buffer_filled = false;
	particles->last_frame_buffer_filled = false;
}

void ParticlesStorage::particles_set_amount(RID p_particles, int p_amount) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	if (particles->amount == p_amount) {
		return;
	}

	_particles_free_data(particles);

	particles->amount = p_amount;
	particles->prev_ticks = 0;
	particles->phase = 0;
	particles->prev_phase = 0;
	particles->clear = true;

	particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_PARTICLES);
}

void ParticlesStorage::particles_set_amount_ratio(RID p_particles, float p_amount_ratio) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->amount_ratio = p_amount_ratio;
}

void ParticlesStorage::particles_set_lifetime(RID p_particles, double p_lifetime) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->lifetime = p_lifetime;
}

void ParticlesStorage::particles_set_one_shot(RID p_particles, bool p_one_shot) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->one_shot = p_one_shot;
}

void ParticlesStorage::particles_set_pre_process_time(RID p_particles, double p_time) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->pre_process_time = p_time;
}

void ParticlesStorage::particles_request_process_time(RID p_particles, real_t p_request_process_time) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->request_process_time = p_request_process_time;
}

void ParticlesStorage::particles_set_seed(RID p_particles, uint32_t p_seed) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->random_seed = p_seed;
}

void ParticlesStorage::particles_set_explosiveness_ratio(RID p_particles, real_t p_ratio) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->explosiveness = p_ratio;
}

void ParticlesStorage::particles_set_randomness_ratio(RID p_particles, real_t p_ratio) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->randomness = p_ratio;
}

void ParticlesStorage::particles_set_custom_aabb(RID p_particles, const AABB &p_aabb) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->custom_aabb = p_aabb;
	particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void ParticlesStorage::particles_set_speed_scale(RID p_particles, double p_scale) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->speed_scale = p_scale;
}

void ParticlesStorage::particles_set_use_local_coordinates(RID p_particles, bool p_enable) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	particles->use_local_coords = p_enable;
	particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_PARTICLES);
}

void ParticlesStorage::particles_set_fixed_fps(RID p_particles, int p_fps) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	particles->fixed_fps = p_fps;

	_particles_free_data(particles);

	particles->prev_ticks = 0;
	particles->phase = 0;
	particles->prev_phase = 0;
	particles->clear = true;

	particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_PARTICLES);
}

void ParticlesStorage::particles_set_interpolate(RID p_particles, bool p_enable) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->interpolate = p_enable;
}

void ParticlesStorage::particles_set_fractional_delta(RID p_particles, bool p_enable) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->fractional_delta = p_enable;
}

void ParticlesStorage::particles_set_trails(RID p_particles, bool p_enable, double p_length) {
	if (p_enable) {
		WARN_PRINT_ONCE_ED("The Classic renderer does not support particle trails.");
	}
}

void ParticlesStorage::particles_set_trail_bind_poses(RID p_particles, const Vector<Transform3D> &p_bind_poses) {
	if (p_bind_poses.size() != 0) {
		WARN_PRINT_ONCE_ED("The Classic renderer does not support particle trails.");
	}
}

void ParticlesStorage::particles_set_collision_base_size(RID p_particles, real_t p_size) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->collision_base_size = p_size;
}

void ParticlesStorage::particles_set_transform_align(RID p_particles, RS::ParticlesTransformAlign p_transform_align) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->transform_align = p_transform_align;
}

void ParticlesStorage::particles_set_process_material(RID p_particles, RID p_material) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	particles->process_material = p_material;
	particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_PARTICLES);
}

RID ParticlesStorage::particles_get_process_material(RID p_particles) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, RID());
	return particles->process_material;
}

void ParticlesStorage::particles_set_draw_order(RID p_particles, RS::ParticlesDrawOrder p_order) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->draw_order = p_order;
}

void ParticlesStorage::particles_set_draw_passes(RID p_particles, int p_passes) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->draw_passes.resize(p_passes);
}

void ParticlesStorage::particles_set_draw_pass_mesh(RID p_particles, int p_pass, RID p_mesh) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	ERR_FAIL_INDEX(p_pass, particles->draw_passes.size());
	particles->draw_passes.write[p_pass] = p_mesh;
	particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_PARTICLES);
}

void ParticlesStorage::particles_restart(RID p_particles) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->restart_request = true;
}

void ParticlesStorage::particles_set_subemitter(RID p_particles, RID p_subemitter_particles) {
	if (p_subemitter_particles.is_valid()) {
		WARN_PRINT_ONCE_ED("The Classic renderer does not support particle sub-emitters.");
	}
}

void ParticlesStorage::particles_emit(RID p_particles, const Transform3D &p_transform, const Vector3 &p_velocity, const Color &p_color, const Color &p_custom, uint32_t p_emit_flags) {
	WARN_PRINT_ONCE_ED("The Classic renderer does not support manually emitting particles.");
}

void ParticlesStorage::particles_request_process(RID p_particles) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	if (!particles->dirty) {
		particles->dirty = true;
		if (!particles->update_list.in_list()) {
			particle_update_list.add(&particles->update_list);
		}
	}
}

AABB ParticlesStorage::particles_get_current_aabb(RID p_particles) {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, AABB());

	if (particles->amount <= 0 || particles->cpu_particles.is_empty()) {
		return particles->custom_aabb;
	}

	AABB aabb;
	Transform3D inv = particles->emission_transform.affine_inverse();
	bool first = true;

	for (uint32_t i = 0; i < particles->cpu_particles.size(); i++) {
		const ParticleState &p = particles->cpu_particles[i];
		if (!p.active) {
			continue;
		}

		Vector3 pos = p.xform.origin;
		if (!particles->use_local_coords) {
			pos = inv.xform(pos);
		}
		if (first) {
			aabb.position = pos;
			first = false;
		} else {
			aabb.expand_to(pos);
		}
	}

	if (first) {
		return particles->custom_aabb;
	}

	float longest_axis_size = 0.0f;
	for (int i = 0; i < particles->draw_passes.size(); i++) {
		if (particles->draw_passes[i].is_valid()) {
			AABB maabb = MeshStorage::get_singleton()->mesh_get_aabb(particles->draw_passes[i], RID());
			longest_axis_size = MAX(maabb.get_longest_axis_size(), longest_axis_size);
		}
	}

	aabb.grow_by(longest_axis_size);
	return aabb;
}

AABB ParticlesStorage::particles_get_aabb(RID p_particles) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, AABB());
	return particles->custom_aabb;
}

void ParticlesStorage::particles_set_emission_transform(RID p_particles, const Transform3D &p_transform) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->emission_transform = p_transform;
}

void ParticlesStorage::particles_set_emitter_velocity(RID p_particles, const Vector3 &p_velocity) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->emitter_velocity = p_velocity;
}

void ParticlesStorage::particles_set_interp_to_end(RID p_particles, float p_interp) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->interp_to_end = p_interp;
}

int ParticlesStorage::particles_get_draw_passes(RID p_particles) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, 0);
	return particles->draw_passes.size();
}

RID ParticlesStorage::particles_get_draw_pass_mesh(RID p_particles, int p_pass) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, RID());
	ERR_FAIL_INDEX_V(p_pass, particles->draw_passes.size(), RID());
	return particles->draw_passes[p_pass];
}

void ParticlesStorage::particles_add_collision(RID p_particles, RID p_particles_collision_instance) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->collisions.insert(p_particles_collision_instance);
}

void ParticlesStorage::particles_remove_collision(RID p_particles, RID p_particles_collision_instance) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->collisions.erase(p_particles_collision_instance);
}

void ParticlesStorage::particles_set_canvas_sdf_collision(RID p_particles, bool p_enable, const Transform2D &p_xform, const Rect2 &p_to_screen, GLuint p_texture) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);
	particles->has_sdf_collision = p_enable;
	particles->sdf_collision_transform = p_xform;
	particles->sdf_collision_to_screen = p_to_screen;
	particles->sdf_collision_texture = p_texture;
}

// Does one step of CPU particle simulation, dispatching cleanly between 2D and 3D.
void ParticlesStorage::_particles_process(Particles *p_particles, double p_delta) {
	ERR_FAIL_NULL(p_particles);
	if (p_particles->mode == RS::PARTICLES_MODE_2D) {
		_particles_process_2d(p_particles, p_delta);
	} else {
		_particles_process_3d(p_particles, p_delta);
	}
}

void ParticlesStorage::_particles_process_2d(Particles *p_particles, double p_delta) {
	_particles_process_common<false>(p_particles, p_delta);
}

void ParticlesStorage::_particles_process_3d(Particles *p_particles, double p_delta) {
	_particles_process_common<true>(p_particles, p_delta);
}

template <bool p_is_3d>
void ParticlesStorage::_particles_process_common(Particles *p_particles, double p_delta) {
	ERR_FAIL_NULL(p_particles);
	GLES1::MaterialStorage *material_storage = GLES1::MaterialStorage::get_singleton();
	ERR_FAIL_NULL(material_storage);

	const double lifetime = MAX(p_particles->lifetime, 0.0001);
	const double prev_phase = p_particles->phase;
	const double new_phase = Math::fmod(p_particles->phase + (p_delta / lifetime), 1.0);

	if (p_particles->clear) {
		p_particles->cycle_number = 0;
	} else if (new_phase < p_particles->phase) {
		if (p_particles->one_shot) {
			p_particles->emitting = false;
		}
		p_particles->cycle_number++;
	}

	p_particles->prev_phase = prev_phase;
	p_particles->phase = new_phase;

	// Resolve intercepted state if present.
	ParticleProcessMaterialState default_state;
	const ParticleProcessMaterialState *state = &default_state;

	if (p_particles->process_material.is_valid()) {
		ParticleProcessMaterialData *m = static_cast<ParticleProcessMaterialData *>(
			material_storage->material_get_data(p_particles->process_material, RS::SHADER_PARTICLES)
		);
		if (m) {
			if (m->process_state) {
				state = m->process_state;
			}
			if (m->shader_data) {
				p_particles->has_collision_cache = m->shader_data->uses_collision;
			}
		}
	}

	const int total_amount = p_particles->amount;
	if (total_amount <= 0 || (int)p_particles->cpu_particles.size() < total_amount) {
		p_particles->clear = false;
		return;
	}

	const float delta = static_cast<float>(p_delta);
	const float explosiveness = CLAMP(static_cast<float>(p_particles->explosiveness), 0.0f, 1.0f);
	const float randomness = CLAMP(static_cast<float>(p_particles->randomness), 0.0f, 1.0f);
	const float amount_ratio = CLAMP(p_particles->amount_ratio, 0.0f, 1.0f);
	const uint32_t frame = p_particles->frame_counter++;
	const bool is_clear = p_particles->clear;
	const bool use_2d = !p_is_3d || state->particle_flag_disable_z;

	Transform3D emission_xform;
	if (!p_particles->use_local_coords) {
		emission_xform = p_particles->emission_transform;
	}

	for (int i = 0; i < total_amount; i++) {
		ParticleState &p = p_particles->cpu_particles[i];

		if (is_clear) {
			p.active = false;
			p.age = 0.0f;
			p.custom[0] = 0.0f;
			p.custom[1] = 0.0f;
			p.custom[2] = 0.0f;
			p.custom[3] = 0.0f;
			p.xform = Transform3D();
		}

		// Compute per-particle emission phase
		float restart_phase = (static_cast<float>(i) / static_cast<float>(total_amount)) * (1.0f - explosiveness);
		if (randomness > 0.0f) {
			uint32_t phase_seed = _particles_hash(static_cast<uint32_t>(i) + p_particles->random_seed + p_particles->cycle_number * 1664525U);
			restart_phase += _particles_rand_from_seed(phase_seed) * randomness * (1.0f - explosiveness) / static_cast<float>(total_amount);
			restart_phase = Math::fmod(restart_phase, 1.0f);
		}

		bool restart = false;
		if (p_particles->emitting) {
			if (is_clear) {
				if (restart_phase <= new_phase) {
					restart = true;
				}
			} else if (new_phase < prev_phase) {
				if (restart_phase >= prev_phase || restart_phase < new_phase) {
					restart = true;
				}
			} else {
				if (restart_phase >= prev_phase && restart_phase < new_phase) {
					restart = true;
				}
			}
		}

		// Respect amount_ratio by suppressing emission for indices above the active ratio.
		if (restart && (static_cast<float>(i) / static_cast<float>(total_amount)) >= amount_ratio) {
			restart = false;
		}

		if (restart) {
			uint32_t seed = _particles_hash(static_cast<uint32_t>(i) + 1U + p_particles->random_seed + frame * 1013904223U);
			p.seed = seed;
			p.active = true;
			p.age = 0.0f;
			p.lifetime = static_cast<float>(lifetime) * (1.0f - state->lifetime_randomness * _particles_rand_from_seed(seed));
			p.lifetime = MAX(p.lifetime, 0.0001f);

			// Emission shape position
			Vector3 pos(0.0f, 0.0f, 0.0f);
			switch (state->emission_shape) {
				case ParticleProcessMaterialState::EMISSION_SHAPE_POINT: {
					pos = Vector3(0.0f, 0.0f, 0.0f);
				} break;
				case ParticleProcessMaterialState::EMISSION_SHAPE_SPHERE:
				case ParticleProcessMaterialState::EMISSION_SHAPE_SPHERE_SURFACE: {
					float u = _particles_rand_from_seed(seed) * 2.0f - 1.0f;
					float theta = _particles_rand_from_seed(seed) * static_cast<float>(Math_TAU);
					float r_xy = Math::sqrt(MAX(0.0f, 1.0f - u * u));
					Vector3 dir(r_xy * Math::cos(theta), u, r_xy * Math::sin(theta));
					float radius = state->emission_sphere_radius;
					if (state->emission_shape == ParticleProcessMaterialState::EMISSION_SHAPE_SPHERE) {
						radius *= Math::pow(_particles_rand_from_seed(seed), 1.0f / 3.0f);
					}
					pos = dir * radius;
				} break;
				case ParticleProcessMaterialState::EMISSION_SHAPE_BOX: {
					pos.x = (_particles_rand_from_seed(seed) * 2.0f - 1.0f) * state->emission_box_extents.x;
					pos.y = (_particles_rand_from_seed(seed) * 2.0f - 1.0f) * state->emission_box_extents.y;
					pos.z = (_particles_rand_from_seed(seed) * 2.0f - 1.0f) * state->emission_box_extents.z;
				} break;
				case ParticleProcessMaterialState::EMISSION_SHAPE_RING: {
					float angle = _particles_rand_from_seed(seed) * static_cast<float>(Math_TAU);
					float r_inner = state->emission_ring_inner_radius;
					float r_outer = state->emission_ring_radius;
					float r = Math::sqrt(Math::lerp(r_inner * r_inner, r_outer * r_outer, _particles_rand_from_seed(seed)));
					float h = (_particles_rand_from_seed(seed) - 0.5f) * state->emission_ring_height;
					Vector3 axis = state->emission_ring_axis;
					if (axis.length_squared() < 1e-6f) {
						axis = Vector3(0.0f, 0.0f, 1.0f);
					} else {
						axis.normalize();
					}
					Vector3 ref_up = (Math::abs(axis.y) > 0.99f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
					Vector3 right = ref_up.cross(axis).normalized();
					Vector3 up = axis.cross(right).normalized();
					pos = (right * Math::cos(angle) + up * Math::sin(angle)) * r + axis * h;
				} break;
			}

			if (use_2d) {
				pos.z = 0.0f;
			}

			// Initial velocity with spread and flatness
			Vector3 dir = state->direction;
			if (dir.length_squared() < 1e-6f) {
				dir = Vector3(1.0f, 0.0f, 0.0f);
			} else {
				dir.normalize();
			}

			const float spread_rad = Math::deg_to_rad(state->spread);
			if (spread_rad > 0.0f) {
				if (use_2d) {
					float angle = (_particles_rand_from_seed(seed) * 2.0f - 1.0f) * spread_rad;
					float c = Math::cos(angle);
					float s = Math::sin(angle);
					dir = Vector3(dir.x * c - dir.y * s, dir.x * s + dir.y * c, 0.0f).normalized();
				} else {
					float angle1 = (_particles_rand_from_seed(seed) * 2.0f - 1.0f) * spread_rad;
					float angle2 = (_particles_rand_from_seed(seed) * 2.0f - 1.0f) * spread_rad * (1.0f - CLAMP(state->flatness, 0.0f, 1.0f));
					Vector3 rot_x = Basis(Vector3(0.0f, 1.0f, 0.0f), angle1).xform(dir);
					Vector3 perp = dir.cross(Vector3(0.0f, 1.0f, 0.0f));
					if (perp.length_squared() < 1e-6f) {
						perp = Vector3(1.0f, 0.0f, 0.0f);
					} else {
						perp.normalize();
					}
					dir = Basis(perp, angle2).xform(rot_x).normalized();
				}
			}

			const float speed = Math::lerp(state->initial_linear_velocity_min, state->initial_linear_velocity_max, _particles_rand_from_seed(seed));
			Vector3 vel = dir * speed;
			if (use_2d) {
				vel.z = 0.0f;
			}

			// Per-particle kinematic & visual seeds
			p.angular_velocity = Math::deg_to_rad(Math::lerp(state->angular_velocity_min, state->angular_velocity_max, _particles_rand_from_seed(seed)));
			p.damping = Math::lerp(state->damping_min, state->damping_max, _particles_rand_from_seed(seed));
			p.base_scale = Math::lerp(state->scale_min, state->scale_max, _particles_rand_from_seed(seed));

			// Initial color (base color_value * optional initial ramp)
			p.initial_color = state->color_value;
			if (state->color_initial_ramp_tex.is_valid()) {
				p.initial_color *= ParticleProcessMaterialProcessor::sample_color_ramp(state->color_initial_ramp_tex, _particles_rand_from_seed(seed));
			}
			p.color = p.initial_color;

			p.custom[0] = 0.0f; // rotation angle
			p.custom[1] = 0.0f; // normalized lifetime [0..1]
			p.custom[2] = 0.0f;
			p.custom[3] = 1.0f;

			// Transform into world space when not using local coords
			p.xform = Transform3D(Basis(), pos);
			if (!p_particles->use_local_coords) {
				p.xform = emission_xform * p.xform;
				vel = emission_xform.basis.xform(vel);
			}
			p.velocity = vel;
			p.seed = seed;
		}

		if (!p.active) {
			continue;
		}

		// Integrate particle step
		p.age += delta;
		if (p.age >= p.lifetime) {
			p.active = false;
			p.custom[1] = 1.0f;
			continue;
		}

		const float t = CLAMP(p.age / p.lifetime, 0.0f, 1.0f);
		p.custom[1] = t;

		// Apply gravity
		p.velocity += state->gravity * delta;
		if (use_2d) {
			p.velocity.z = 0.0f;
		}

		// Apply damping
		if (p.damping > 0.0f) {
			const float v_len = p.velocity.length();
			if (v_len > 0.0f) {
				const float damped = MAX(0.0f, v_len - p.damping * delta);
				p.velocity *= (damped / v_len);
			}
		}

		// Integrate position
		p.xform.origin += p.velocity * delta;
		if (use_2d) {
			p.xform.origin.z = 0.0f;
		}

		// Integrate angular velocity & build basis
		p.custom[0] += p.angular_velocity * delta;
		Basis basis;
		if (state->particle_flag_align_y && p.velocity.length_squared() > 1e-6f) {
			Vector3 y_axis = p.velocity.normalized();
			Vector3 ref = (Math::abs(y_axis.y) > 0.99f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
			Vector3 x_axis = ref.cross(y_axis).normalized();
			Vector3 z_axis = x_axis.cross(y_axis).normalized();
			basis.set_column(0, x_axis);
			basis.set_column(1, y_axis);
			basis.set_column(2, z_axis);
		} else if (state->particle_flag_rotate_y) {
			basis = Basis(Vector3(0.0f, 1.0f, 0.0f), p.custom[0]);
		} else if (use_2d) {
			basis = Basis(Vector3(0.0f, 0.0f, 1.0f), p.custom[0]);
		}

		// Apply scale curve
		float scale = p.base_scale;
		if (state->scale_curve_tex.is_valid()) {
			scale *= ParticleProcessMaterialProcessor::sample_curve(state->scale_curve_tex, t, 1.0f);
		}
		basis.scale_local(Vector3(scale, scale, use_2d ? 1.0f : scale));
		p.xform.basis = basis;

		// Evaluate color ramp & alpha curve
		Color col = p.initial_color;
		if (state->color_ramp_tex.is_valid()) {
			col *= ParticleProcessMaterialProcessor::sample_color_ramp(state->color_ramp_tex, t);
		}
		if (state->alpha_curve_tex.is_valid()) {
			col.a *= ParticleProcessMaterialProcessor::sample_curve(state->alpha_curve_tex, t, 1.0f);
		}
		p.color = col;
	}

	p_particles->clear = false;
}

void ParticlesStorage::particles_set_view_axis(RID p_particles, const Vector3 &p_axis, const Vector3 &p_up_axis) {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL(particles);

	if (particles->draw_order != RS::PARTICLES_DRAW_ORDER_VIEW_DEPTH && particles->transform_align != RS::PARTICLES_TRANSFORM_ALIGN_Z_BILLBOARD && particles->transform_align != RS::PARTICLES_TRANSFORM_ALIGN_Z_BILLBOARD_Y_TO_VELOCITY) {
		return;
	}

	if (particles->cpu_particles.is_empty()) {
		return;
	}

	Vector3 axis = -p_axis;
	if (particles->use_local_coords) {
		axis = particles->emission_transform.basis.xform_inv(axis).normalized();
	}

	_particles_update_instance_buffer(particles, axis, p_up_axis);

	if (particles->mode == RS::PARTICLES_MODE_3D && particles->draw_order == RS::PARTICLES_DRAW_ORDER_VIEW_DEPTH && !particles->cpu_instance_data_3d.is_empty()) {
		SortArray<ParticleInstanceData3D, ParticlesViewSort> sorter{};
		sorter.compare.z_dir = axis;
		sorter.sort(particles->cpu_instance_data_3d.ptr(), particles->cpu_instance_data_3d.size());
	}
}

void ParticlesStorage::_particles_update_buffers(Particles *particles) {
	ERR_FAIL_NULL(particles);

	if (particles->amount > 0 && (int)particles->cpu_particles.size() != particles->amount) {
		const int total_amount = particles->amount;
		particles->cpu_particles.resize(total_amount);
		for (int i = 0; i < total_amount; i++) {
			particles->cpu_particles[i] = ParticleState();
		}

		if (particles->mode == RS::PARTICLES_MODE_2D) {
			particles->cpu_instance_data_2d.resize(total_amount);
			memset(particles->cpu_instance_data_2d.ptr(), 0, sizeof(ParticleInstanceData2D) * total_amount);
			particles->cpu_instance_data_3d.clear();
		} else {
			particles->cpu_instance_data_3d.resize(total_amount);
			memset(particles->cpu_instance_data_3d.ptr(), 0, sizeof(ParticleInstanceData3D) * total_amount);
			particles->cpu_instance_data_2d.clear();
		}
	}
}

void ParticlesStorage::_particles_allocate_history_buffers(Particles *particles) {
	// Noop
}

void ParticlesStorage::_particles_update_instance_buffer(Particles *particles, const Vector3 &p_axis, const Vector3 &p_up_axis) {
	ERR_FAIL_NULL(particles);
	if (particles->mode == RS::PARTICLES_MODE_2D) {
		_particles_update_instance_buffer_2d(particles, p_axis, p_up_axis);
	} else {
		_particles_update_instance_buffer_3d(particles, p_axis, p_up_axis);
	}
}

void ParticlesStorage::_particles_update_instance_buffer_2d(Particles *particles, const Vector3 &p_axis, const Vector3 &p_up_axis) {
	_particles_update_instance_buffer_common<false>(particles, p_axis, p_up_axis);
}

void ParticlesStorage::_particles_update_instance_buffer_3d(Particles *particles, const Vector3 &p_axis, const Vector3 &p_up_axis) {
	_particles_update_instance_buffer_common<true>(particles, p_axis, p_up_axis);
}

template <bool p_is_3d>
void ParticlesStorage::_particles_update_instance_buffer_common(Particles *particles, const Vector3 &p_axis, const Vector3 &p_up_axis) {
	ERR_FAIL_NULL(particles);

	const int total_amount = particles->amount;
	if (total_amount <= 0 || (int)particles->cpu_particles.size() < total_amount) {
		return;
	}

	Transform3D inv_emission;
	const bool apply_inv_emission = !particles->use_local_coords;
	if (apply_inv_emission) {
		inv_emission = particles->emission_transform.affine_inverse();
	}

	if constexpr (p_is_3d) {
		if ((int)particles->cpu_instance_data_3d.size() != total_amount) {
			particles->cpu_instance_data_3d.resize(total_amount);
		}
		ParticleInstanceData3D *dst = particles->cpu_instance_data_3d.ptr();

		for (int i = 0; i < total_amount; i++) {
			const ParticleState &p = particles->cpu_particles[i];
			ParticleInstanceData3D &out = dst[i];

			if (!p.active) {
				memset(&out, 0, sizeof(ParticleInstanceData3D));
				continue;
			}

			Transform3D xform = apply_inv_emission ? (inv_emission * p.xform) : p.xform;

			// Row-major 3x4 affine layout
			out.xform[0] = xform.basis.rows[0][0];
			out.xform[1] = xform.basis.rows[0][1];
			out.xform[2] = xform.basis.rows[0][2];
			out.xform[3] = xform.origin.x;
			out.xform[4] = xform.basis.rows[1][0];
			out.xform[5] = xform.basis.rows[1][1];
			out.xform[6] = xform.basis.rows[1][2];
			out.xform[7] = xform.origin.y;
			out.xform[8] = xform.basis.rows[2][0];
			out.xform[9] = xform.basis.rows[2][1];
			out.xform[10] = xform.basis.rows[2][2];
			out.xform[11] = xform.origin.z;

			out.color[0] = p.color.r;
			out.color[1] = p.color.g;
			out.color[2] = p.color.b;
			out.color[3] = p.color.a;

			out.custom[0] = p.custom[0];
			out.custom[1] = p.custom[1];
			out.custom[2] = p.custom[2];
			out.custom[3] = p.custom[3];
		}
	} else {
		if ((int)particles->cpu_instance_data_2d.size() != total_amount) {
			particles->cpu_instance_data_2d.resize(total_amount);
		}
		ParticleInstanceData2D *dst = particles->cpu_instance_data_2d.ptr();

		for (int i = 0; i < total_amount; i++) {
			const ParticleState &p = particles->cpu_particles[i];
			ParticleInstanceData2D &out = dst[i];

			if (!p.active) {
				memset(&out, 0, sizeof(ParticleInstanceData2D));
				continue;
			}

			Transform3D xform = apply_inv_emission ? (inv_emission * p.xform) : p.xform;

			out.xform[0] = xform.basis.rows[0][0];
			out.xform[1] = xform.basis.rows[0][1];
			out.xform[2] = 0.0f;
			out.xform[3] = xform.origin.x;
			out.xform[4] = xform.basis.rows[1][0];
			out.xform[5] = xform.basis.rows[1][1];
			out.xform[6] = 0.0f;
			out.xform[7] = xform.origin.y;

			out.color[0] = p.color.r;
			out.color[1] = p.color.g;
			out.color[2] = p.color.b;
			out.color[3] = p.color.a;

			out.custom[0] = p.custom[0];
			out.custom[1] = p.custom[1];
			out.custom[2] = p.custom[2];
			out.custom[3] = p.custom[3];
		}
	}
}

bool ParticlesStorage::particles_get_instance_data_3d(RID p_particles, LocalVector<ParticleInstanceData3D> &r_data) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, false);

	if (particles->mode != RS::PARTICLES_MODE_3D || particles->amount <= 0 || particles->cpu_instance_data_3d.is_empty()) {
		return false;
	}

	r_data = particles->cpu_instance_data_3d;
	return true;
}

bool ParticlesStorage::particles_get_instance_data_2d(RID p_particles, LocalVector<ParticleInstanceData2D> &r_data) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, false);

	if (particles->mode != RS::PARTICLES_MODE_2D || particles->amount <= 0 || particles->cpu_instance_data_2d.is_empty()) {
		return false;
	}

	r_data = particles->cpu_instance_data_2d;
	return true;
}

void ParticlesStorage::update_particles() {
	if (!particle_update_list.first()) {
		return;
	}

	RENDER_TIMESTAMP("Update GPUParticles GLES1");

	while (particle_update_list.first()) {
		Particles *particles = particle_update_list.first()->self();

		if (unlikely(!particles)) {
			continue;
		}

		particles->update_list.remove_from_list();
		particles->dirty = false;

		_particles_update_buffers(particles);

		if (particles->restart_request) {
			particles->prev_ticks = 0;
			particles->phase = 0;
			particles->prev_phase = 0;
			particles->clear = true;
			particles->restart_request = false;
		}

		if (particles->inactive && !particles->emitting) {
			continue;
		}

		if (particles->emitting) {
			if (particles->inactive) {
				particles->prev_ticks = 0;
				particles->phase = 0;
				particles->prev_phase = 0;
				particles->clear = true;
			}
			particles->inactive = false;
			particles->inactive_time = 0;
		} else {
			particles->inactive_time += particles->speed_scale * RSG::rasterizer->get_frame_delta_time();
			if (particles->inactive_time > particles->lifetime * 1.2) {
				particles->inactive = true;
				continue;
			}
		}

		int fixed_fps = 0;
		if (particles->fixed_fps > 0) {
			fixed_fps = particles->fixed_fps;
		}

		if (particles->clear && particles->pre_process_time > 0.0) {
			double frame_time = (fixed_fps > 0) ? (1.0 / fixed_fps) : (1.0 / 30.0);
			double todo = particles->pre_process_time;
			while (todo >= 0) {
				_particles_process(particles, frame_time);
				todo -= frame_time;
			}
		}

		double time_scale = MAX(particles->speed_scale, 0.0);

		if (fixed_fps > 0) {
			double frame_time = 1.0 / fixed_fps;
			double delta = RSG::rasterizer->get_frame_delta_time();
			if (delta > 0.1) {
				delta = 0.1;
			} else if (delta < 0.0) {
				delta = 0.0;
			}

			double todo = particles->frame_remainder + delta * time_scale;
			while (todo >= frame_time) {
				_particles_process(particles, frame_time);
				todo -= frame_time;
			}
			particles->frame_remainder = todo;
		} else {
			_particles_process(particles, RSG::rasterizer->get_frame_delta_time() * time_scale);
		}

		// Build CPU instance buffer
		if (particles->draw_order != RS::PARTICLES_DRAW_ORDER_VIEW_DEPTH && particles->transform_align != RS::PARTICLES_TRANSFORM_ALIGN_Z_BILLBOARD && particles->transform_align != RS::PARTICLES_TRANSFORM_ALIGN_Z_BILLBOARD_Y_TO_VELOCITY) {
			_particles_update_instance_buffer(particles, Vector3(0.0, 0.0, 0.0), Vector3(0.0, 0.0, 0.0));

			if (particles->draw_order == RS::PARTICLES_DRAW_ORDER_REVERSE_LIFETIME) {
				if (particles->mode == RS::PARTICLES_MODE_2D) {
					_particles_reverse_lifetime_sort<ParticleInstanceData2D>(particles->cpu_instance_data_2d);
				} else {
					_particles_reverse_lifetime_sort<ParticleInstanceData3D>(particles->cpu_instance_data_3d);
				}
			}
		}

		particles->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
	}
}

template <typename ParticleInstanceData>
void ParticlesStorage::_particles_reverse_lifetime_sort(LocalVector<ParticleInstanceData> &r_instance_data) {
	if (r_instance_data.is_empty()) {
		return;
	}
	SortArray<ParticleInstanceData, ParticleInstanceDataSort<ParticleInstanceData>> sorter{};
	sorter.sort(r_instance_data.ptr(), r_instance_data.size());
}

Dependency *ParticlesStorage::particles_get_dependency(RID p_particles) const {
	Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, nullptr);

	return &particles->dependency;
}

bool ParticlesStorage::particles_is_inactive(RID p_particles) const {
	const Particles *particles = particles_owner.get_or_null(p_particles);
	ERR_FAIL_NULL_V(particles, false);
	return !particles->emitting && particles->inactive;
}

/* PARTICLES COLLISION API */

RID ParticlesStorage::particles_collision_allocate() {
	return particles_collision_owner.allocate_rid();
}

void ParticlesStorage::particles_collision_initialize(RID p_rid) {
	particles_collision_owner.initialize_rid(p_rid, ParticlesCollision());
}

void ParticlesStorage::particles_collision_free(RID p_rid) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_rid);
	ERR_FAIL_NULL(particles_collision);

	particles_collision->dependency.deleted_notify(p_rid);
	particles_collision_owner.free(p_rid);
}

GLuint ParticlesStorage::particles_collision_get_heightfield_framebuffer(RID p_particles_collision) const {
    return 0;
}

void ParticlesStorage::particles_collision_set_collision_type(RID p_particles_collision, RS::ParticlesCollisionType p_type) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);

	if (p_type == particles_collision->type) {
		return;
	}

	particles_collision->type = p_type;
	particles_collision->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void ParticlesStorage::particles_collision_set_cull_mask(RID p_particles_collision, uint32_t p_cull_mask) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->cull_mask = p_cull_mask;
}

void ParticlesStorage::particles_collision_set_sphere_radius(RID p_particles_collision, real_t p_radius) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->radius = p_radius;
	particles_collision->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void ParticlesStorage::particles_collision_set_box_extents(RID p_particles_collision, const Vector3 &p_extents) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->extents = p_extents;
	particles_collision->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void ParticlesStorage::particles_collision_set_attractor_strength(RID p_particles_collision, real_t p_strength) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->attractor_strength = p_strength;
}

void ParticlesStorage::particles_collision_set_attractor_directionality(RID p_particles_collision, real_t p_directionality) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->attractor_directionality = p_directionality;
}

void ParticlesStorage::particles_collision_set_attractor_attenuation(RID p_particles_collision, real_t p_curve) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->attractor_attenuation = p_curve;
}

void ParticlesStorage::particles_collision_set_field_texture(RID p_particles_collision, RID p_texture) {
	WARN_PRINT_ONCE_ED("The Classic renderer does not support SDF collisions in 3D particle shaders");
}

void ParticlesStorage::particles_collision_height_field_update(RID p_particles_collision) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->dependency.changed_notify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void ParticlesStorage::particles_collision_set_height_field_resolution(RID p_particles_collision, RS::ParticlesCollisionHeightfieldResolution p_resolution) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	ERR_FAIL_INDEX(p_resolution, RS::PARTICLES_COLLISION_HEIGHTFIELD_RESOLUTION_MAX);

	if (particles_collision->heightfield_resolution == p_resolution) {
		return;
	}

	particles_collision->heightfield_resolution = p_resolution;
}

AABB ParticlesStorage::particles_collision_get_aabb(RID p_particles_collision) const {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL_V(particles_collision, AABB());

	switch (particles_collision->type) {
		case RS::PARTICLES_COLLISION_TYPE_SPHERE_ATTRACT:
		case RS::PARTICLES_COLLISION_TYPE_SPHERE_COLLIDE: {
			AABB aabb;
			aabb.position = -Vector3(1, 1, 1) * particles_collision->radius;
			aabb.size = Vector3(2, 2, 2) * particles_collision->radius;
			return aabb;
		}
		default: {
			AABB aabb;
			aabb.position = -particles_collision->extents;
			aabb.size = particles_collision->extents * 2;
			return aabb;
		}
	}
}

Vector3 ParticlesStorage::particles_collision_get_extents(RID p_particles_collision) const {
	const ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL_V(particles_collision, Vector3());
	return particles_collision->extents;
}

bool ParticlesStorage::particles_collision_is_heightfield(RID p_particles_collision) const {
	const ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL_V(particles_collision, false);
	return particles_collision->type == RS::PARTICLES_COLLISION_TYPE_HEIGHTFIELD_COLLIDE;
}

uint32_t ParticlesStorage::particles_collision_get_height_field_mask(RID p_particles_collision) const {
	const ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL_V(particles_collision, false);
	return particles_collision->heightfield_mask;
}

void ParticlesStorage::particles_collision_set_height_field_mask(RID p_particles_collision, uint32_t p_heightfield_mask) {
	ParticlesCollision *particles_collision = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL(particles_collision);
	particles_collision->heightfield_mask = p_heightfield_mask;
}

Dependency *ParticlesStorage::particles_collision_get_dependency(RID p_particles_collision) const {
	ParticlesCollision *pc = particles_collision_owner.get_or_null(p_particles_collision);
	ERR_FAIL_NULL_V(pc, nullptr);

	return &pc->dependency;
}

/* Particles collision instance */

RID ParticlesStorage::particles_collision_instance_create(RID p_collision) {
	ParticlesCollisionInstance pci;
	pci.collision = p_collision;
	return particles_collision_instance_owner.make_rid(pci);
}

void ParticlesStorage::particles_collision_instance_free(RID p_rid) {
	particles_collision_instance_owner.free(p_rid);
}

void ParticlesStorage::particles_collision_instance_set_transform(RID p_collision_instance, const Transform3D &p_transform) {
	ParticlesCollisionInstance *pci = particles_collision_instance_owner.get_or_null(p_collision_instance);
	ERR_FAIL_NULL(pci);
	pci->transform = p_transform;
}

void ParticlesStorage::particles_collision_instance_set_active(RID p_collision_instance, bool p_active) {
	ParticlesCollisionInstance *pci = particles_collision_instance_owner.get_or_null(p_collision_instance);
	ERR_FAIL_NULL(pci);
	pci->active = p_active;
}

#endif // GLES1_ENABLED
