/**************************************************************************/
/*  rasterizer_primitive_utils.h                                          */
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

#ifndef RASTERIZER_PRIMITIVE_UTILS_H
#define RASTERIZER_PRIMITIVE_UTILS_H

#include "core/typedefs.h"
#include "servers/rendering_server.h"

// Raster-agnostic primitive topology enum shared by 2D and 3D pipelines.
enum Topology : uint8_t {
	TOPOLOGY_POINTS = 0,
	TOPOLOGY_LINES,
	TOPOLOGY_LINE_STRIP,
	TOPOLOGY_LINE_LOOP,
	TOPOLOGY_TRIANGLES,
	TOPOLOGY_TRIANGLE_STRIP,
	TOPOLOGY_TRIANGLE_FAN,
};

_FORCE_INLINE_ uint32_t _raster_util_indices_to_primitives(Topology p_topology, uint32_t p_index_count) {
	switch (p_topology) {
		case TOPOLOGY_POINTS:
			return p_index_count;
		case TOPOLOGY_LINES:
			return p_index_count / 2U;
		case TOPOLOGY_LINE_STRIP:
		case TOPOLOGY_LINE_LOOP:
			return p_index_count > 1U ? (p_index_count - 1U) : 0U;
		case TOPOLOGY_TRIANGLES:
			return p_index_count / 3U;
		case TOPOLOGY_TRIANGLE_STRIP:
		case TOPOLOGY_TRIANGLE_FAN:
			return p_index_count > 2U ? (p_index_count - 2U) : 0U;
		default:
			return 0U;
	}
}

_FORCE_INLINE_ uint32_t _raster_util_indices_to_primitives(RS::PrimitiveType p_primitive, uint32_t p_index_count) {
	switch (p_primitive) {
		case RS::PRIMITIVE_POINTS:
			return _raster_util_indices_to_primitives(TOPOLOGY_POINTS, p_index_count);
		case RS::PRIMITIVE_LINES:
			return _raster_util_indices_to_primitives(TOPOLOGY_LINES, p_index_count);
		case RS::PRIMITIVE_LINE_STRIP:
			return _raster_util_indices_to_primitives(TOPOLOGY_LINE_STRIP, p_index_count);
		case RS::PRIMITIVE_TRIANGLES:
			return _raster_util_indices_to_primitives(TOPOLOGY_TRIANGLES, p_index_count);
		case RS::PRIMITIVE_TRIANGLE_STRIP:
			return _raster_util_indices_to_primitives(TOPOLOGY_TRIANGLE_STRIP, p_index_count);
		default:
			return 0U;
	}
}

#endif // RASTERIZER_PRIMITIVE_UTILS_H
