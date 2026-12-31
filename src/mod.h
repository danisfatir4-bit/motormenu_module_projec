#pragma once
#include <string>
#include <vector>

namespace mod {
void Start();                              // dipanggil dari postAppSpecialize (proses game)
void AddStatus(const std::string& line);   // baris status yang tampil di menu
std::vector<std::string> StatusLines();
}  // namespace mod
