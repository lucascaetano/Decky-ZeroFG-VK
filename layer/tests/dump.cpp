// SPDX-License-Identifier: Apache-2.0
// Test builds only (ZFGL_DUMP): writes the first generated frames as PPM files into ZEROFG_DUMP, for tests/check_dump.py.
#include <stdio.h>
#include <stdlib.h>

#include "swapchain.h"

namespace zfgl {

namespace {
constexpr uint32_t kMaxFiles = 24;
template <typename F>
F Load(const Device& device, const char* name) {
  return reinterpret_cast<F>(device.gdpa(device.handle, name));
}
}  // namespace

void Swapchain::RecordDump(VkCommandBuffer cmd, uint32_t slot, VkImage image) {
  DumpBuffer& dump = dumps_[slot];
  if (!dump.buffer) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = VkDeviceSize(extent_.width) * extent_.height * 4;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    Load<PFN_vkCreateBuffer>(device_, "vkCreateBuffer")(device_.handle, &info, nullptr, &dump.buffer);
    VkMemoryRequirements needs{};
    Load<PFN_vkGetBufferMemoryRequirements>(device_, "vkGetBufferMemoryRequirements")(device_.handle, dump.buffer, &needs);
    VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate.allocationSize = needs.size;
    constexpr VkMemoryPropertyFlags kFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < device_.memory.memoryTypeCount; ++i) {
      if ((needs.memoryTypeBits & (1u << i)) && (device_.memory.memoryTypes[i].propertyFlags & kFlags) == kFlags) {
        allocate.memoryTypeIndex = i;
        break;
      }
    }
    device_.AllocateMemory(device_.handle, &allocate, nullptr, &dump.memory);
    Load<PFN_vkBindBufferMemory>(device_, "vkBindBufferMemory")(device_.handle, dump.buffer, dump.memory, 0);
    Load<PFN_vkMapMemory>(device_, "vkMapMemory")(device_.handle, dump.memory, 0, VK_WHOLE_SIZE, 0, &dump.data);
  }
  VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT};
  device_.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0,
                             nullptr, 0, nullptr);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {extent_.width, extent_.height, 1};
  Load<PFN_vkCmdCopyImageToBuffer>(device_, "vkCmdCopyImageToBuffer")(cmd, image, VK_IMAGE_LAYOUT_GENERAL, dump.buffer, 1,
                                                                      &region);
}

void Swapchain::WriteDump(uint32_t slot) {
  const char* folder = getenv("ZEROFG_DUMP");
  if (!folder || dump_files_ >= kMaxFiles) return;
  const std::string path = std::string(folder) + "/gen" + std::to_string(dump_files_++) + ".ppm";
  FILE* file = fopen(path.c_str(), "wb");
  if (!file) return;
  fprintf(file, "P6 %u %u 255\n", extent_.width, extent_.height);
  const auto* pixel = static_cast<const uint8_t*>(dumps_[slot].data);
  const bool bgra = unorm_format_ == VK_FORMAT_B8G8R8A8_UNORM;
  for (uint64_t i = 0; i < uint64_t(extent_.width) * extent_.height; ++i, pixel += 4) {
    const uint8_t rgb[3] = {pixel[bgra ? 2 : 0], pixel[1], pixel[bgra ? 0 : 2]};
    fwrite(rgb, 1, 3, file);
  }
  fclose(file);
}

// One line per present, in ns: when it was made, the vsync planned for it, 1 for a real frame, when the present returned, when
// the game issued the pair and when the GPU finished it.
void Swapchain::WriteTrace(const Job& job, const Output& output, uint64_t started, uint64_t ended) {
  static FILE* const file = [] {
    const char* folder = getenv("ZEROFG_DUMP");
    return folder ? fopen((std::string(folder) + "/presents.csv").c_str(), "w") : nullptr;
  }();
  if (!file) return;
  for (const uint64_t value : {started, output.show_ns, uint64_t(output.real), ended, job.issue_ns, job.done_ns}) {
    fprintf(file, "%llu,", static_cast<unsigned long long>(value));
  }
  fputc(10, file);
  fflush(file);
}

void Swapchain::DestroyDumps() {
  for (DumpBuffer& dump : dumps_) {
    Load<PFN_vkDestroyBuffer>(device_, "vkDestroyBuffer")(device_.handle, dump.buffer, nullptr);
    device_.FreeMemory(device_.handle, dump.memory, nullptr);
    dump = {};
  }
}

}  // namespace zfgl
