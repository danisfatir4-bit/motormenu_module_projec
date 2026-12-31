#pragma once
namespace menu {
// Pasang hook eglSwapBuffers pada alamat `fn`. true jika berhasil.
bool InstallEglHook(void* fn);
}  // namespace menu
