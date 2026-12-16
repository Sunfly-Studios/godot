/**************************************************************************/
/*  rasterizer_vram_governor_common.h                                     */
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

#ifndef RASTERIZER_VRAM_GOVERNOR_COMMON_H
#define RASTERIZER_VRAM_GOVERNOR_COMMON_H

#include "core/os/os.h"
#include "core/typedefs.h"
#include "core/variant/dictionary.h"

enum VRAMDomain {
	VRAM_DOMAIN_SCENE_PERSISTENT = 0,
	VRAM_DOMAIN_SCENE_TRANSIENT,
	VRAM_DOMAIN_CANVAS_PERSISTENT,
	VRAM_DOMAIN_CANVAS_TRANSIENT,
	VRAM_DOMAIN_COUNT
};

template <typename Derived>
class RasterizerVRAMGovernorCommon {
private:
	// Allocates for overall ~15% of system RAM
	static constexpr uint64_t VRAM_CEILING_MIN_BYTES = 64ULL * 1024ULL * 1024ULL;
	static constexpr uint64_t VRAM_CEILING_MAX_BYTES = 1024ULL * 1024ULL * 1024ULL;
	static constexpr uint64_t VRAM_CEILING_FALLBACK_BYTES = 128ULL * 1024ULL * 1024ULL;
	static constexpr uint64_t VRAM_PHYSICAL_RAM_PERCENT = 15ULL;
	static constexpr uint64_t VRAM_TRANSIENT_CEILING_PERCENT = 25ULL;

	uint64_t physical_ceiling_bytes = VRAM_CEILING_FALLBACK_BYTES;
	uint64_t discovered_ceiling_bytes = UINT64_MAX;
	uint64_t domain_bytes[VRAM_DOMAIN_COUNT] = {};
	bool oom_locked = false;

	_FORCE_INLINE_ bool _is_persistent_domain(VRAMDomain p_domain) const {
		return p_domain == VRAM_DOMAIN_SCENE_PERSISTENT || p_domain == VRAM_DOMAIN_CANVAS_PERSISTENT;
	}

public:
	void vram_gov_init(int64_t p_user_ceiling_mb);
	void vram_gov_reset_allocations();

	bool vram_gov_can_allocate(VRAMDomain p_domain, uint64_t p_bytes) const;
	void vram_gov_record_alloc(VRAMDomain p_domain, uint64_t p_bytes);
	void vram_gov_record_free(VRAMDomain p_domain, uint64_t p_bytes);
	void vram_gov_record_resize(VRAMDomain p_domain, uint64_t p_old_bytes, uint64_t p_new_bytes);

	void vram_gov_report_oom(uint64_t p_failed_bytes, uint64_t p_headroom_bytes);

	_FORCE_INLINE_ uint64_t vram_gov_get_effective_ceiling() const {
		return MIN(physical_ceiling_bytes, discovered_ceiling_bytes);
	}

	_FORCE_INLINE_ uint64_t vram_gov_get_transient_ceiling() const {
		return (vram_gov_get_effective_ceiling() * VRAM_TRANSIENT_CEILING_PERCENT) / 100ULL;
	}

	_FORCE_INLINE_ uint64_t vram_gov_get_domain_bytes(VRAMDomain p_domain) const {
		ERR_FAIL_INDEX_V(p_domain, VRAM_DOMAIN_COUNT, 0);
		return domain_bytes[p_domain];
	}

	_FORCE_INLINE_ uint64_t vram_gov_get_persistent_bytes() const {
		return domain_bytes[VRAM_DOMAIN_SCENE_PERSISTENT] + domain_bytes[VRAM_DOMAIN_CANVAS_PERSISTENT];
	}

	_FORCE_INLINE_ uint64_t vram_gov_get_transient_bytes() const {
		return domain_bytes[VRAM_DOMAIN_SCENE_TRANSIENT] + domain_bytes[VRAM_DOMAIN_CANVAS_TRANSIENT];
	}

	_FORCE_INLINE_ uint64_t vram_gov_get_total_governed_bytes() const {
		uint64_t total = 0;
		for (int i = 0; i < VRAM_DOMAIN_COUNT; i++) {
			total += domain_bytes[i];
		}
		return total;
	}

	_FORCE_INLINE_ bool vram_gov_is_oom_locked() const {
		return oom_locked;
	}
};

#include "rasterizer_vram_governor_common.inc"

#endif // RASTERIZER_VRAM_GOVERNOR_COMMON_H
