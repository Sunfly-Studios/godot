/**************************************************************************/
/*  rasterizer_scene_batcher_common.h                                     */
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

/*
 * 3D BATCHER ARCHITECTURE:
 * The batcher has 5 Batch Lanes (BLs), and each lane is goverened by a Batch Lane Context (BLC).
 * Each BLC represents a distinct execution and memory strategy designed around a specific workload:
 *
 * [ Incoming Surface ]
 *          |
 *          +--> Deformed (Skeleton / BlendShapes), Particles, Extreme Bounds, init failure, or straight up disabled?
 *          |             |
 *          |             +--> (Yes) --> [ LANE 3: RSII (Render Single Item Immediate) ]
 *          |                            Bypasses the batcher entirely and renders immediately after batched passes.
 *          |
 *          v (No)
 * [ Record & Evaluate ]  --> Evaluates planar camera depth, 64-bit pipeline state hash, mesh identity,
 *          |                 world-space bounds, and frame-to-frame motion with temporal hysteresis
 *          |                 (holding dynamic status across a short stationary cooldown so fixed-timestep
 *          |                 physics or intermittent animation never thrashes static cache hashes).
 *          v
 * [  Sort  &  Reorder ]  --> Opaque:      Grouped by pipeline state, lane, and mesh identity, then sorted
 *          |                              FTB (front-to-back) to maximise early-Z rejection.
 *          |                 Transparent: Sorted BTF (back-to-front) by depth, followed by a bounded spatial
 *          |                              look-ahead pass that reunites matching states across non-overlapping
 *          |                              bounds without introducing alpha-sorting artifacts.
 *          v
 * [ Stage 1: Joining  ]  --> Builds lightweight logical groups before touching any GPU memory:
 *          |                 - Classifies transform complexity (identity, translate, orthogonal, uniform, general)
 *          |                   and precomputes normal cofactors once per instance.
 *          |                 - Accumulates required vertex attribute tiers and rolling content hashes for
 *          |                   cross-frame VBO reuse.
 *          |                 - Enforces homogeneous mesh grouping for static loops, while allowing heterogeneous
 *          |                   meshes sharing pipeline state to merge in both static BRI cells and multi-mesh
 *          |                   matrix palette batches.
 *          v
 * [ Stage 2: Dispatch ]  --> Routes each logical group into one of the 4 BLs:
 *          |
 *          +--> [ LANE 1: BRI (Batch Render Items - World-Space Static Merge) ]
 *          |    Strategy: CPU-baked world-space geometry packed into a persistent VBO pool, with multi-item
 *          |              groups compacted in-place into cell-local 16-bit quantised positions reconstructed
 *          |              by a uniform dequantisation matrix on the GPU.
 *          |    Context:  Multiple static small/medium meshes sharing material and shader state.
 *          |    Why:      When objects stay still, both the CPU world-space vertex cache and the GPU VBO slot
 *          |              cache hit every frame. Merging many distinct meshes into a single draw call with zero
 *          |              per-frame transforms or uploads, using the smallest vertex layout tier and quantised
 *          |              position bandwidth the batch needs.
 *          |
 *          +--> [ LANE 2: SMDD (Single Mesh Direct Draw - Isolated Singletons) ]
 *          |    Strategy: Direct native static VBO/IBO bind with a single hardware-transformed draw call.
 *          |    Context:  Isolated single-instance meshes (static or moving) that cannot join with neighbours.
 *          |    Why:      Acts as the shock absorber for BRI and MPI. Copying an isolated mesh into a staging
 *          |              buffer or replicating it into a palette template wastes CPU and VRAM. Drawing its
 *          |              native buffer directly pays zero staging cost.
 *          |
 *          +--> [ LANE 4: SMSG (Same Mesh State Grouping - Heavy Repeated Meshes) ]
 *          |    Strategy: Bind material, shader, and native static buffers once. The loop hardware transforms.
 *          |    Context:  Repeated heavy meshes above the dynamic vertex limit, coloured MultiMeshes, and
 *          |              MPI fallbacks on hardware without matrix palette support.
 *          |    Why:      Acts as the shock absorber for RSII. Replicating heavy geometry multiple times into
 *          |              a VBO wastes VRAM. Keeping the mesh bound once while streaming per-instance transforms
 *          |              eliminates redundant state and buffer binds.
 *          |
 *          +--> [ LANE 5: MPI (Matrix Palette Instancing - Pseudo-Hardware Instancing) ]
 *               Strategy: Decouples geometry lifetime from transform lifetime. Packs a reusable local-space
 *                         template VBO tagged with per-vertex matrix indices, and streams only active transforms
 *                         per frame into a hardware/uniform matrix palette. Supports both homogeneous repeated
 *                         instances, and heterogeneous groups of distinct small/medium moving meshes sharing
 *                         a material (also called Multi-Mesh MPI for simplicity).
 *               Context:  Homogeneous and heterogeneous moving small/medium meshes, eligible MultiMeshes, and
 *                         repeated meshes whose shaders restrict CPU vertex baking.
 *               Why:      Acts as the shock absorber between BRI and SMSG. Because templates are cached under
 *                         transform-invariant, pass-agnostic keys, they are uploaded once and shared across
 *                         compatible passes (such as shadow/depth or opaque/transparent) even when every
 *                         instance moves or frustum-culling changes the visible count (handled via sub-draw
 *                         slicing or degenerate palette zeroing). On hardware that does not expose matrix
 *                         palettes (such as desktop OpenGL 1.x), Stage 2 transparently demotes homogeneous runs
 *                         to SMSG, and heterogeneous runs to BRI.
 *
 * MULTI-PASS REPLAY:
 * During secondary passes (GLES1 additive light chunks and shadow projections, GLES2 multi-directional
 * light replays, or UV2 lightmap baking), the batcher skips recording, sorting, and VBO packing entirely,
 * replaying the established batch list (BLs 1, 2, 4, and 5) and bypassed items (BL 3) directly
 * against the new pass state.
 *
 * 64-BIT STATE HASHING:
 * Inspired by Christer Ericson's "Order your graphics draw calls around!" Blog post,
 * the pipeline state is packed from most expensive to change (MSB) to least expensive (LSB) so standard
 * ascending sorts naturally minimise driver state churn:
 *
 *  63          52 51                  32 31          31 30                  16 15                  0
 *  +-------------+----------------------+--------------+----------------------+--------------------+
 *  |  Shader ID  |      Material ID     | Has Texture  |  Instance Base Type  | Primitive Topology |
 *  +-------------+----------------------+--------------+----------------------+--------------------+
 *
 * - Bits 63-52: Shader version (and cull/depth state mask in GLES1) (12 bits).
 * - Bits 51-32: Material identity (canonical material ID, texture bindings, uniform state, and lightmap instance/slice hashes) (20 bits).
 * - Bit  31   : Texture presence flag (1 bit).
 * - Bits 30-16: Instance base type (masked out during heterogeneous BRI joining) (15 bits).
 * - Bits 15-0 : Primitive topology (16 bits).
 *
 * DESIGNED FOR FAILURE:
 * No, this does not mean the batcher is built to not work. Instead, it means every optimization tier is
 * treated as a revocable privilege rather than a mandatory invariant. Graphics drivers (especially older ones)
 * fails in many ways all unpredictable: missing extensions, silent out-of-memory errors, tight
 * vertex-attribute or element ceilings, and exhausted staging pools. Rather than crashing, leaking state,
 * or dropping geometry when a constraint is hit, the batcher enforces transactional rollbacks and steps
 * down a deterministic demotion ladder until the draw succeeds:
 *
 *    [ LANE 5: MPI ]
 *           |
 *           +--> Palette unsupported, capacity < 2, staging full, or OOM?
 *           v
 *    [ LANE 1: BRI ]
 *           |
 *           +--> Dynamic vertex cap exceeded, VRAM budget full, or upload/draw failure?
 *           v
 *    [ LANE 4: SMSG ] / [ LANE 2: SMDD ]
 *           |
 *           +--> Static buffers unavailable, unsupported index width, or draw failure?
 *           v
 *    [ LANE 3: RSII ] (Guaranteed baseline)
 *
 * At each rung, failure is contained locally:
 * - Pre-flight admission filters out deformed geometry, extreme bounds, and uninitialized
 *   staging states before any GPU memory is touched.
 * - Stage 1 pool exhaustion rolls back the in-progress group to its last consistent boundary
 *   and hands remaining items to the immediate lane.
 * - Persistent VRAM caches require multi-frame stability before admission, reclaim aged-out
 *   slots into per-slab free-lists for best-fit in-place reuse, and recycle stale slabs under
 *   pressure. Transient overflow never corrupts persistent state, and client-memory wraparound
 *   automatically invalidates multi-pass replays.
 * - Demoted instanced or chunked surfaces are deduplicated on entry to the immediate lane so a
 *   fallback never results in double-drawn geometry.
 *
 */

#ifndef RASTERIZER_SCENE_BATCHER_COMMON_H
#define RASTERIZER_SCENE_BATCHER_COMMON_H

#include "core/os/os.h"
#include "core/templates/generational_handle.h"
#include "core/templates/local_vector.h"
#include "core/templates/sparse_set.h"
#include "drivers/rasterizer_common/batch/rasterizer_batcher_enum.h"
#include "rasterizer_scene_batcher_data.h"
#include "rasterizer_scene_batcher_debugger.h"
#include "rasterizer_scene_batcher_math.h"
#include "rasterizer_scene_batcher_types.h"
#include "drivers/rasterizer_common/rasterizer_array.h"
#include "drivers/rasterizer_common/rasterizer_asserts.h"
#include "core/config/project_settings.h"
#include "servers/rendering/renderer_scene_render.h"
#include "servers/rendering/rendering_server_globals.h"
#include "core/math/transform_3d.h"

template <typename T_API>
class RasterizerSceneBatcherCommon {
public:
	// Kept the constants here so that nothing else breaks

	// Batcher data types
	using BatchVector3 = SceneBatcher3D::BatchVector3;
	using BatchVector3Q = SceneBatcher3D::BatchVector3Q;
	using BatchVector4 = SceneBatcher3D::BatchVector4;
	using BatchVector2 = SceneBatcher3D::BatchVector2;
	using BatchColor = SceneBatcher3D::BatchColor;
	using BatchNormal = SceneBatcher3D::BatchNormal;
	using BatchTangent = SceneBatcher3D::BatchTangent;

	// Constants
	static constexpr uint64_t MASK_ID = SceneBatcher3D::MASK_ID;
	static constexpr uint64_t FNV1A_64_OFFSET_BASIS = SceneBatcher3D::FNV1A_64_OFFSET_BASIS;
	static constexpr uint32_t FNV1A_32_OFFSET_BASIS = SceneBatcher3D::FNV1A_32_OFFSET_BASIS;
	static constexpr uint64_t FNV1A_64_PRIME = SceneBatcher3D::FNV1A_64_PRIME;
	static constexpr uint32_t FNV1A_32_PRIME = SceneBatcher3D::FNV1A_32_PRIME;
	static constexpr uint32_t MAX_VERTICES_32 = SceneBatcher3D::MAX_VERTICES_32;
	static constexpr uint64_t MAX_VERTICES_64 = SceneBatcher3D::MAX_VERTICES_64;
	static constexpr float BRI_SPATIAL_CELL_SIZE = SceneBatcher3D::BRI_SPATIAL_CELL_SIZE;
	static constexpr float BRI_SPATIAL_CELL_INV_SIZE = SceneBatcher3D::BRI_SPATIAL_CELL_INV_SIZE;
	static constexpr uint32_t MAX_BRI_GROUP_VERTS = SceneBatcher3D::MAX_BRI_GROUP_VERTS;
	static constexpr uint32_t MAX_BRI_GROUP_ITEMS = SceneBatcher3D::MAX_BRI_GROUP_ITEMS;
	static constexpr uint32_t QUANT_POS_BYTE_DELTA = SceneBatcher3D::QUANT_POS_BYTE_DELTA;

	// Transforms
	using TransformMode3D = SceneBatcher3D::TransformMode3D;
	static constexpr TransformMode3D TM_3D_NONE = SceneBatcher3D::TM_3D_NONE;
	static constexpr TransformMode3D TM_3D_TRANSLATE = SceneBatcher3D::TM_3D_TRANSLATE;
	static constexpr TransformMode3D TM_3D_ORTHOGONAL = SceneBatcher3D::TM_3D_ORTHOGONAL;
	static constexpr TransformMode3D TM_3D_UNIFORM_SCALE = SceneBatcher3D::TM_3D_UNIFORM_SCALE;
	static constexpr TransformMode3D TM_3D_ALL = SceneBatcher3D::TM_3D_ALL;

	// Batch tiers
	using BatchVertex3DTier1 = SceneBatcher3D::BatchVertex3DTier1;
	using BatchVertex3DTier2 = SceneBatcher3D::BatchVertex3DTier2;
	using BatchVertex3DTier3 = SceneBatcher3D::BatchVertex3DTier3;
	using BatchVertex3DTier4 = SceneBatcher3D::BatchVertex3DTier4;
	using BatchVertex3DDepthMinimal = SceneBatcher3D::BatchVertex3DDepthMinimal;
	using BatchVertex3DDepthAlphaMinimal = SceneBatcher3D::BatchVertex3DDepthAlphaMinimal;
	using BatchVertex3D = SceneBatcher3D::BatchVertex3D;
	using BatchVertex3DInstanced = SceneBatcher3D::BatchVertex3DInstanced;
	using BatchVertex3DDepth = SceneBatcher3D::BatchVertex3DDepth;
	using BatchVertex3DDepthAlpha = SceneBatcher3D::BatchVertex3DDepthAlpha;

	// Batch data
	using Batch3D = SceneBatcher3D::Batch3D;
	using BSortItem3D = SceneBatcher3D::BSortItem3D;
	using BItemJoined3D = SceneBatcher3D::BItemJoined3D;
	using BItemRef3D = SceneBatcher3D::BItemRef3D;
	using BJoinCandidate3D = SceneBatcher3D::BJoinCandidate3D;
	using BatchLimits = SceneBatcher3D::BatchLimits;
	using CachedBatchSlot3D = SceneBatcher3D::CachedBatchSlot3D;
	using CachedSlotLocation3D = SceneBatcher3D::CachedSlotLocation3D;
	using VBOPool = SceneBatcher3D::VBOPool;
	using PositionalLightCullData = SceneBatcher3D::PositionalLightCullData;

	// Main batcher data
	using BatchData3D = SceneBatcher3D::BatchData3D;
	BatchData3D bdata;

	// Visual debugger state collector
	SceneBatcher3D::RasterizerSceneBatcherDebugger batcher_debugger;

	struct RenderItemState3D {
		void reset() {
			current_state_hash = 0;
			current_material_data = nullptr;
			consumed_uniform_vectors = 0;
			matrix_palette_count = 0;
			current_primitive = RS::PRIMITIVE_MAX;
			curr_batch = nullptr;
			last_modulate.set_white();
			current_mesh_id = 0;
			current_surface_index = 0;
		}
		uint64_t current_state_hash;
		typename T_API::MaterialData *current_material_data;
		uint32_t consumed_uniform_vectors;
		uint32_t matrix_palette_count;
		RS::PrimitiveType current_primitive;
		Batch3D *curr_batch;
		BatchColor last_modulate;
		uint32_t current_mesh_id;
		uint32_t current_surface_index;
	} _render_item_state;

private:
	// CRTP Cast to get the driver-specific Scene
	typename T_API::Scene *get_this();
	const typename T_API::Scene *get_this() const;

protected:
	// Batch functions
	void batch_constructor();
	void batch_initialize();
	void batch_scene_begin();
	void batch_scene_end();

	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	void batch_scene_render_items(T_SURFACE **p_surfaces, int p_count, const Transform3D &p_camera_transform, bool p_transparent, bool p_replay = false);

	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	void batch_debugger_record_immediate_pass(T_SURFACE **p_surfaces, int p_count, bool p_replay);

	template <class T_SURFACE>
	void record_items(T_SURFACE **p_surfaces, int p_count, const Transform3D &p_camera_transform, bool p_transparent);

	struct SortOpaque { // FTB sorting
		_FORCE_INLINE_ bool operator()(const BSortItem3D &A, const BSortItem3D &B) const {
			if (A.priority != B.priority) {
				return A.priority < B.priority;
			}
			const uint64_t masked_a = A.state_hash & MASK_ID;
			const uint64_t masked_b = B.state_hash & MASK_ID;
			if (masked_a != masked_b) {
				return masked_a < masked_b;
			}
			if (A.use_static_vbo_loop != B.use_static_vbo_loop) {
				return !A.use_static_vbo_loop;
			}
			if (A.use_mpi != B.use_mpi) {
				return !A.use_mpi;
			}
			if (A.use_static_vbo_loop || A.use_mpi) {
				if (A.state_hash != B.state_hash) {
					return A.state_hash < B.state_hash;
				}
				if (A.mesh_id != B.mesh_id) {
					return A.mesh_id < B.mesh_id;
				}
				if (A.surface_index != B.surface_index) {
					return A.surface_index < B.surface_index;
				}
				return A.depth < B.depth;
			}
			if (A.is_dynamic != B.is_dynamic) {
				return !A.is_dynamic;
			}
			if (A.spatial_cell_id != B.spatial_cell_id) {
				return A.spatial_cell_id < B.spatial_cell_id;
			}
			if (A.light_pair_hash != B.light_pair_hash) {
				return A.light_pair_hash < B.light_pair_hash;
			}
			if (A.mesh_id != B.mesh_id) {
				return A.mesh_id < B.mesh_id;
			}
			if (A.surface_index != B.surface_index) {
				return A.surface_index < B.surface_index;
			}
			return reinterpret_cast<uintptr_t>(A.item) < reinterpret_cast<uintptr_t>(B.item);
		}
	};

	struct SortTransparent { // BTF sorting
		_FORCE_INLINE_ bool operator()(const BSortItem3D &A, const BSortItem3D &B) const {
			if (A.priority != B.priority) {
				return A.priority < B.priority;
			}
			return A.depth > B.depth;
		}
	};

	// Sort functions
	void sort_items(bool p_transparent);
	bool _sort_items_match_3d(const BSortItem3D &p_a, const BSortItem3D &p_b) const;
	bool sort_items_from_3d(int p_start);

	// Join, prefill and flush functions
	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	void join_sorted_items(bool p_transparent);

	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	void join_and_flush_sorted_items(bool p_transparent);

	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	bool try_join_item(BItemJoined3D *p_curr_joined, const BJoinCandidate3D &p_candidate, const RenderItemState3D &p_ris);

	template <BatcherEnums::PassMode p_pass_mode, class T_SURFACE>
	bool prefill_joined_item(const BItemRef3D &p_ref, bool p_use_hardware_transform, uint32_t p_item_index, uint32_t p_joined_flags);

	template <class T_SURFACE>
	void flush_render_batches(typename T_API::MaterialData *p_material_data, RS::PrimitiveType p_primitive, Batch3D &p_batch, bool p_transparent, uint64_t p_content_hash = 0);

	// Render or bypass functions
	template <class T_SURFACE>
	void render_bypassed_items(bool p_transparent);

	template <class T_SURFACE>
	void _bypass_surface(T_SURFACE *p_surface, float p_depth, bool p_transparent);

	template <bool p_render_now, class T_SURFACE>
	void _demote_item_refs_to_bypass(uint32_t p_first_ref, uint32_t p_num_refs, bool p_transparent);

	template <class T_SURFACE>
	void _demote_batch_to_static_or_bypass(Batch3D &p_batch, typename T_API::MaterialData *p_material_data, RS::PrimitiveType p_primitive, bool p_transparent);

	// Software transforms
	void _software_transform_vertex(BatchVector3 &r_v, const Transform3D &p_tr) const;
	void _software_transform_normal(BatchNormal &r_n, const Transform3D &p_tr) const;
	void _software_transform_normal_precomputed(BatchNormal &r_n, const Basis &p_cofactor) const;
	void _calculate_draw_call_cost_or_flush(Batch3D &p_batch, bool p_was_cached_vbo = false) const;

	// Others
	uint32_t _get_effective_dynamic_vertex_limit() const;
	bool _should_use_static_vbo_loop(uint32_t p_base_verts, uint32_t p_base_indices, uint32_t p_instances, bool p_is_multimesh, bool p_is_strip, uint32_t p_surf_flags) const;
	bool _should_use_mpi(uint32_t p_base_verts, uint32_t p_base_indices, uint32_t p_instances, bool p_is_multimesh, bool p_is_strip, bool p_is_dynamic, uint32_t p_surf_flags) const;
	uint32_t _compute_mpi_palette_capacity(uint32_t p_base_verts, uint32_t p_base_indices, bool p_is_strip) const;
	
	// Utilities

	// Router through our centralised batcher namespace
	_FORCE_INLINE_ static TransformMode3D _find_transform_mode_3d(const Transform3D &p_tr, float *r_inv_scale = nullptr) {
		return SceneBatcher3D::_find_transform_mode_3d(p_tr, r_inv_scale);
	}
	_FORCE_INLINE_ static Basis _compute_normal_cofactor(const Basis &p_basis) {
		return SceneBatcher3D::_compute_normal_cofactor(p_basis);
	}
	_FORCE_INLINE_ static void _batch_apply_owner_winding_flip(uint8_t *RESTRICT r_flip_dst, int p_instances, bool p_use_hardware_transform, bool p_owner_flip_winding, RS::PrimitiveType p_primitive) {
		SceneBatcher3D::_batch_apply_owner_winding_flip(r_flip_dst, p_instances, p_use_hardware_transform, p_owner_flip_winding, p_primitive);
	}
	_FORCE_INLINE_ static PositionalLightCullData _make_positional_light_cull_data(const Vector3 &p_position, const Vector3 &p_forward_dir, float p_inv_radius, float p_cos_angle, float p_sin_angle, bool p_is_spot) {
		return SceneBatcher3D::_make_positional_light_cull_data(p_position, p_forward_dir, p_inv_radius, p_cos_angle, p_sin_angle, p_is_spot);
	}
	_FORCE_INLINE_ static bool _sphere_intersects_aabb(const Vector3 &p_center, float p_radius_sq, const AABB &p_aabb) {
		return SceneBatcher3D::_sphere_intersects_aabb(p_center, p_radius_sq, p_aabb);
	}
	_FORCE_INLINE_ static bool _positional_light_intersects_aabb(const PositionalLightCullData &p_light, const AABB &p_aabb) {
		return SceneBatcher3D::_positional_light_intersects_aabb(p_light, p_aabb);
	}
	_FORCE_INLINE_ static uint32_t _hash_transform_3d(const Transform3D &p_tr) {
		return SceneBatcher3D::_hash_transform_3d(p_tr);
	}
	_FORCE_INLINE_ static uint64_t _fnv1a_64_mix(uint64_t p_hash, uint64_t p_val) {
		return SceneBatcher3D::_fnv1a_64_mix(p_hash, p_val);
	}

	_FORCE_INLINE_ uint64_t _compute_spatial_cell_id(const AABB &p_aabb) const;

	// Evaluates whether appending a non-MultiMesh item to an active BRI group
	// would exceed the bounded per-group vertex or item count cap.
	_FORCE_INLINE_ bool _exceeds_bri_group_cap(const BItemJoined3D &p_joined, uint32_t p_incoming_verts, bool p_is_multimesh) const;

	// Compacts staged float32 world-space BRI vertices in-place into cell-local
	// 16-bit GL_SHORT positions.
	_FORCE_INLINE_ bool _compact_quantized_bri_vertices(Batch3D &r_batch);

	_FORCE_INLINE_ void _prepare_unit_vertices_for_fvf(BatcherEnums::FVF p_fvf, bool p_quantized = false);

	template <BatcherEnums::PassMode p_pass_mode>
	_FORCE_INLINE_ uint32_t _get_appropiate_batch_vertex_tier(uint32_t p_surf_flags);

public:
	Batch3D *_batch_request_new(bool p_blank = true);
};

// Include the template implementation inline
#include "rasterizer_scene_batcher_common.inc"

#endif // RASTERIZER_SCENE_BATCHER_COMMON_H
