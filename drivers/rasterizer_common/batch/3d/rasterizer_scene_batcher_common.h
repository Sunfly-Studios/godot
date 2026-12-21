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
 * 3D SCENE BATCHER EXECUTION ARCHITECTURE:
 * The batcher is divided into 5 paths or "lanes", where each lane represents a
 * distinct execution and memory strategy designed around a specific workload:
 *
 * [ Incoming Surface ]
 *          |
 *          +--> Deformed (Skeleton / BlendShapes), Particles, Extreme Bounds, unsupported static fallback, or straight up disabled?
 *          |             |
 *          |             +--> (Yes) --> [ LANE 3: RSII (Render Single Item Immediate) ]
 *          |                            Bypasses the batcher entirely and renders immediately after batched passes.
 *          |
 *          v (No)
 * [ Record & Evaluate ]  --> Evaluates planar camera depth, 64-bit pipeline state hash, mesh identity,
 *          |                 world-space bounds, and frame-to-frame motion to determine lane eligibility.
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
 *          |                 - Enforces homogeneous mesh grouping for static loops and matrix palette instancing,
 *          |                   while allowing heterogeneous meshes sharing a material to merge in the dynamic lane.
 *          v
 * [ Stage 2: Dispatch ]  --> Routes each logical group into one of the 4 batched lanes:
 *          |
 *          +--> [ LANE 1: BRI (Batch Render Items - World-Space Static Merge) ]
 *          |    Strategy: CPU-baked world-space geometry packed into a dynamic VBO pool.
 *          |    Target:   Multiple static small/medium meshes sharing material and shader state.
 *          |    Why:      When objects stay still, both the CPU world-space vertex cache and the GPU VBO slot
 *          |              cache hit every frame. Merging many distinct meshes into a single draw call with zero
 *          |              per-frame transforms or uploads, using the smallest vertex layout tier the batch needs.
 *          |
 *          +--> [ LANE 2: SMDD (Single Mesh Direct Draw - Isolated Singletons) ]
 *          |    Strategy: Direct native static VBO/IBO bind with a single hardware-transformed draw call.
 *          |    Target:   Isolated single-instance meshes (static or moving) that cannot join with neighbours.
 *          |    Why:      Acts as the shock absorber for BRI and MPI. Copying an isolated mesh into a staging
 *          |              buffer or replicating it into a palette template wastes CPU and VRAM. Drawing its
 *          |              native buffer directly pays zero staging cost.
 *          |
 *          +--> [ LANE 4: SMSG (Same Mesh State Grouping - Heavy Repeated Meshes) ]
 *          |    Strategy: Bind material, shader, and native static buffers once. The loop hardware transforms.
 *          |    Target:   Repeated heavy meshes above the dynamic vertex limit, coloured MultiMeshes, and
 *          |              MPI fallbacks (for GLES1) on hardware without matrix palette support.
 *          |    Why:      Acts as the shock absorber for RSII. Replicating heavy geometry multiple times into
 *          |              a VBO wastes VRAM. Keeping the mesh bound once while streaming per-instance transforms
 *          |              eliminates redundant state and buffer binds.
 *          |
 *          +--> [ LANE 5: MPI (Matrix Palette Instancing - Pseudo-Hardware Instancing) ]
 *               Strategy: Decouples geometry lifetime from transform lifetime. Packs a reusable local-space
 *                         template VBO tagged with per-vertex matrix indices, and streams only active transforms
 *                         per frame into a hardware/uniform matrix palette.
 *               Target:   Homogeneous moving small/medium meshes, eligible MultiMeshes, and repeated meshes
 *                         whose shaders restrict CPU vertex baking.
 *               Why:      Acts as the shock absorber between BRI and SMSG. Because the template VBO is cached
 *                         under a transform-invariant key, it is uploaded once and reused even when every
 *                         instance moves or frustum-culling changes the visible count (handled via sub-draw
 *                         slicing). On GLES1 hardware that does not expose matrix palettes (such as desktop
 *                         OpenGL 1.x), Stage 2 transparently demotes these runs to SMSG.
 *
 * MULTI-PASS REPLAY:
 * During secondary passes (GLES1 additive light chunks and shadow projections, GLES2 multi-directional
 * light replays, or UV2 lightmap baking), the batcher skips recording, sorting, and VBO packing entirely,
 * replaying the established batch list (Lanes 1, 2, 4, and 5) and bypassed items (Lane 3) directly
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
 * - Persistent VRAM caches require multi-frame stability before admission and recycle stale
 *   slabs under pressure. Transient overflow never corrupts persistent state, and client-memory
 *   wraparound automatically invalidates multi-pass replays.
 * - Demoted instanced or chunked surfaces are deduplicated on entry to the immediate lane so a
 *   fallback never results in double-drawn geometry.
 *
 */

#ifndef RASTERIZER_SCENE_BATCHER_COMMON_H
#define RASTERIZER_SCENE_BATCHER_COMMON_H

#include "core/os/os.h"
#include "core/object/object_soa_pool.h"
#include "core/templates/flat_map.h"
#include "core/templates/generational_handle.h"
#include "core/templates/local_vector.h"
#include "core/templates/sparse_set.h"
#include "drivers/rasterizer_common/batch/rasterizer_batcher_enum.h"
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
	using BatchLimits = SceneBatcher3D::BatchLimits;
	using CachedBatchSlot3D = SceneBatcher3D::CachedBatchSlot3D;
	using CachedSlotLocation3D = SceneBatcher3D::CachedSlotLocation3D;
	using VBOPool = SceneBatcher3D::VBOPool;
	using PositionalLightCullData = SceneBatcher3D::PositionalLightCullData;

	// Main batcher data
	struct BatchData3D {
		BatchData3D() {
			reset_scene();
			is_initialized = false;
			replay_valid = false;
			client_buffer_wrapped = false;
			settings_use_batching = true;
			settings_use_single_mesh_draw = true;
			settings_dynamic_vertex_limit = 1024;
			settings_bri_spatial_cell_size = BRI_SPATIAL_CELL_SIZE;
			settings_bri_spatial_cell_inv_size = BRI_SPATIAL_CELL_INV_SIZE;
			settings_max_bri_group_verts = MAX_BRI_GROUP_VERTS;
			settings_item_reordering_lookahead = 4;
			settings_colored_vertex_format_threshold = 0.25f;
			dynamic_upload_accumulator = 0;
			dynamic_upload_threshold_bytes = 0;
			draw_call_accumulator = 0;
			max_batch_draw_call_count = 0;
			current_vbo_byte_offset = 0;
			current_ibo_byte_offset = 0;
			use_colored_vertices = false;
		}

		BatchLimits hardware_limits;
		bool is_initialized = false;
		bool replay_valid = false;
		bool client_buffer_wrapped = false;

		void reset_scene() {
			reset_flush();
			batches.reset();
			items_joined.reset();
			item_refs.reset();
			bypassed_opaque_items.clear();
			bypassed_transparent_items.clear();
			sort_items.reset();
			fvf = BatcherEnums::FVF_3D_TIER1_BASE;
			replay_valid = false;
			client_buffer_wrapped = false;
			transient_ring_advances_in_pass = 0;
			client_vbo_retain.clear();
			client_ibo_retain.clear();
		}

		void reset_flush() {
			unit_vertices.prepare(unit_vertices.get_unit_size_bytes());
			indices.reset();
			total_verts = 0;
			total_indices = 0;
			total_color_changes = 0;
			use_colored_vertices = false;
		}

		static constexpr uint32_t TRANSIENT_RING_SIZE = 6;
		static constexpr uint32_t SOFT_PERSISTENT_VBO_POOLS = 32; // in slab count
		static constexpr uint32_t HARD_PERSISTENT_VBO_POOLS = 96; // in slab count
		static constexpr uint64_t PERSISTENT_POOL_EVICT_AGE_FRAMES = 30;

		VBOPool transient_vbo_ring[TRANSIENT_RING_SIZE];
		uint32_t transient_ring_frame_index = 0;
		uint32_t transient_ring_advances_in_pass = 0;
		uint32_t transient_vbo_byte_offset = 0;
		uint32_t transient_ibo_byte_offset = 0;

		LocalVector<VBOPool> vbo_pool;
		FlatMap<uint64_t, CachedSlotLocation3D> vbo_slot_lookup;
		// Admission trackers: a BRI batch hash must appear in two
		// consecutive frames before being admitted into the persistent pool.
		FlatMap<uint64_t, uint8_t> prev_frame_cache_candidates;
		FlatMap<uint64_t, uint8_t> curr_frame_cache_candidates;
		uint32_t current_vbo_index = 0;
		uint32_t current_vbo_byte_offset = 0;
		uint32_t current_ibo_byte_offset = 0;
		uint32_t current_vbo_slot_index = 0;

		void advance_transient_ring() {
			transient_ring_frame_index = (transient_ring_frame_index + 1U) % TRANSIENT_RING_SIZE;
			transient_vbo_byte_offset = 0;
			transient_ibo_byte_offset = 0;
		}

		bool should_admit_to_persistent_pool(uint64_t p_content_hash) {
			if (p_content_hash == 0) {
				return false;
			}
			curr_frame_cache_candidates.insert(p_content_hash, 1);
			return prev_frame_cache_candidates.find(p_content_hash) != nullptr;
		}

		void advance_persistent_admission_frame() {
			// Rotates candidate sets at frame end so frame N's candidates become frame N+1's history.
			SWAP(prev_frame_cache_candidates, curr_frame_cache_candidates);
			curr_frame_cache_candidates.clear();
		}

		int find_stale_vbo_pool(uint64_t p_current_frame) const {
			int lru_idx = -1;
			uint64_t oldest_frame = UINT64_MAX;
			for (uint32_t i = 0; i < vbo_pool.size(); i++) {
				if (
					vbo_pool[i].gl_vertex_buffer != 0 &&
					vbo_pool[i].gl_index_buffer != 0 &&
					p_current_frame > vbo_pool[i].last_used_frame &&
					(p_current_frame - vbo_pool[i].last_used_frame) >= PERSISTENT_POOL_EVICT_AGE_FRAMES &&
					vbo_pool[i].last_used_frame < oldest_frame
				) {
					oldest_frame = vbo_pool[i].last_used_frame;
					lru_idx = static_cast<int>(i);
				}
			}
			return lru_idx;
		}

		int find_lru_vbo_pool_prev_frame(uint64_t p_current_frame) const {
			int lru_idx = -1;
			uint64_t oldest_frame = UINT64_MAX;
			for (uint32_t i = 0; i < vbo_pool.size(); i++) {
				if (
					vbo_pool[i].gl_vertex_buffer != 0 &&
					vbo_pool[i].gl_index_buffer != 0 &&
					vbo_pool[i].last_used_frame < p_current_frame &&
					vbo_pool[i].last_used_frame < oldest_frame
				) {
					oldest_frame = vbo_pool[i].last_used_frame;
					lru_idx = static_cast<int>(i);
				}
			}
			return lru_idx;
		}

		void clear_pool_cached_slots(uint32_t p_pool_index, uint32_t p_from_slot = 0) {
			if (p_pool_index >= vbo_pool.size()) {
				return;
			}
			LocalVector<CachedBatchSlot3D> &slots = vbo_pool[p_pool_index].cached_slots;
			if (p_from_slot >= slots.size()) {
				return;
			}
			for (uint32_t s = p_from_slot; s < slots.size(); s++) {
				const uint64_t h = slots[s].content_hash;
				if (h != 0) {
					const CachedSlotLocation3D *loc = vbo_slot_lookup.find(h);
					if (loc && loc->pool_index == p_pool_index && loc->slot_index == s) {
						vbo_slot_lookup.erase(h);
					}
				}
			}
			if (p_from_slot == 0) {
				slots.clear();
			} else {
				slots.resize(p_from_slot);
			}
		}

		void invalidate_vbo_cache() {
			for (uint32_t i = 0; i < vbo_pool.size(); i++) {
				vbo_pool[i].cached_slots.clear();
			}
			current_vbo_index = 0;
			current_vbo_byte_offset = 0;
			current_ibo_byte_offset = 0;
			current_vbo_slot_index = 0;
			vbo_slot_lookup.clear();
			prev_frame_cache_candidates.clear();
			curr_frame_cache_candidates.clear();
			replay_valid = false;
		}

		uint32_t max_vertices;
		uint32_t max_indices;

		// Batching settings

		// How many TOTAL vertices does a model have that can be
		// safely batched?
		// Default: 1024, maximum: 2048.
		uint32_t settings_dynamic_vertex_limit;

		// World-space 2D (XZ) grid size (in metres) for static BRI spatial bucketing.
		// Default: 64.0
		float settings_bri_spatial_cell_size;
		float settings_bri_spatial_cell_inv_size;

		// Per-group vertex cap for heterogeneous BRI batches.
		// Default: 8192
		uint32_t settings_max_bri_group_verts;

		// Controls the heuristic to evaluate neighbours, which
		// then its used to swap them and prevent batch breaks.
		// Default: 4
		int settings_item_reordering_lookahead;

		// Self-explanatory
		// Default: true
		bool settings_use_batching;

		// Controls whether single-item 3D batches bypass dynamic VBO staging
		// and draw directly from the mesh's static buffers inside the batcher.
		// Default: true
		bool settings_use_single_mesh_draw;

		// Ratio of colour state changes to joined items above which Tier 1 batches
		// dynamically promote to tier 2 colour or FVF_3D_TIER2_COLOR.
		float settings_colored_vertex_format_threshold;
		bool use_colored_vertices;

		// Accumulators
		uint32_t dynamic_upload_accumulator;
		uint32_t dynamic_upload_threshold_bytes;
		uint32_t draw_call_accumulator;
		uint32_t max_batch_draw_call_count;
		uint32_t total_color_changes;

		BatcherEnums::FVF fvf;

		RasterizerUnitArray<uint8_t> unit_vertices;
		RasterizerArray<uint16_t> indices;
		LocalVector<uint8_t> client_vbo_retain;
		LocalVector<uint8_t> client_ibo_retain;

		RasterizerArray<Batch3D> batches;
		RasterizerArray<BItemJoined3D> items_joined;
		RasterizerArray<BItemRef3D> item_refs;
		RasterizerArray<BSortItem3D> sort_items;

		LocalVector<void *> bypassed_opaque_items;
		LocalVector<BSortItem3D> bypassed_transparent_items;

		// SoA pre-computed workspace for MultiMesh / software transform passes:
		// Stream 0: World/Instance Transform3D
		// Stream 1: Cofactor (inverse-transpose) Basis for normal/tangent transformation
		// Stream 2: Pre-quantized BatchColor
		// Stream 3: TransformMode3D fast-path tag
		// Stream 4: Negative-determinant winding flip flag (0 or 1)
		ObjectSOAPool<Transform3D, Basis, BatchColor, TransformMode3D, uint8_t> multimesh_xform_soa;

		uint32_t total_verts;
		uint32_t total_indices;

		BatcherEnums::PassMode pass_mode;
	} bdata;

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

	template <class T_SURFACE>
	bool try_join_item(T_SURFACE *p_surface, RenderItemState3D &r_ris);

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

	_FORCE_INLINE_ uint64_t _compute_spatial_cell_id(const AABB &p_aabb) const {
		const Vector3 center = p_aabb.position + (p_aabb.size * 0.5f);
		const int32_t cx = static_cast<int32_t>(Math::floor(center.x * bdata.settings_bri_spatial_cell_inv_size));
		const int32_t cz = static_cast<int32_t>(Math::floor(center.z * bdata.settings_bri_spatial_cell_inv_size));
		uint64_t h = FNV1A_64_OFFSET_BASIS;
		h = _fnv1a_64_mix(h, static_cast<uint64_t>(static_cast<uint32_t>(cx)));
		h = _fnv1a_64_mix(h, static_cast<uint64_t>(static_cast<uint32_t>(cz)));
		return h;
	}

	// Evaluates whether appending a non-MultiMesh item to an active BRI group
	// would exceed the bounded per-group vertex or item count cap.
	_FORCE_INLINE_ bool _exceeds_bri_group_cap(const BItemJoined3D &p_joined, uint32_t p_incoming_verts, bool p_is_multimesh) const {
		if (p_is_multimesh || (p_joined.flags & BatcherEnums::BTF_3D_USES_INSTANCING) != 0) {
			return false;
		}
		return (
			p_joined.num_item_refs >= MAX_BRI_GROUP_ITEMS ||
			(p_joined.total_verts + p_incoming_verts) > bdata.settings_max_bri_group_verts
		);
	}

	_FORCE_INLINE_ void _prepare_unit_vertices_for_fvf(BatcherEnums::FVF p_fvf) {
		switch (p_fvf) {
			case BatcherEnums::FVF_UNBATCHED:
			case BatcherEnums::FVF_3D_SAME_MESH_LOOP:
				break;
			case BatcherEnums::FVF_3D_DEPTH_MINIMAL:
			case BatcherEnums::FVF_DEPTH_ONLY:
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DDepthMinimal));
				break;
			case BatcherEnums::FVF_3D_DEPTH_ALPHA_MINIMAL:
			case BatcherEnums::FVF_DEPTH_ALPHA:
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DDepthAlphaMinimal));
				break;
			case BatcherEnums::FVF_3D_TIER1_BASE:
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier1));
				break;
			case BatcherEnums::FVF_3D_TIER2_COLOR:
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier2));
				break;
			case BatcherEnums::FVF_3D_TIER3_TANGENT:
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier3));
				break;
			case BatcherEnums::FVF_3D_TIER4_PALETTE:
			case BatcherEnums::FVF_3D_PALETTE_INSTANCED:
			case BatcherEnums::FVF_INSTANCED:
			case BatcherEnums::FVF_REGULAR:
			default:
				bdata.unit_vertices.prepare(sizeof(BatchVertex3DTier4));
				break;
		}
	}

	template <BatcherEnums::PassMode p_pass_mode>
	_FORCE_INLINE_ uint32_t _get_appropiate_batch_vertex_tier(uint32_t p_surf_flags) {
		uint32_t appropiate_batch_tier = sizeof(BatchVertex3DTier1);
		if constexpr (p_pass_mode == BatcherEnums::PASS_MODE_SHADOW || p_pass_mode == BatcherEnums::PASS_MODE_DEPTH) {
			if (p_surf_flags & BatcherEnums::BTF_3D_USES_ALPHA_CLIP) {
				appropiate_batch_tier = sizeof(BatchVertex3DDepthAlphaMinimal);
			} else {
				appropiate_batch_tier = sizeof(BatchVertex3DDepthMinimal);
			}
		} else if ((p_surf_flags & BatcherEnums::BTF_3D_USES_SKINNING) || get_this()->batch_requires_palette_fvf()) {
			appropiate_batch_tier = sizeof(BatchVertex3DTier4);
		} else if (p_surf_flags & BatcherEnums::BTF_3D_USES_TANGENTS) {
			appropiate_batch_tier = sizeof(BatchVertex3DTier3);
		} else if ((p_surf_flags & (BatcherEnums::BTF_3D_USES_COLORS | BatcherEnums::BTF_3D_USES_UV2)) || T_API::FORCE_BAKE_MODULATE) {
			appropiate_batch_tier = sizeof(BatchVertex3DTier2);
		}
		return appropiate_batch_tier;
	}

public:
	Batch3D *_batch_request_new(bool p_blank = true) {
		Batch3D *batch = bdata.batches.request();
		if (!batch) {
			bdata.batches.grow();
			batch = bdata.batches.request();
			if (unlikely(!batch)) {
				return nullptr;
			}
		}
		if (p_blank) {
			*batch = Batch3D();
		}
		return batch;
	}
};

// Include the template implementation inline
#include "rasterizer_scene_batcher_common.inc"

#endif // RASTERIZER_SCENE_BATCHER_COMMON_H
