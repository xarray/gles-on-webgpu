//
// Copyright 2026 gles-on-webgpu authors
//
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Emscripten runtime stubs.
//
// The wasm build deliberately leaves out Emscripten's pthreads: -pthread pulls
// in SharedArrayBuffer-backed threading, which makes the module refuse to start
// unless the page is cross-origin isolated (COOP/COEP). ANGLE, however, is
// written for Linux and calls a few pthread entry points unconditionally, so the
// ones Emscripten does not provide without -pthread are stubbed here.
//

#include <pthread.h>

// angle::SetCurrentThreadName() (src/common/system_utils_linux.cpp) names the
// calling thread for debugger output. There is only ever one thread here.
// Emscripten's musl does not export this one even in a -pthread build.
extern "C" int pthread_setname_np(pthread_t thread, const char *name)
{
    (void)thread;
    (void)name;
    return 0;
}
