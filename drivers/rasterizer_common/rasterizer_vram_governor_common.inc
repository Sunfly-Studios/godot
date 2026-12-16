/**************************************************************************/
/*  rasterizer_vram_governor_common.inc                                   */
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

template <typename Derived>
void RasterizerVRAMGovernorCommon<Derived>::vram_gov_init(int64_t p_user_ceiling_mb) {
	vram_gov_reset_allocations();
	discovered_ceiling_bytes = UINT64_MAX;
	oom_locked = false;

	if (p_user_ceiling_mb > 0) {
		physical_ceiling_bytes = static_cast<uint64_t>(p_user_ceiling_mb) * 1024ULL * 1024ULL;
		return;
	}

	uint64_t physical_ram = 0;
	if (OS::get_singleton() != nullptr) {
		Dictionary mem_info = OS::get_singleton()->get_memory_info();
		if (mem_info.has("physical")) {
			const int64_t reported = mem_info["physical"];
			if (reported > 0) {
				physical_ram = static_cast<uint64_t>(reported);
			}
		}
	}

	if (physical_ram > 0) {
		const uint64_t pct_bytes = (physical_ram * VRAM_PHYSICAL_RAM_PERCENT) / 100ULL;
		physical_ceiling_bytes = CLAMP(pct_bytes, VRAM_CEILING_MIN_BYTES, VRAM_CEILING_MAX_BYTES);
	} else {
		physical_ceiling_bytes = VRAM_CEILING_FALLBACK_BYTES;
	}
}

template <typename Derived>
void RasterizerVRAMGovernorCommon<Derived>::vram_gov_reset_allocations() {
	for (int i = 0; i < VRAM_DOMAIN_COUNT; i++) {
		domain_bytes[i] = 0;
	}
}

template <typename Derived>
bool RasterizerVRAMGovernorCommon<Derived>::vram_gov_can_allocate(VRAMDomain p_domain, uint64_t p_bytes) const {
	ERR_FAIL_INDEX_V(p_domain, VRAM_DOMAIN_COUNT, false);

	if (oom_locked) {
		return false;
	}

	if (p_bytes == 0) {
		return true;
	}

	const uint64_t ceiling = vram_gov_get_effective_ceiling();
	const uint64_t total_current = vram_gov_get_total_governed_bytes();

	if (p_bytes > ceiling || total_current > (ceiling - p_bytes)) {
		return false;
	}

	if (!_is_persistent_domain(p_domain)) {
		const uint64_t transient_ceiling = vram_gov_get_transient_ceiling();
		const uint64_t transient_current = vram_gov_get_transient_bytes();
		if (p_bytes > transient_ceiling || transient_current > (transient_ceiling - p_bytes)) {
			return false;
		}
	}

	return true;
}

template <typename Derived>
void RasterizerVRAMGovernorCommon<Derived>::vram_gov_record_alloc(VRAMDomain p_domain, uint64_t p_bytes) {
	ERR_FAIL_INDEX(p_domain, VRAM_DOMAIN_COUNT);
	domain_bytes[p_domain] += p_bytes;
}

template <typename Derived>
void RasterizerVRAMGovernorCommon<Derived>::vram_gov_record_free(VRAMDomain p_domain, uint64_t p_bytes) {
	ERR_FAIL_INDEX(p_domain, VRAM_DOMAIN_COUNT);
	if (domain_bytes[p_domain] >= p_bytes) {
		domain_bytes[p_domain] -= p_bytes;
	} else {
		domain_bytes[p_domain] = 0;
	}
}

template <typename Derived>
void RasterizerVRAMGovernorCommon<Derived>::vram_gov_record_resize(VRAMDomain p_domain, uint64_t p_old_bytes, uint64_t p_new_bytes) {
	ERR_FAIL_INDEX(p_domain, VRAM_DOMAIN_COUNT);
	if (p_new_bytes > p_old_bytes) {
		vram_gov_record_alloc(p_domain, p_new_bytes - p_old_bytes);
	} else if (p_old_bytes > p_new_bytes) {
		vram_gov_record_free(p_domain, p_old_bytes - p_new_bytes);
	}
}

template <typename Derived>
void RasterizerVRAMGovernorCommon<Derived>::vram_gov_report_oom(uint64_t p_failed_bytes, uint64_t p_headroom_bytes) {
	oom_locked = true;

	const uint64_t current = vram_gov_get_total_governed_bytes();
	const uint64_t safe_ceiling = (current > p_headroom_bytes) ? (current - p_headroom_bytes) : 0;

	if (safe_ceiling < discovered_ceiling_bytes) {
		discovered_ceiling_bytes = safe_ceiling;
	}
}
