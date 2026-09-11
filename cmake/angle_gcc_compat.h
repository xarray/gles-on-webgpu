// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// GCC / libstdc++ compatibility shim.
//
// ANGLE is normally compiled with Clang against libc++, where a number of
// standard library headers are pulled in transitively by ANGLE's own headers.
// With libstdc++ those transitive includes are not guaranteed, so several ANGLE
// translation units fail with errors such as:
//
//   error: 'variant' in namespace 'std' does not name a template type
//   error: 'cout' is not a member of 'std'
//
// This header is force-included (via -include) for every GCC-compiled ANGLE
// target so the sources do not need to be modified.

#ifndef GLES_ON_WEBGPU_ANGLE_GCC_COMPAT_H_
#define GLES_ON_WEBGPU_ANGLE_GCC_COMPAT_H_

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#endif  // GLES_ON_WEBGPU_ANGLE_GCC_COMPAT_H_
