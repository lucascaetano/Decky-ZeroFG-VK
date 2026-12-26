// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <string>
#include <vector>

#include "device.h"

namespace zfgl {

// A line of text in the top right corner of the swapchain's images. The CPU draws it, about once a second, and every frame
// copies it over: a copy needs no pipeline and works with any format. The top left is where Steam puts its own.
//
// It is used by the thread that presents for the game alone.
class Overlay {
 public:
  Overlay(Device& device, VkExtent2D extent, VkFormat unorm_format, bool pq, size_t images);
  ~Overlay() { Destroy(); }
  Overlay(const Overlay&) = delete;
  Overlay& operator=(const Overlay&) = delete;

  // At most once a second: the frames before may still be copying one of the texts before.
  void SetText(const std::string& text) { next_text_ = text; }
  // Whether there is something to draw. Makes what it needs the first time, for this queue.
  bool Prepare(Queue& queue);
  // The image is in `layout` (general or transfer destination), and what came before is made visible to transfer writes.
  void Record(VkCommandBuffer cmd, VkImage image, VkImageLayout layout);
  // Draws on an image that is ready to be presented, with a submission of its own. The present has to wait for the semaphore
  // it gives. Null when nothing was submitted: the game's semaphores are then still to be waited for.
  VkSemaphore Submit(Queue& queue, uint32_t index, VkImage image, uint32_t wait_count, const VkSemaphore* waits);
  void Destroy();

 private:
  static constexpr uint32_t kTexts = 4;
  struct PerImage {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore ready = VK_NULL_HANDLE;  // reused only once the image is acquired again
    bool submitted = false;
  };

  bool Create(Queue& queue);
  void Draw();
  uint32_t Colour(double red, double green, double blue) const;

  Device& device_;
  const VkExtent2D extent_;
  const VkFormat format_;
  const bool pq_;
  uint32_t scale_ = 1;
  bool failed_ = false;
  Queue* queue_ = nullptr;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  uint32_t* pixels_ = nullptr;
  VkDeviceSize text_size_ = 0;  // bytes for each of the kTexts
  uint32_t text_ = 0;
  std::string next_text_, drawn_text_;
  VkExtent2D box_{};
  VkCommandPool pool_ = VK_NULL_HANDLE;
  std::vector<PerImage> images_;
};

}  // namespace zfgl
