#ifndef RASTERIZER_SCENE_BATCHER_DATA_H
#define RASTERIZER_SCENE_BATCHER_DATA_H

#include "core/object/object_soa_pool.h"
#include "core/templates/local_vector.h"
#include "drivers/rasterizer_common/batch/rasterizer_batcher_enum.h"
#include "drivers/rasterizer_common/rasterizer_array.h"
#include "rasterizer_scene_batcher_types.h"
#include "rasterizer_scene_batcher_vbo_cache.h"

namespace SceneBatcher3D {

// Batching settings and hardware limits.
struct BatchSettings3D {
	BatchLimits hardware_limits;

	// How many TOTAL vertices does a model have that can be
	// safely batched?
	// Default: 1024, maximum: 2048.
	uint32_t settings_dynamic_vertex_limit = 1024;

	// World-space 2D (XZ) grid size (in metres) for static BRI spatial bucketing.
	// Default: 64.0
	float settings_bri_spatial_cell_size = BRI_SPATIAL_CELL_SIZE;
	float settings_bri_spatial_cell_inv_size = BRI_SPATIAL_CELL_INV_SIZE;

	// Per-group vertex cap for heterogeneous BRI batches.
	// Default: 8192
	uint32_t settings_max_bri_group_verts = MAX_BRI_GROUP_VERTS;

	// Controls the heuristic to evaluate neighbours, which
	// then its used to swap them and prevent batch breaks.
	// Default: 4
	int settings_item_reordering_lookahead = 4;

	// Self-explanatory
	// Default: true
	bool settings_use_batching = true;

	// Controls whether single-item 3D batches bypass dynamic VBO staging
	// and draw directly from the mesh's static buffers inside the batcher.
	// Default: true
	bool settings_use_single_mesh_draw = true;

	// Ratio of colour state changes to joined items above which Tier 1 batches
	// dynamically promote to tier 2 colour or FVF_3D_TIER2_COLOR.
	float settings_colored_vertex_format_threshold = 0.25f;
	bool use_colored_vertices = false;
};

// Per-pass CPU staging buffers, joined groups, bypassed queues, and flush accumulators.
struct BatchStaging3D {
	// Accumulators
	uint32_t dynamic_upload_accumulator = 0;
	uint32_t dynamic_upload_threshold_bytes = 0;
	uint32_t draw_call_accumulator = 0;
	uint32_t max_batch_draw_call_count = 0;
	uint32_t total_color_changes = 0;

	BatcherEnums::FVF fvf = BatcherEnums::FVF_3D_TIER1_BASE;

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

	uint32_t total_verts = 0;
	uint32_t total_indices = 0;

	BatcherEnums::PassMode pass_mode = BatcherEnums::PASS_MODE_COLOR;

	void reset_staging_flush() {
		unit_vertices.prepare(unit_vertices.get_unit_size_bytes());
		indices.reset();
		total_verts = 0;
		total_indices = 0;
		total_color_changes = 0;
	}

	void reset_staging_scene() {
		reset_staging_flush();
		batches.reset();
		items_joined.reset();
		item_refs.reset();
		bypassed_opaque_items.clear();
		bypassed_transparent_items.clear();
		sort_items.reset();
		fvf = BatcherEnums::FVF_3D_TIER1_BASE;
		client_vbo_retain.clear();
		client_ibo_retain.clear();
	}
};

// Main batcher data
struct BatchData3D : public BatchVBOCache3D, public BatchSettings3D, public BatchStaging3D {
	bool is_initialized = false;
	bool replay_valid = false;
	bool client_buffer_wrapped = false;

	BatchData3D() {
		reset_scene();
	}

	void reset_flush() {
		reset_staging_flush();
		use_colored_vertices = false;
	}

	void reset_scene() {
		reset_staging_scene();
		reset_transient_pass_counters();
		use_colored_vertices = false;
		replay_valid = false;
		client_buffer_wrapped = false;
	}

	void invalidate_vbo_cache() {
		invalidate_vbo_cache_pools();
		replay_valid = false;
	}
};

} // namespace SceneBatcher3D

#endif // RASTERIZER_SCENE_BATCHER_DATA_H
