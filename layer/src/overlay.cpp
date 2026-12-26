// SPDX-License-Identifier: Apache-2.0
#include "overlay.h"

#include <algorithm>

#include "overlay_text.h"

namespace zfgl {

namespace {
constexpr uint32_t kMargin = 4;  // dots between the text's box and the picture's edges
constexpr uint64_t kFenceNs = 2000000000ull;
// On an HDR10 picture 1.0 is 10000 nits. This is about 200.
constexpr double kPqWhite = 0.58;
}  // namespace

Overlay::Overlay(Device& device, VkExtent2D extent, VkFormat unorm_format, bool pq, size_t images)
    : device_(device), extent_(extent), format_(unorm_format), pq_(pq), scale_(TextScale(extent.height)), images_(images) {}

uint32_t Overlay::Colour(double red, double green, double blue) const {
  const double white = pq_ ? kPqWhite : 1.0;
  const auto level = [&](double value, uint32_t most) { return uint32_t(value * white * most + 0.5); };
  switch (format_) {
    case VK_FORMAT_B8G8R8A8_UNORM:
      return 0xFFu << 24 | level(red, 255) << 16 | level(green, 255) << 8 | level(blue, 255);
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
      return 3u << 30 | level(blue, 1023) << 20 | level(green, 1023) << 10 | level(red, 1023);
    case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
      return 3u << 30 | level(red, 1023) << 20 | level(green, 1023) << 10 | level(blue, 1023);
    default:  // R8G8B8A8 and A8B8G8R8_PACK32, which are the same in memory
      return 0xFFu << 24 | level(blue, 255) << 16 | level(green, 255) << 8 | level(red, 255);
  }
}

bool Overlay::Create(Queue& queue) {
  const VkDevice dev = device_.handle;
  queue_ = &queue;
  text_size_ = VkDeviceSize(extent_.width) * kTextHeight * scale_ * sizeof(uint32_t);
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = text_size_ * kTexts;
  info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  if (device_.CreateBuffer(dev, &info, nullptr, &buffer_) != VK_SUCCESS) return false;
  VkMemoryRequirements needs{};
  device_.GetBufferMemoryRequirements(dev, buffer_, &needs);
  constexpr VkMemoryPropertyFlags kFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  uint32_t type = 0;
  while (type < device_.memory.memoryTypeCount &&
         !((needs.memoryTypeBits >> type & 1) && (device_.memory.memoryTypes[type].propertyFlags & kFlags) == kFlags)) {
    ++type;
  }
  VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocate.allocationSize = needs.size;
  allocate.memoryTypeIndex = type;
  void* data = nullptr;
  if (type == device_.memory.memoryTypeCount || device_.AllocateMemory(dev, &allocate, nullptr, &memory_) != VK_SUCCESS ||
      device_.BindBufferMemory(dev, buffer_, memory_, 0) != VK_SUCCESS ||
      device_.MapMemory(dev, memory_, 0, VK_WHOLE_SIZE, 0, &data) != VK_SUCCESS) {
    return false;
  }
  pixels_ = static_cast<uint32_t*>(data);

  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pool.queueFamilyIndex = queue.family;
  if (device_.CreateCommandPool(dev, &pool, nullptr, &pool_) != VK_SUCCESS) return false;
  VkCommandBufferAllocateInfo buffers{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  buffers.commandPool = pool_;
  buffers.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  buffers.commandBufferCount = 1;
  const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  for (PerImage& image : images_) {
    if (device_.AllocateCommandBuffers(dev, &buffers, &image.cmd) != VK_SUCCESS ||
        device_.set_loader_data(dev, image.cmd) != VK_SUCCESS ||
        device_.CreateFence(dev, &fence, nullptr, &image.fence) != VK_SUCCESS ||
        device_.CreateSemaphore(dev, &semaphore, nullptr, &image.ready) != VK_SUCCESS) {
      return false;
    }
  }
  return true;
}

void Overlay::Destroy() {
  if (!queue_) return;
  const VkDevice dev = device_.handle;
  {
    // The presents still hold the semaphores, and the layer's other submissions read the buffer.
    std::lock_guard<std::mutex> lock(queue_->mutex);
    device_.QueueWaitIdle(queue_->handle);
  }
  for (PerImage& image : images_) {
    device_.DestroyFence(dev, image.fence, nullptr);
    device_.DestroySemaphore(dev, image.ready, nullptr);
    image = {};
  }
  device_.DestroyCommandPool(dev, pool_, nullptr);
  device_.DestroyBuffer(dev, buffer_, nullptr);
  device_.FreeMemory(dev, memory_, nullptr);
  pool_ = VK_NULL_HANDLE;
  buffer_ = VK_NULL_HANDLE;
  memory_ = VK_NULL_HANDLE;
  pixels_ = nullptr;
  queue_ = nullptr;
  drawn_text_.clear();
}

void Overlay::Draw() {
  drawn_text_ = next_text_;
  box_ = {};
  TextBox box;
  // Smaller letters where the line is too long for the picture, and none when even those do not fit.
  for (uint32_t scale = scale_; scale; --scale) {
    box = DrawText(drawn_text_, scale);
    if (box.width + 2 * kMargin * scale <= extent_.width && box.height + 2 * kMargin * scale <= extent_.height) break;
    box = {};
  }
  if (!box.width) return;
  text_ = (text_ + 1) % kTexts;
  const uint32_t colours[] = {Colour(0.04, 0.07, 0.12), Colour(0.95, 0.95, 0.95), Colour(0.18, 0.83, 0.75)};
  uint32_t* const out = pixels_ + text_ * text_size_ / sizeof(uint32_t);
  for (size_t i = 0; i < box.ink.size(); ++i) out[i] = colours[box.ink[i]];
  box_ = {box.width, box.height};
}

bool Overlay::Prepare(Queue& queue) {
  if (failed_ || next_text_.empty()) return false;
  if (queue_ != &queue) {
    Destroy();
    // Any other queue could only copy whole tiles.
    failed_ = !(queue.flags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) || !Create(queue);
    if (failed_) {
      Destroy();
      Log("no overlay: could not create the Vulkan resources");
      return false;
    }
  }
  if (drawn_text_ != next_text_) Draw();
  return box_.width != 0;
}

void Overlay::Record(VkCommandBuffer cmd, VkImage image, VkImageLayout layout) {
  const uint32_t margin = kMargin * (box_.height / kTextHeight);
  VkBufferImageCopy region{};
  region.bufferOffset = text_ * text_size_;
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageOffset = {int32_t(extent_.width - margin - box_.width), int32_t(margin), 0};
  region.imageExtent = {box_.width, box_.height, 1};
  device_.CmdCopyBufferToImage(cmd, buffer_, image, layout, 1, &region);
}

VkSemaphore Overlay::Submit(Queue& queue, uint32_t index, VkImage image, uint32_t wait_count, const VkSemaphore* waits) {
  const VkDevice dev = device_.handle;
  PerImage& own = images_[index];
  // The image was presented and acquired since: this only waits when something is wrong.
  if (own.submitted && device_.WaitForFences(dev, 1, &own.fence, VK_TRUE, kFenceNs) != VK_SUCCESS) return VK_NULL_HANDLE;
  device_.ResetFences(dev, 1, &own.fence);
  own.submitted = false;
  device_.ResetCommandBuffer(own.cmd, 0);
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  device_.BeginCommandBuffer(own.cmd, &begin);
  constexpr VkPipelineStageFlags kAll = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, kTransfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
  const auto before = Barrier(image, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  device_.CmdPipelineBarrier(own.cmd, kAll, kTransfer, 0, 0, nullptr, 0, nullptr, 1, &before);
  Record(own.cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  const auto after = Barrier(image, VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  device_.CmdPipelineBarrier(own.cmd, kTransfer, kAll, 0, 0, nullptr, 0, nullptr, 1, &after);
  if (device_.EndCommandBuffer(own.cmd) != VK_SUCCESS) return VK_NULL_HANDLE;

  const std::vector<VkPipelineStageFlags> stages(wait_count, kAll);
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.waitSemaphoreCount = wait_count;
  submit.pWaitSemaphores = waits;
  submit.pWaitDstStageMask = stages.data();
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &own.cmd;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &own.ready;
  std::lock_guard<std::mutex> lock(queue.mutex);
  own.submitted = device_.QueueSubmit(queue.handle, 1, &submit, own.fence) == VK_SUCCESS;
  if (!own.submitted) failed_ = true;
  return own.submitted ? own.ready : VK_NULL_HANDLE;
}

}  // namespace zfgl
