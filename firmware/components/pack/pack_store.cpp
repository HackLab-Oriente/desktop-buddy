#include "pack_store.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace buddy {
namespace packstore {
namespace {

// A pack is two levels deep. A limit keeps a strange tree from using the stack.
constexpr int kMaxLevels = 4;

bool is_dir(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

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

bool remove_tree(const std::string& path, int levels) {
  if (!exists(path)) return true;
  if (!is_dir(path)) return unlink(path.c_str()) == 0;
  if (levels == 0) return false;
  bool ok = true;
  for (const std::string& name : names_in(path))
    ok = remove_tree(path + "/" + name, levels - 1) && ok;
  return ok && rmdir(path.c_str()) == 0;
}

bool copy_tree(const std::string& from, const std::string& to, int levels) {
  if (!is_dir(from)) {
    std::string text;
    return read_file(from, &text) && write_file(to, text.data(), text.size());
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

}  // namespace

bool read_image(const char* data, size_t size, std::vector<File>* out) {
  out->clear();
  const char* at = data;
  const char* const end = data + size;
  while (at < end) {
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
  for (const File& f : files) {
    make_dirs(staged, f.path);
    if (!write_file(staged + "/" + f.path, f.data, f.size)) {
      remove_tree(staged);
      return false;
    }
  }
  // A power cut between these two leaves no `dir`, and the next boot installs it.
  return remove_tree(dir) && rename(staged.c_str(), dir.c_str()) == 0;
}

}  // namespace packstore
}  // namespace buddy
