// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "device.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace zfgl {
// Each async build owns its cache. A driver is free to return no useful data.
// Never share a live cache between devices, threads, or different engines.
class DeckCache {
 public:
  DeckCache() = default;
  DeckCache(const DeckCache&) = delete;
  ~DeckCache() { if (handle_) destroy_(dev_, handle_, nullptr); }
  VkPipelineCache Open(const Device& device) {
#ifndef _WIN32
    const char* name = std::getenv("ZEROFG_PIPELINE_CACHE");
    if (!name || name[0] != '/' || geteuid() != getuid() || !getuid()) return {};
    path_ = name;
    dev_ = device.handle;
    auto create = reinterpret_cast<PFN_vkCreatePipelineCache>(device.gdpa(dev_, "vkCreatePipelineCache"));
    get_ = reinterpret_cast<PFN_vkGetPipelineCacheData>(device.gdpa(dev_, "vkGetPipelineCacheData"));
    destroy_ = reinterpret_cast<PFN_vkDestroyPipelineCache>(device.gdpa(dev_, "vkDestroyPipelineCache"));
    if (!create || !get_ || !destroy_) return {};
    device.instance->GetPhysicalDeviceProperties(device.physical, &props_);
    std::vector<uint8_t> bytes;
    int fd = open(name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd >= 0) {
      struct stat st{};
      if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == getuid() &&
          !(st.st_mode & 0077) && st.st_size >= off_t(sizeof(Header)+sizeof(VkPipelineCacheHeaderVersionOne)) &&
          st.st_size <= off_t(kMaxBytes + sizeof(Header))) {
        Header h{};
        bytes.resize(size_t(st.st_size)-sizeof(h));
        if (read(fd, &h, sizeof(h)) != sizeof(h) || read(fd, bytes.data(), bytes.size()) != ssize_t(bytes.size()) ||
            h.tag != kTag || h.driver != props_.driverVersion || h.size != bytes.size() ||
            h.check != Check(bytes) || !Compatible(bytes)) bytes.clear();
      }
      close(fd);
    }
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = bytes.size();
    ci.pInitialData = bytes.empty() ? nullptr : bytes.data();
    if (create(dev_, &ci, nullptr, &handle_) != VK_SUCCESS) {
      ci.initialDataSize = 0;
      ci.pInitialData = nullptr;
      if (bytes.empty() || create(dev_, &ci, nullptr, &handle_) != VK_SUCCESS) handle_ = VK_NULL_HANDLE;
    }
#else
    (void)device;
#endif
    return handle_;
  }
  void Save() {
#ifndef _WIN32
    size_t n = 0;
    if (!handle_ || get_(dev_, handle_, &n, nullptr) != VK_SUCCESS ||
        n <= sizeof(VkPipelineCacheHeaderVersionOne) || n > kMaxBytes) return;
    std::vector<uint8_t> bytes(n);
    if (get_(dev_, handle_, &n, bytes.data()) != VK_SUCCESS || n != bytes.size() || !Compatible(bytes)) return;
    Header h{kTag, props_.driverVersion, uint32_t(n), Check(bytes)};
    auto tmp = path_ + ".XXXXXX";
    int fd = mkstemp(tmp.data());
    if (fd < 0) return;
    const bool ok = write(fd, &h, sizeof(h)) == sizeof(h) && write(fd, bytes.data(), n) == ssize_t(n);
    if (close(fd) || !ok || rename(tmp.c_str(), path_.c_str())) unlink(tmp.c_str());
#endif
  }
 private:
  static constexpr size_t kMaxBytes = 8u << 20;
  static constexpr uint32_t kTag = 0x5a464712;  // bump with shader revisions
  struct Header { uint32_t tag, driver, size, check; };
  static uint32_t Check(const std::vector<uint8_t>& bytes) {
    uint32_t sum = 2166136261u;
    for (auto b : bytes) sum = (sum ^ b) * 16777619u;
    return sum;
  }
  bool Compatible(const std::vector<uint8_t>& bytes) const {
    VkPipelineCacheHeaderVersionOne id{};
    if (bytes.size() < sizeof(id)) return false;
    std::memcpy(&id, bytes.data(), sizeof(id));
    return id.headerSize == sizeof(id) && id.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           id.vendorID == props_.vendorID && id.deviceID == props_.deviceID &&
           !std::memcmp(id.pipelineCacheUUID, props_.pipelineCacheUUID, VK_UUID_SIZE);
  }
  VkDevice dev_{};
  VkPhysicalDeviceProperties props_{};
  VkPipelineCache handle_{};
  PFN_vkGetPipelineCacheData get_{};
  PFN_vkDestroyPipelineCache destroy_{};
  std::string path_;
};
}  // namespace zfgl
