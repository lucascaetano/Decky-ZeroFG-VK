// SPDX-License-Identifier: Apache-2.0
// Test builds only (ZFGL_DUMP): writes the first generated frames as PPM files into ZEROFG_DUMP, for tests/check_dump.py.
#include <stdio.h>
#include <stdlib.h>

#include <cstring>
#include <utility>

#include "swapchain.h"

namespace zfgl {

namespace {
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

void Swapchain::WriteDump(uint32_t slot, bool prediction) {
  const char* folder = getenv("ZEROFG_DUMP");
  if (!folder || dump_files_ >= kMaxFiles) return;
  if (prediction && getenv("ZEROFG_DUMP_PAIR")) {
    WriteImage(std::string(folder) + "/source" + std::to_string(dump_files_) + ".ppm", kSlots + 1 + slot);
    WriteImage(std::string(folder) + "/previous" + std::to_string(dump_files_) + ".ppm", 2 * kSlots + 1 + slot);
  }
  WriteImage(std::string(folder) + "/gen" + std::to_string(dump_files_++) + ".ppm", slot);
}

void Swapchain::WriteImage(const std::string& path, uint32_t slot) {
  FILE* file = fopen(path.c_str(), "wb");
  if (!file) return;
  fprintf(file, "P6 %u %u 255\n", extent_.width, extent_.height);
  const auto* pixel = static_cast<const uint8_t*>(dumps_[slot].data);
  const bool bgra = unorm_format_ == VK_FORMAT_B8G8R8A8_UNORM;
  const bool high_red = unorm_format_ == VK_FORMAT_A2R10G10B10_UNORM_PACK32;
  const bool packed = high_red || unorm_format_ == VK_FORMAT_A2B10G10R10_UNORM_PACK32;
  std::vector<uint8_t> row(size_t(extent_.width) * 3);
  for (uint32_t y = 0; y < extent_.height; ++y) {
    for (uint32_t x = 0; x < extent_.width; ++x, pixel += 4) {
      if (packed) {
        uint32_t rgb;
        std::memcpy(&rgb, pixel, sizeof(rgb));
        row[3 * x] = uint8_t(rgb >> (high_red ? 22 : 2));
        row[3 * x + 1] = uint8_t(rgb >> 12);
        row[3 * x + 2] = uint8_t(rgb >> (high_red ? 2 : 22));
        continue;
      }
      row[3 * x] = pixel[bgra ? 2 : 0];
      row[3 * x + 1] = pixel[1];
      row[3 * x + 2] = pixel[bgra ? 0 : 2];
    }
    fwrite(row.data(), 1, row.size(), file);
  }
  fclose(file);
}

// A prediction can be cancelled after its real was handed off. Keep this
// distinct from the presentations so missing or duplicate frames stay visible.
void Swapchain::TraceCancelledPrediction(uint64_t issue, bool late) {
  static FILE* const file = [] {
    const char* folder = getenv("ZEROFG_DUMP");
    return folder ? fopen((std::string(folder) + "/cancelled.csv").c_str(), "w") : nullptr;
  }();
  if (!file) return;
  fprintf(file, "%llu,%d\n", static_cast<unsigned long long>(issue), int(late));
  fflush(file);
}

// One line per present, in ns: driver call, planned vsync (Deck: planned driver call), 1 for a real frame,
// when the present returned, when the game issued the pair, observed fence (0 for a direct real), prediction flag.
// A Deck real with no fence and no planned time is passthrough, including
// native mode and shader warm-up. Count it when replaying the display queue.
// The last column is the signed driver result. A rejected direct real must cancel its prediction.
void Swapchain::WriteTrace(const Job& job, const Output& output, uint64_t started, uint64_t ended, VkResult result) {
  static FILE* const file = [] {
    const char* folder = getenv("ZEROFG_DUMP");
    return folder ? fopen((std::string(folder) + "/presents.csv").c_str(), "w") : nullptr;
  }();
  if (!file) return;
  for (const uint64_t value : {started, output.show_ns, uint64_t(output.real), ended, job.issue_ns, job.done_ns,
                               uint64_t(job.ahead > 0)}) {
    fprintf(file, "%llu,", static_cast<unsigned long long>(value));
  }
  fprintf(file, "%d\n", int(result));
  fflush(file);
}

// With ZEROFG_DUMP_PRESENTED: a picture as it goes to the display, the game's own frames included. The commands that made it
// are submitted already, and it is not presented yet. Slow: it waits for the GPU.
void Swapchain::DumpPresented(Queue& queue, VkImage image) {
  const char* folder = getenv("ZEROFG_DUMP");
  if (!folder || !getenv("ZEROFG_DUMP_PRESENTED") || presented_files_ >= kMaxFiles) return;
  const VkDevice dev = device_.handle;
  VkCommandPool pool;
  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool_info.queueFamilyIndex = queue.family;
  device_.CreateCommandPool(dev, &pool_info, nullptr, &pool);
  VkCommandBuffer cmd;
  VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
  device_.AllocateCommandBuffers(dev, &allocate, &cmd);
  device_.set_loader_data(dev, cmd);
  const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  device_.BeginCommandBuffer(cmd, &begin);
  constexpr VkPipelineStageFlags kAll = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
  barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  device_.CmdPipelineBarrier(cmd, kAll, kAll, 0, 0, nullptr, 0, nullptr, 1, &barrier);
  RecordDump(cmd, kSlots, image);
  std::swap(barrier.oldLayout, barrier.newLayout);
  barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT;
  barrier.dstAccessMask = 0;
  device_.CmdPipelineBarrier(cmd, kAll, kAll, 0, 0, nullptr, 0, nullptr, 1, &barrier);
  device_.EndCommandBuffer(cmd);
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &cmd;
  {
    std::lock_guard<std::mutex> lock(queue.mutex);
    device_.QueueSubmit(queue.handle, 1, &submit, VK_NULL_HANDLE);
    device_.QueueWaitIdle(queue.handle);
  }
  WriteImage(std::string(folder) + "/shown" + std::to_string(presented_files_++) + ".ppm", kSlots);
  device_.DestroyCommandPool(dev, pool, nullptr);
}

void Swapchain::DestroyDumps() {
  for (DumpBuffer& dump : dumps_) {
    Load<PFN_vkDestroyBuffer>(device_, "vkDestroyBuffer")(device_.handle, dump.buffer, nullptr);
    device_.FreeMemory(device_.handle, dump.memory, nullptr);
    dump = {};
  }
}

}  // namespace zfgl
