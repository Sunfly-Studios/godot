/**************************************************************************/
/*  ptr_pack.h                                                            */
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

#ifndef PTR_PACK_H
#define PTR_PACK_H

#include "core/typedefs.h"

#include <utility>

template <typename T, size_t N>
class PtrPack {
	T _values[N];
	const T *_pointers[N];

	template <size_t... Is, typename... Args>
	_ALWAYS_INLINE_ constexpr PtrPack(IndexSequence<Is...>, Args &&...p_args) :
			_values{ std::forward<Args>(p_args)... }, _pointers{ (_values + Is)... } {}

public:
	_FORCE_INLINE_ constexpr const T **ptr() { return _pointers; }
	_FORCE_INLINE_ constexpr const T *const *ptr() const { return _pointers; }

	// Doing this prevents accidentally moving it and
	// leaving dangling pointers
	constexpr PtrPack() = default;
	PtrPack(const PtrPack &) = delete;
	PtrPack(PtrPack &&) = delete;
	PtrPack &operator=(const PtrPack &) = delete;
	PtrPack &operator=(PtrPack &&) = delete;

	template <typename... Args>
	_FORCE_INLINE_ constexpr PtrPack(Args &&...p_args) :
			PtrPack(typename BuildIndexSequence<sizeof...(Args)>::Type{}, std::forward<Args>(p_args)...) {}
};

template <typename T>
class PtrPack<T, 0> {
public:
	_ALWAYS_INLINE_ constexpr const T **ptr() { return nullptr; }
	_ALWAYS_INLINE_ constexpr const T *const *ptr() const { return nullptr; }
};

#endif // PTR_PACK_H
