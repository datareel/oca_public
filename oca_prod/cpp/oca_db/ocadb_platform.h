// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/18/2026
// Copyright (c) 2001-2026 DataReel Software Development
// ----------------------------------------------------------- //
/*
This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version, with the additional terms in the
NOTICE file.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program. If not, see <https://www.gnu.org/licenses/>.

NOT FINANCIAL ADVICE: for data analysis only; see NOTICE.
*/
// SPDX-License-Identifier: GPL-3.0-or-later
// ----------------------------------------------------------- //
// ocadb_platform.h: the few OS pieces the object layer needs (POSIX: OCA runs on RHEL; the OCA AWS VM too):
// the commit block's shared mapping, the process id, a sleep, the time in microseconds, FNV-64. Header only.
// ----------------------------------------------------------- //
#ifndef __OCADB_PLATFORM_H__
#define __OCADB_PLATFORM_H__

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ocadb {

inline void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline int pid() { return (int)getpid(); }
inline int64_t now_us() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// FNV-1a 64 (the event id key; the same hash every OSA object database uses)
inline uint64_t fnv64(const std::string &s) {
  uint64_t h = 1469598103934665603ULL;
  for(unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
  return h;
}

// The node id written in each object: 1-255 from the node name (OCA_NODE)
inline int64_t node_id(const std::string &node) { return node.empty() ? 1 : (int64_t)(fnv64(node) % 255) + 1; }

// A shared, fixed-size mapping of a file (created and sized when writable)
class MappedFile {
public:
  ~MappedFile() { close(); }
  void *open(const std::string &path, size_t size, bool write) {
    close();
    size_ = size;
    fd_ = ::open(path.c_str(), write ? (O_RDWR | O_CREAT) : O_RDONLY, 0644);
    if(fd_ < 0) return nullptr;
    struct stat st;
    if(fstat(fd_, &st) != 0) { close(); return nullptr; }
    if((size_t)st.st_size < size && (!write || ftruncate(fd_, (off_t)size) != 0)) { close(); return nullptr; }
    void *p = mmap(nullptr, size, write ? (PROT_READ | PROT_WRITE) : PROT_READ, MAP_SHARED, fd_, 0);
    if(p == MAP_FAILED) { close(); return nullptr; }
    view_ = p;
    return view_;
  }
  void flush(size_t bytes, bool sync) { if(view_) msync(view_, bytes, sync ? MS_SYNC : MS_ASYNC); }
  void close() {
    if(view_) { munmap(view_, size_); view_ = nullptr; }
    if(fd_ >= 0) { ::close(fd_); fd_ = -1; }
  }
private:
  void *view_ = nullptr;
  size_t size_ = 0;
  int fd_ = -1;
};

}  // namespace ocadb

#endif  // __OCADB_PLATFORM_H__
