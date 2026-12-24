/**************************************************************************/
/*  rasterizer_scene_batcher_debugger_gles1.h                             */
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

#ifndef RASTERIZER_SCENE_BATCHER_DEBUGGER_GLES1_H
#define RASTERIZER_SCENE_BATCHER_DEBUGGER_GLES1_H

#ifdef GLES1_ENABLED

#include "core/math/projection.h"
#include "core/math/transform_3d.h"
#include "core/templates/local_vector.h"
#include "drivers/rasterizer_common/batch/3d/rasterizer_scene_batcher_debugger.h"
#include "functions/function_router_gles1.h"
#include "servers/rendering_server.h"

class RasterizerSceneBatcherDebuggerGLES1 {
private:
	LocalVector<SceneBatcher3D::DebugBox3D> frame_boxes;
	LocalVector<float> line_vertices_f;
	LocalVector<GLES1::GLfixed_t> line_vertices_x;
	LocalVector<uint8_t> line_colors;

public:
	void render(
		SceneBatcher3D::RasterizerSceneBatcherDebugger &r_debugger,
		const Projection &p_cam_projection,
		const Transform3D &p_inv_cam_transform,
		bool p_flip_y,
		uint64_t p_frame_number
	);
};

#endif // GLES1_ENABLED

#endif // RASTERIZER_SCENE_BATCHER_DEBUGGER_GLES1_H
