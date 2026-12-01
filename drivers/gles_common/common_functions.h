/**************************************************************************/
/*  common_functions.h                                                    */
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

#ifndef COMMON_FUNCTIONS_GLES_COMMON_H
#define COMMON_FUNCTIONS_GLES_COMMON_H

#include "core/typedefs.h"
#include "platform_gl.h"

_FORCE_INLINE_ GLenum _gl_get_primitive_type(RS::PrimitiveType p_primitive) {
    constexpr GLenum PRIM[5] = { GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP };
    return PRIM[int(p_primitive)];
}

_FORCE_INLINE_ uint32_t _gl_indices_to_primitives_3d(RS::PrimitiveType p_primitive, uint32_t p_indices) {
    constexpr uint32_t DIVISOR[RS::PRIMITIVE_MAX] = { 1, 2, 1, 3, 1 };
    constexpr uint32_t SUBSTRACTOR[RS::PRIMITIVE_MAX] = { 0, 0, 1, 0, 1 };

    if (
        p_primitive <= 0 &&
        unlikely(p_primitive >= RS::PRIMITIVE_MAX || p_indices < SUBSTRACTOR[p_primitive])
    ) {
        return 0;
    }
    return (p_indices - SUBSTRACTOR[p_primitive]) / DIVISOR[p_primitive];
}

#endif // COMMON_FUNCTIONS_GLES_COMMON_H
