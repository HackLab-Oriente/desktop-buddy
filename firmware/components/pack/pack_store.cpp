#include "pack_store.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

namespace buddy {
namespace packstore {

// Read whole before anything is touched: removing while listing skips entries.
std::vector<std::string> names_in(const std::string& dir) {
  std::vector<std::string> out;
  DIR* d = opendir(dir.c_str());
  if (!d) return out;
  while (const dirent* e = readdir(d))
    if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0) out.push_back(e->d_name);
  closedir(d);
  return out;
}

namespace {

// A pack is two levels deep. A limit keeps a strange tree from using the stack.
constexpr int kMaxLevels = 4;

bool is_dir(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool remove_tree(const std::string& path, int levels) {
  if (!exists(path)) return true;
  if (!is_dir(path)) return unlink(path.c_str()) == 0;
  if (levels == 0) return false;
  bool ok = true;
  for (const std::string& name : names_in(path))
    ok = remove_tree(path + "/" + name, levels - 1) && ok;
  return ok && rmdir(path.c_str()) == 0;
}

// For what is written where nobody looks until it is whole: write_file() would
// write each one twice over in directory entries.
bool put_file(const std::string& path, const char* data, size_t size) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  const bool ok = fwrite(data, 1, size, f) == size;
  return fclose(f) == 0 && ok;   // a full disk may only show here
}

size_t in_blocks(size_t bytes) { return (bytes / 4096 + 1) * 4096; }

// `to` is not in use yet: a copy that fails is thrown away.
bool copy_tree(const std::string& from, const std::string& to, int levels) {
  if (!is_dir(from)) {
    std::string text;
    return read_file(from, &text) && put_file(to, text.data(), text.size());
  }
  if (levels == 0) return false;
  mkdir(to.c_str(), 0755);
  for (const std::string& name : names_in(from))
    if (!copy_tree(from + "/" + name, to + "/" + name, levels - 1)) return false;
  return true;
}

size_t count_files(const std::string& dir, int levels) {
  size_t n = 0;
  for (const std::string& name : names_in(dir)) {
    const std::string path = dir + "/" + name;
    n += !is_dir(path) ? 1 : levels == 0 ? 1 : count_files(path, levels - 1);
  }
  return n;
}

// The directories a file needs, below `root`, which exists.
void make_dirs(const std::string& root, const std::string& path) {
  for (size_t at = path.find('/'); at != std::string::npos; at = path.find('/', at + 1))
    mkdir((root + "/" + path.substr(0, at)).c_str(), 0755);
}

// The files under `dir`, as paths from `root`.
void find_files(const std::string& root, const std::string& under, int levels,
                std::vector<std::string>* out) {
  for (const std::string& name : names_in(root + under)) {
    const std::string path = under + "/" + name;
    if (name[0] == '.' || ends_with(name, ".new")) continue;
    if (!is_dir(root + path)) out->push_back(path.substr(1));
    else if (levels > 0) find_files(root, path, levels - 1, out);
  }
}

}  // namespace

bool ends_with(const std::string& s, const char* end) {
  const size_t n = strlen(end);
  return s.size() >= n && s.compare(s.size() - n, n, end) == 0;
}

std::string write_image(const std::string& dir, size_t max_bytes) {
  std::vector<std::string> paths;
  find_files(dir, "", kMaxLevels, &paths);
  // Measured first: a string that grows asks for twice what it holds.
  size_t total = 0;
  std::vector<std::string> heads;
  for (const std::string& path : paths) {
    struct stat st;
    if (stat((dir + "/" + path).c_str(), &st) != 0) return "";
    heads.push_back(path + "\n" + std::to_string(static_cast<size_t>(st.st_size)) + "\n");
    total += heads.back().size() + static_cast<size_t>(st.st_size);
    if (total > max_bytes) return "";
  }
  std::string out, text;
  out.reserve(total);
  for (size_t i = 0; i < paths.size(); i++) {
    struct stat st;
    // An empty file is a file, and read_file() says so too.
    if (stat((dir + "/" + paths[i]).c_str(), &st) != 0 || !read_file(dir + "/" + paths[i], &text)) return "";
    out += heads[i];
    out += text;
  }
  return out.size() == total ? out : "";
}

size_t flash_bytes(const std::vector<File>& files) {
  size_t total = 0;
  for (const File& f : files) total += in_blocks(f.size);
  return total;
}

size_t flash_bytes(const std::string& dir) {
  std::vector<std::string> paths;
  find_files(dir, "", kMaxLevels, &paths);
  size_t total = 0;
  struct stat st;
  for (const std::string& path : paths)
    if (stat((dir + "/" + path).c_str(), &st) == 0) total += in_blocks(static_cast<size_t>(st.st_size));
  return total;
}

bool paths_ok(const std::vector<File>& files) {
  std::set<std::string> seen;
  for (const File& f : files) {
    if (f.path.empty() || f.path.size() > 96 || !seen.insert(f.path).second) return false;
    int levels = 0;
    for (size_t from = 0; from <= f.path.size(); levels++) {
      const size_t to = std::min(f.path.find('/', from), f.path.size());
      const std::string part = f.path.substr(from, to - from);
      if (part.empty() || part[0] == '.' || ends_with(part, ".new")) return false;
      for (const unsigned char c : part)
        if (c < 0x20 || c > 0x7E || strchr("\\:*?\"<>|", c)) return false;
      from = to + 1;
    }
    if (levels > kMaxLevels) return false;
  }
  for (const std::string& path : seen) {   // `a` cannot be a file and a directory
    const auto inside = seen.lower_bound(path + "/");
    if (inside != seen.end() && inside->compare(0, path.size() + 1, path + "/") == 0) return false;
  }
  return true;
}

bool read_image(const char* data, size_t size, std::vector<File>* out) {
  out->clear();
  const char* at = data;
  const char* const end = data + size;
  while (at < end) {
    // Here and not once they are all read: an empty one is three bytes in the
    // image and thirty in memory, and running out of it restarts the board.
    if (out->size() == kMaxFiles) return false;
    const char* name_end = static_cast<const char*>(memchr(at, '\n', end - at));
    if (!name_end) return false;
    const char* number = name_end + 1;
    const char* number_end = static_cast<const char*>(memchr(number, '\n', end - number));
    if (!number_end) return false;
    const size_t length = strtoul(std::string(number, number_end).c_str(), nullptr, 10);
    const char* bytes = number_end + 1;
    if (length > static_cast<size_t>(end - bytes)) return false;
    out->push_back({std::string(at, name_end), bytes, length});
    at = bytes + length;
  }
  return !out->empty();
}

bool read_file(const std::string& path, std::string* out, size_t max_bytes) {
  out->clear();
  struct stat st;
  if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
  const size_t size = static_cast<size_t>(st.st_size);
  if (max_bytes && size > max_bytes) return false;
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  out->resize(size);
  const size_t got = fread(&(*out)[0], 1, size, f);
  fclose(f);
  if (got != size) out->clear();
  return got == size;
}

bool stage(const std::string& path, const char* data, size_t size) {
  FILE* f = fopen((path + ".new").c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(data, 1, size, f) == size;
  ok = fclose(f) == 0 && ok;   // a full disk may only show here
  if (!ok) unstage(path);
  return ok;
}

bool commit(const std::string& path) {
  if (rename((path + ".new").c_str(), path.c_str()) == 0) return true;
  unstage(path);
  return false;
}

void unstage(const std::string& path) { unlink((path + ".new").c_str()); }

bool write_file(const std::string& path, const char* data, size_t size) {
  return stage(path, data, size) && commit(path);
}

bool exists(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0;
}

bool remove_tree(const std::string& path) { return remove_tree(path, kMaxLevels); }

bool copy_tree(const std::string& from, const std::string& to) {
  return copy_tree(from, to, kMaxLevels);
}

bool install(const std::string& dir, const std::vector<File>& files) {
  bool same = count_files(dir, kMaxLevels) == files.size();
  std::string text;
  for (size_t i = 0; same && i < files.size(); i++)
    same = read_file(dir + "/" + files[i].path, &text) && text.size() == files[i].size &&
           memcmp(text.data(), files[i].data, text.size()) == 0;
  if (same) return true;

  const std::string staged = dir + ".new";
  if (!remove_tree(staged) || mkdir(staged.c_str(), 0755) != 0) return false;
  std::string made;
  for (const File& f : files) {
    const std::string dir_of = f.path.substr(0, f.path.rfind('/') + 1);
    if (dir_of != made) make_dirs(staged, f.path);
    made = dir_of;
    if (!put_file(staged + "/" + f.path, f.data, f.size)) {
      remove_tree(staged);
      return false;
    }
  }
  // A power cut between these two leaves no `dir`, and the next boot installs it.
  return remove_tree(dir) && rename(staged.c_str(), dir.c_str()) == 0;
}

}  // namespace packstore
}  // namespace buddy
