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

// What pack_image.py wrote, which is also how a pack travels to and from the web
// UI. False if it does not read to its last byte,
// or has more than kMaxFiles.
bool read_image(const char* data, size_t size, std::vector<File>* out);
// The same, of what is in `dir`. Empty if it does not fit in `max_bytes`.
std::string write_image(const std::string& dir, size_t max_bytes);
// Whether an image that came from outside may be written: its paths end up in the
// filesystem.
bool paths_ok(const std::vector<File>& files);
// 64 faces with a bank each, and the three files every pack has, with room to spare.
constexpr size_t kMaxFiles = 80;

// What they take in flash, which gives it out in blocks.
size_t flash_bytes(const std::vector<File>& files);
size_t flash_bytes(const std::string& dir);

// `max_bytes` 0 is no limit. `out` is empty whenever this returns false.
bool read_file(const std::string& path, std::string* out, size_t max_bytes = 0);
bool write_file(const std::string& path, const char* data, size_t size);
// The two halves of write_file(), for two files that have to change together.
bool stage(const std::string& path, const char* data, size_t size);
bool commit(const std::string& path);
void unstage(const std::string& path);
bool exists(const std::string& path);
bool ends_with(const std::string& s, const char* end);
// What is directly in a directory.
std::vector<std::string> names_in(const std::string& dir);
bool remove_tree(const std::string& path);
bool copy_tree(const std::string& from, const std::string& to);

// Leaves `dir` with those files and nothing else. Writes nothing if it already is.
bool install(const std::string& dir, const std::vector<File>& files);

}  // namespace packstore
}  // namespace buddy
