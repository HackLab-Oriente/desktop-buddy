#pragma once
// The packs as files: /flash/packs/<id>/. Plain POSIX, so it runs on the host.
//
// Everything that replaces something is written beside it and renamed over it.
// LittleFS renames in one step, so a power cut leaves the old one or the new one.
#include <cstddef>
#include <string>
#include <vector>

namespace buddy {
namespace packstore {

struct File {
  std::string path;   // under the pack
  const char* data;
  size_t size;
};

// What pack_image.py wrote. False if it does not read to its last byte.
bool read_image(const char* data, size_t size, std::vector<File>* out);

// `max_bytes` 0 is no limit. `out` is empty whenever this returns false.
bool read_file(const std::string& path, std::string* out, size_t max_bytes = 0);
bool write_file(const std::string& path, const char* data, size_t size);
// The two halves of write_file(), for two files that have to change together.
bool stage(const std::string& path, const char* data, size_t size);
bool commit(const std::string& path);
void unstage(const std::string& path);
bool exists(const std::string& path);
bool remove_tree(const std::string& path);
bool copy_tree(const std::string& from, const std::string& to);

// Leaves `dir` with those files and nothing else. Writes nothing if it already is.
bool install(const std::string& dir, const std::vector<File>& files);

}  // namespace packstore
}  // namespace buddy
