/**************************************************************************/
/*  panorama_sky_material.h                                               */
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

#ifndef PANORAMA_SKY_MATERIAL_H
#define PANORAMA_SKY_MATERIAL_H

#ifdef GLES1_ENABLED

#include "core/math/color.h"
#include "core/string/ustring.h"
#include "core/templates/hash_map.h"
#include "core/templates/rid.h"
#include "core/variant/variant.h"

namespace GLES1 {

// Intercepted state for PanoramaSkyMaterial.
struct PanoramaSkyMaterialState {
	RID panorama_tex;
	float exposure = 1.0f;
	bool filter_linear = true;
};

class PanoramaSkyMaterialProcessor {
public:
	static bool detect_shader(const String &p_code, bool &r_filter_linear);
	static void update_state(PanoramaSkyMaterialState &r_state, const HashMap<StringName, Variant> &p_parameters, bool p_filter_linear);
	static void compute_hemisphere_ambient(RID p_texture_rid, float p_exposure, Color &r_ambient, Color &r_sky_top, Color &r_ground_bottom);
};

} // namespace GLES1

#endif // GLES1_ENABLED

#endif // PANORAMA_SKY_MATERIAL_H
