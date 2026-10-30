#pragma once
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include <stdint.h>
#include <string.h>

struct FakeFileSystem {
  std::map<std::string, std::vector<uint8_t>> files;
  unsigned writes = 0;
  bool short_write = false, fail_rename = false;
  bool exists(const char *path) const { return files.count(path) != 0; }
  bool remove(const char *path) { return files.erase(path) != 0; }
  bool rename(const char *from, const char *to) {
    if (fail_rename || !exists(from)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
};
namespace Adafruit_LittleFS_Namespace {
enum { FILE_O_READ = 0, FILE_O_WRITE = 1 };
class File {
 public:
  explicit File(FakeFileSystem &fs) : fs(fs) {}
  bool open(const char *name, uint8_t mode) {
    path = name;
    if (mode == FILE_O_READ && !fs.exists(name)) return false;
    position = mode == FILE_O_WRITE ? fs.files[path].size() : 0;
    return true;
  }
  uint32_t size() const { return uint32_t(fs.files.at(path).size()); }
  int read(void *buffer, uint16_t length) {
    const auto &bytes = fs.files[path];
    size_t count = std::min<size_t>(length, bytes.size() - position);
    memcpy(buffer, bytes.data() + position, count);
    position += count;
    return int(count);
  }
  bool truncate(uint32_t length) { fs.files[path].resize(length); return true; }
  bool seek(uint32_t offset) { position = offset; return true; }
  size_t write(const uint8_t *buffer, size_t length) {
    ++fs.writes;
    if (fs.short_write) length /= 2;
    auto &bytes = fs.files[path];
    bytes.resize(position + length);
    memcpy(bytes.data() + position, buffer, length);
    position += length;
    return length;
  }
  void flush() {}
  void close() {}
 private:
  FakeFileSystem &fs;
  std::string path;
  size_t position = 0;
};
}
