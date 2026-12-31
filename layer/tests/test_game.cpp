// SPDX-License-Identifier: Apache-2.0
// A small Vulkan 1.1 "game" to run the layer under: a textured scene with a moving box, drawn by the CPU and copied into the
// swapchain. Run it through layer/tests/run.py, which sets the layer, the validation layers and the checks.
//
//   test_game [--frames N] [--fps N[,N...]] [--vary] [--size WxH] [--srgb] [--10bit] [--x11] [--resize] [--worker]
//             [--present-id] [--present-id2] [--mailbox] [--late N] [--motion-test] [--no-catch-up] [--hitches]
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "test_clock.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

typedef struct _XDisplay Display;
typedef unsigned long Window;
typedef unsigned long VisualID;
#include <vulkan/vulkan_xlib.h>

#define FUNCTIONS(X)                                                                                                       \
  X(CreateInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
  X(CreateDevice) X(CreateHeadlessSurfaceEXT) X(CreateXlibSurfaceKHR) X(DestroySurfaceKHR) X(DestroyInstance)              \
  X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR)   \
  X(CreateDebugUtilsMessengerEXT) X(DestroyDebugUtilsMessengerEXT) X(DestroyDevice) X(GetDeviceQueue) X(DeviceWaitIdle)    \
  X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR)          \
  X(QueueSubmit) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences) X(CreateSemaphore) X(DestroySemaphore)     \
  X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer)           \
  X(CmdPipelineBarrier) X(CmdCopyBufferToImage) X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements)            \
  X(AllocateMemory) X(FreeMemory) X(BindBufferMemory) X(MapMemory) X(WaitForPresentKHR)            \
  X(WaitForPresent2KHR)

#define X(name) static PFN_vk##name vk##name;
FUNCTIONS(X)
#undef X

static std::atomic<int> g_errors{0};

#define CHECK(call)                                                       \
  do {                                                                    \
    const VkResult r = (call);                                            \
    if (r < 0) {                                                          \
      fprintf(stderr, "FAILED %s = %d (line %d)\n", #call, r, __LINE__);  \
      exit(3);                                                            \
    }                                                                     \
  } while (0)

static VKAPI_ATTR VkBool32 VKAPI_CALL OnMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                                const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
  fprintf(stderr, "VALIDATION: %s\n", data->pMessage);
  ++g_errors;
  return VK_FALSE;
}

static uint64_t Now() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec)) / TestClockScale();
}

// A fixed texture with a bright box that moves 8 px per frame.
static void Draw(uint8_t* out, int width, int height, uint32_t frame, bool ten_bit, bool bgra, bool motion_test) {
  // An optional reversal, stop, hard cut and stationary two-pixel HUD stroke.
  const int t = int(frame % 36);
  const int box = motion_test ? 40 + 8 * (t <= 10 ? t : t < 20 ? 20 - t : 0) : 40 + int(frame * 8) % (width - 200);
  auto* pixels = reinterpret_cast<uint32_t*>(out);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      uint32_t r = uint32_t(40 + ((x * 7) ^ (y * 5)) % 40), g = uint32_t(50 + x * 60 / width), b = uint32_t(60 + y * 60 / height);
      if (x >= box && x < box + 120 && y >= height / 3 && y < height / 3 + 120) {
        const bool cell = (((x - box) / 15) + ((y - height / 3) / 15)) & 1;
        r = 250;
        g = cell ? 230 : 160;
        b = 30;
      }
      if (motion_test && t >= 26) r = 20, g = 44, b = 190;
      if (motion_test && x >= 152 && x < 154 && y >= height / 3 + 10 && y < height / 3 + 45) r = g = b = 255;
      if (ten_bit) pixels[y * width + x] = 3u << 30 | (bgra ? r : b) << 22 | g << 12 | (bgra ? b : r) << 2;
      else pixels[y * width + x] = 0xffu << 24 | (bgra ? r << 16 | g << 8 | b : b << 16 | g << 8 | r);
    }
  }
}

int main(int argc, char** argv) {
  int frames = 120, width = 640, height = 360;
  std::vector<int> rates{30};
  bool srgb = false, ten_bit = false, x11 = false, resize = false, worker = false, use_present_id = false, mailbox = false;
  bool motion_test = false;
  bool hitches = false;
  bool vary = false;
#ifndef ZFGL_ON_DEVICE
  bool ticks = false, alternate = false;
#endif
  uint64_t ramp = 0;
#ifdef ZFGL_ON_DEVICE
  bool no_catch_up = true;
#else
  bool no_catch_up = false;
#endif
  bool use_present_id2 = false;
  size_t late = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--frames") frames = atoi(argv[++i]);
    else if (arg == "--fps") {
      rates.clear();
      std::istringstream list(argv[++i]);
      for (std::string value; std::getline(list, value, ','); ) rates.push_back(atoi(value.c_str()));
      if (rates.empty()) return 2;
    }
    else if (arg == "--size") sscanf(argv[++i], "%dx%d", &width, &height);
    else if (arg == "--srgb") srgb = true;
    else if (arg == "--10bit") ten_bit = true;
    else if (arg == "--x11") x11 = true;
    else if (arg == "--resize") resize = true;
    else if (arg == "--worker") worker = true;
    else if (arg == "--motion-test") motion_test = true;
    else if (arg == "--hitches") hitches = true;
    else if (arg == "--vary") vary = true;
#ifndef ZFGL_ON_DEVICE
    else if (arg == "--ticks") ticks = true;
    else if (arg == "--alternate") alternate = true;
#endif
    else if (arg == "--no-catch-up") no_catch_up = true;
    else if (arg == "--present-id") use_present_id = true;
    else if (arg == "--present-id2") use_present_id2 = true;
    else if (arg == "--mailbox") mailbox = true;
    else if (arg == "--late") late = size_t(atoi(argv[++i]));  // submissions between a frame's own and its present
    else return fprintf(stderr, "unknown option %s\n", argv[i]), 2;
  }
  if (vary) {
    for (int rate : rates) if (rate <= 0) return fprintf(stderr, "--vary needs positive rates\n"), 2;
  }
#ifndef ZFGL_ON_DEVICE
  if ((ticks || alternate) && (vary || hitches || rates.size() != 1 ||
      rates[0] < 30 || rates[0] > 60 || (alternate && (ticks || rates[0] != 40)))) return 2;
#endif

  void* library = dlopen("libvulkan.so.1", RTLD_NOW);
  if (!library) return fprintf(stderr, "%s\n", dlerror()), 2;
  auto gipa = PFN_vkGetInstanceProcAddr(dlsym(library, "vkGetInstanceProcAddr"));
  vkCreateInstance = PFN_vkCreateInstance(gipa(nullptr, "vkCreateInstance"));

  // Vulkan 1.1 and no features: what the engine needs has to come from the layer.
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_1;
  std::vector<const char*> extensions = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
                                         x11 ? VK_KHR_XLIB_SURFACE_EXTENSION_NAME : VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
  if (use_present_id2) extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
  VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  instance_info.pApplicationInfo = &app;
  instance_info.enabledExtensionCount = uint32_t(extensions.size());
  instance_info.ppEnabledExtensionNames = extensions.data();
  VkInstance instance;
  CHECK(vkCreateInstance(&instance_info, nullptr, &instance));
#define X(name) vk##name = PFN_vk##name(gipa(instance, "vk" #name));
  FUNCTIONS(X)
#undef X
  VkDebugUtilsMessengerCreateInfoEXT messenger_info{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
  messenger_info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  messenger_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
  messenger_info.pfnUserCallback = OnMessage;
  VkDebugUtilsMessengerEXT messenger;
  CHECK(vkCreateDebugUtilsMessengerEXT(instance, &messenger_info, nullptr, &messenger));

  uint32_t count = 1;
  VkPhysicalDevice physical;
  CHECK(vkEnumeratePhysicalDevices(instance, &count, &physical));

  VkSurfaceKHR surface;
  void* x11_library = nullptr;
  Display* display = nullptr;
  int (*sync)(Display*, int) = nullptr;
  if (x11) {
    x11_library = dlopen("libX11.so.6", RTLD_NOW);
    if (!x11_library) return fprintf(stderr, "%s\n", dlerror()), 2;
    reinterpret_cast<int (*)()>(dlsym(x11_library, "XInitThreads"))();
    display = reinterpret_cast<Display* (*)(const char*)>(dlsym(x11_library, "XOpenDisplay"))(nullptr);
    if (!display) return fprintf(stderr, "no X display\n"), 2;
    const Window root = reinterpret_cast<Window (*)(Display*)>(dlsym(x11_library, "XDefaultRootWindow"))(display);
    const Window window = reinterpret_cast<Window (*)(Display*, Window, int, int, unsigned, unsigned, unsigned, unsigned long,
                                                      unsigned long)>(dlsym(x11_library, "XCreateSimpleWindow"))(
        display, root, 0, 0, unsigned(width), unsigned(height), 0, 0, 0);
    reinterpret_cast<int (*)(Display*, Window)>(dlsym(x11_library, "XMapWindow"))(display, window);
    sync = reinterpret_cast<int (*)(Display*, int)>(dlsym(x11_library, "XSync"));
    sync(display, 0);
    VkXlibSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR, nullptr, 0, display, window};
    CHECK(vkCreateXlibSurfaceKHR(instance, &info, nullptr, &surface));
  } else {
    VkHeadlessSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
    CHECK(vkCreateHeadlessSurfaceEXT(instance, &info, nullptr, &surface));
  }

  VkBool32 supported = VK_FALSE;
  vkGetPhysicalDeviceSurfaceSupportKHR(physical, 0, surface, &supported);
  if (!supported) return fprintf(stderr, "queue family 0 can't present\n"), 2;
  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue_info.queueCount = 1;
  queue_info.pQueuePriorities = &priority;
  std::vector<const char*> device_extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkPhysicalDevicePresentWaitFeaturesKHR wait_feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR, nullptr,
                                                      VK_TRUE};
  VkPhysicalDevicePresentIdFeaturesKHR id_feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR, &wait_feature,
                                                  VK_TRUE};
  VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  if (use_present_id) {
    device_extensions.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
    device_extensions.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
    device_info.pNext = &id_feature;
  }
  VkPhysicalDevicePresentWait2FeaturesKHR wait2_feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR, nullptr,
                                                        VK_TRUE};
  VkPhysicalDevicePresentId2FeaturesKHR id2_feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR, &wait2_feature,
                                                    VK_TRUE};
  if (use_present_id2) {
    device_extensions.push_back(VK_KHR_PRESENT_ID_2_EXTENSION_NAME);
    device_extensions.push_back(VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME);
    device_info.pNext = &id2_feature;
  }
  device_info.queueCreateInfoCount = 1;
  device_info.pQueueCreateInfos = &queue_info;
  device_info.enabledExtensionCount = uint32_t(device_extensions.size());
  device_info.ppEnabledExtensionNames = device_extensions.data();
  VkDevice device;
  const VkResult created_device = vkCreateDevice(physical, &device_info, nullptr, &device);
  if (created_device == VK_ERROR_EXTENSION_NOT_PRESENT) return fprintf(stderr, "SKIP: the driver has no present_id\n"), 77;
  CHECK(created_device);
  VkQueue queue;
  vkGetDeviceQueue(device, 0, 0, &queue);

  count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, formats.data());
  VkSurfaceFormatKHR format{};
  for (const VkSurfaceFormatKHR& f : formats) {
    const bool wanted = ten_bit ? f.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || f.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32
                        : srgb  ? f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB
                                : f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM;
    if (wanted && !format.format) format = f;
  }
  if (!format.format) return fprintf(stderr, "SKIP: the surface does not offer the format\n"), 77;
  const bool bgra = format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_B8G8R8A8_SRGB ||
                    format.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32;

  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  std::vector<VkImage> images;
  std::vector<VkSemaphore> rendered;
  const VkSemaphoreCreateInfo semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  const auto create_swapchain = [&] {
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps);
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface;
    if (use_present_id2) info.flags = VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR;
    info.minImageCount = caps.minImageCount > 3 ? caps.minImageCount : 3;
    info.minImageCount += uint32_t(late);
    info.imageFormat = format.format;
    info.imageColorSpace = format.colorSpace;
    info.imageExtent = {uint32_t(width), uint32_t(height)};
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mailbox ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    info.oldSwapchain = swapchain;
    VkSwapchainKHR created;
    CHECK(vkCreateSwapchainKHR(device, &info, nullptr, &created));
    if (swapchain) {
      vkDeviceWaitIdle(device);
      vkDestroySwapchainKHR(device, swapchain, nullptr);
    }
    swapchain = created;
    uint32_t n = 0;
    vkGetSwapchainImagesKHR(device, swapchain, &n, nullptr);
    images.resize(n);
    vkGetSwapchainImagesKHR(device, swapchain, &n, images.data());
    for (VkSemaphore s : rendered) vkDestroySemaphore(device, s, nullptr);
    rendered.assign(n, VK_NULL_HANDLE);
    for (VkSemaphore& s : rendered) CHECK(vkCreateSemaphore(device, &semaphore_info, nullptr, &s));
  };
  create_swapchain();

  constexpr int kInFlight = 2;
  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  VkCommandPool pool;
  CHECK(vkCreateCommandPool(device, &pool_info, nullptr, &pool));
  VkCommandBuffer cmds[kInFlight];
  VkCommandBufferAllocateInfo cmd_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  cmd_info.commandPool = pool;
  cmd_info.commandBufferCount = kInFlight;
  CHECK(vkAllocateCommandBuffers(device, &cmd_info, cmds));
  VkFence fences[kInFlight], worker_fence;
  VkSemaphore acquired[kInFlight];
  VkBuffer buffers[kInFlight];
  VkDeviceMemory memories[kInFlight];
  uint8_t* mapped[kInFlight];
  VkPhysicalDeviceMemoryProperties memory{};
  vkGetPhysicalDeviceMemoryProperties(physical, &memory);
  VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  CHECK(vkCreateFence(device, &fence_info, nullptr, &worker_fence));
  fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  for (int i = 0; i < kInFlight; ++i) {
    CHECK(vkCreateFence(device, &fence_info, nullptr, &fences[i]));
    CHECK(vkCreateSemaphore(device, &semaphore_info, nullptr, &acquired[i]));
    VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = VkDeviceSize(width) * height * 4;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    CHECK(vkCreateBuffer(device, &buffer_info, nullptr, &buffers[i]));
    VkMemoryRequirements needs{};
    vkGetBufferMemoryRequirements(device, buffers[i], &needs);
    VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size, 0};
    constexpr VkMemoryPropertyFlags kFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    while (!(needs.memoryTypeBits >> allocate.memoryTypeIndex & 1) ||
           (memory.memoryTypes[allocate.memoryTypeIndex].propertyFlags & kFlags) != kFlags) {
      ++allocate.memoryTypeIndex;
    }
    CHECK(vkAllocateMemory(device, &allocate, nullptr, &memories[i]));
    CHECK(vkBindBufferMemory(device, buffers[i], memories[i], 0));
    CHECK(vkMapMemory(device, memories[i], 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&mapped[i])));
  }

  // Another thread of the game on the same queue, under the game's own lock as Vulkan demands.
  std::mutex queue_mutex;
  std::atomic<bool> stop{false};
  std::thread worker_thread;
  if (worker) {
    worker_thread = std::thread([&] {
      while (!stop) {
        const VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        {
          std::lock_guard<std::mutex> lock(queue_mutex);
          vkQueueSubmit(queue, 1, &submit, worker_fence);
        }
        vkWaitForFences(device, 1, &worker_fence, VK_TRUE, UINT64_MAX);
        vkResetFences(device, 1, &worker_fence);
      }
    });
  }

  // Waits for every present to be shown, while the main thread goes on.
  std::atomic<uint64_t> presented{0}, waited{0};
  int remade = 0;
  std::thread waiter_thread;
  if (use_present_id || use_present_id2) {
    waiter_thread = std::thread([&] {
      for (uint64_t next = 1; !stop || next <= presented; ) {
        if (next > presented) {
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
          continue;
        }
        constexpr uint64_t kTimeout = 1000000000;
        const VkPresentWait2InfoKHR info{VK_STRUCTURE_TYPE_PRESENT_WAIT_2_INFO_KHR, nullptr, next, kTimeout};
        const VkResult result = use_present_id2 ? vkWaitForPresent2KHR(device, swapchain, &info)
                                                : vkWaitForPresentKHR(device, swapchain, next, kTimeout);
        if (result != VK_SUCCESS && result != VK_ERROR_OUT_OF_DATE_KHR) {
          fprintf(stderr, "FAILED the wait for present %llu = %d\n", static_cast<unsigned long long>(next), result);
          ++g_errors;
        }
        waited = next++;
      }
    });
  }

  const uint64_t start = Now();
  uint64_t segment_start = start;
  int first_frame = 0;
  size_t segment = 0;
  uint64_t blocked = 0;
  std::deque<uint32_t> waiting;
#ifndef ZFGL_ON_DEVICE
  bool probe_acquire = getenv("ZEROFG_FAKE_ACQUIRE") != nullptr;
#endif
  for (int frame = 0; frame < frames; ++frame) {
    if (resize && frame == frames / 2) {
      if (!x11) width -= 64, height -= 36;  // the X window keeps its size
      create_swapchain();
    }
    if (rates.size() > 1 && (frame == 0 || size_t(frame) * rates.size() / frames != segment)) {
      // Continue the same clock through the ramp. Starting a segment at
      // Now() would inject a near-zero interval after every previous frame.
      if (vary && frame) segment_start += ramp + 1000000000ull / uint64_t(rates[segment]);
      else segment_start = Now();
      segment = size_t(frame) * rates.size() / frames;
      first_frame = frame;
      printf("segment %d %llu\n", rates[segment], static_cast<unsigned long long>(segment_start));
    }
    const int fps = rates[segment];
    if (fps > 0) {
      // One long game frame every two seconds at 30 fps. Shift the timeline
      // so the next pair has its normal span instead of a catch-up burst.
      if (hitches && frame && frame % 60 == 0) segment_start += 30000000;
      uint64_t tick = segment_start + uint64_t(frame - first_frame) * 1000000000ull / uint64_t(fps);
#ifndef ZFGL_ON_DEVICE
      // Same mean as --fps. Reproduce periodic short/long arrivals without
      // communicating the next frame time to the Vulkan layer.
      if (ticks) {
        const auto vsync = (uint64_t(frame) * 60 + fps / 2) / uint64_t(fps);
        tick = segment_start + vsync * 1000000000ull / 60;
      }
      if (alternate && frame % 2) tick -= 12000000;  // 13 ms then 37 ms at 40 fps
#endif
      if (vary) {
        // Sweep between rates over the first quarter of each segment. Add
        // deterministic, non-accumulating jitter even during the plateaus.
        if (frame == first_frame) ramp = 0;
        else {
          const int steps = frames / int(rates.size()) / 4;
          const int step = frame - first_frame;
          const double rate = segment && step < steps
              ? rates[segment - 1] + double(fps - rates[segment - 1]) * step / steps : fps;
          ramp += uint64_t(1e9 / rate);
        }
        tick = segment_start + ramp + (uint64_t(frame) * 7 % 17) * 100000;
      }
      // A cold driver can stall on first use. Do not run a burst of stale
      // frames at the display cap just to catch up with the original timer.
      if (no_catch_up) {
        const uint64_t current = Now();
        if (current > tick + 1000000000ull / uint64_t(fps)) {
          segment_start += current - tick;
          tick = current;
        }
      }
      const uint64_t due = tick * TestClockScale();
      timespec ts{time_t(due / 1000000000ull), long(due % 1000000000ull)};
      clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
    }
    const uint64_t before = Now();
    const int slot = frame % kInFlight;
    CHECK(vkWaitForFences(device, 1, &fences[slot], VK_TRUE, UINT64_MAX));
    uint32_t image = 0;
#ifndef ZFGL_ON_DEVICE
    if (probe_acquire && presented >= 60) {
      if (FILE* held = fopen("acquire-held", "r")) {
        fclose(held);
        // The simulated compositor will not return from the synthetic
        // present until we acknowledge both attempts. Neither may acquire
        // an image or consume the semaphore needed for the normal acquire.
        constexpr uint64_t budget = 2000000;
        const uint64_t begin = Now();
        const VkResult poll = vkAcquireNextImageKHR(device, swapchain, 0, acquired[slot], VK_NULL_HANDLE, &image);
        const uint64_t start_wait = Now();
        const VkResult timed = poll == VK_NOT_READY
            ? vkAcquireNextImageKHR(device, swapchain, budget, acquired[slot], VK_NULL_HANDLE, &image)
            : VK_SUCCESS;
        const uint64_t elapsed = Now() - start_wait;
        if (FILE* ack = fopen("acquire-checked", "w")) fclose(ack);
        if (poll != VK_NOT_READY || timed != VK_TIMEOUT || elapsed < budget) {
          fprintf(stderr, "FAILED acquire: poll=%d timed=%d elapsed=%.3f ms\n", poll, timed, double(elapsed) * 1e-6);
          exit(3);
        }
        printf("acquire probe passed: poll=%.3f ms finite=%.3f ms\n", double(start_wait - begin) * 1e-6,
               double(elapsed) * 1e-6);
        probe_acquire = false;
      }
    }
#endif
    VkResult got = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired[slot], VK_NULL_HANDLE, &image);
    if (got == VK_ERROR_OUT_OF_DATE_KHR) {
      while (waiter_thread.joinable() && waited < presented) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      create_swapchain();
      ++remade;
      got = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired[slot], VK_NULL_HANDLE, &image);
    }
    CHECK(got);
    vkResetFences(device, 1, &fences[slot]);
    Draw(mapped[slot], width, height, uint32_t(frame), ten_bit, bgra, motion_test);

    const VkCommandBuffer cmd = cmds[slot];
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmd, &begin);
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = images[image];
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {uint32_t(width), uint32_t(height), 1};
    vkCmdCopyBufferToImage(cmd, buffers[slot], images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);
    vkEndCommandBuffer(cmd);

    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &acquired[slot];
    submit.pWaitDstStageMask = &stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &rendered[image];
    const uint64_t id = presented + 1;
    const VkPresentIdKHR present_id{VK_STRUCTURE_TYPE_PRESENT_ID_KHR, nullptr, 1, &id};
    const VkPresentId2KHR present_id2{VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR, nullptr, 1, &id};
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    if (use_present_id) present.pNext = &present_id;
    if (use_present_id2) present.pNext = &present_id2;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &rendered[image];
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &image;
    {
      std::lock_guard<std::mutex> lock(queue_mutex);
      CHECK(vkQueueSubmit(queue, 1, &submit, fences[slot]));
      waiting.push_back(image);
      if (waiting.size() > late) {
        image = waiting.front();
        waiting.pop_front();
        present.pWaitSemaphores = &rendered[image];
        const VkResult shown = vkQueuePresentKHR(queue, &present);
        if (shown != VK_ERROR_OUT_OF_DATE_KHR) {
          CHECK(shown);
          presented = id;
        } else {
          // The numbers go on from the last one waited for; the old swapchain goes once nobody waits on it.
          while (waiter_thread.joinable() && waited < presented) std::this_thread::sleep_for(std::chrono::milliseconds(1));
          create_swapchain();
          ++remade;
        }
      }
    }
    blocked += Now() - before;
    if (sync) sync(display, 0);
  }
  const double seconds = double(Now() - start) * 1e-9;
  if (rates.size() > 1) printf("segment 0 %llu\n", static_cast<unsigned long long>(Now()));
  stop = true;
  if (worker_thread.joinable()) worker_thread.join();
  if (waiter_thread.joinable()) waiter_thread.join();
  vkDeviceWaitIdle(device);
  vkDestroySwapchainKHR(device, swapchain, nullptr);
  for (VkSemaphore s : rendered) vkDestroySemaphore(device, s, nullptr);
  for (int i = 0; i < kInFlight; ++i) {
    vkDestroyFence(device, fences[i], nullptr);
    vkDestroySemaphore(device, acquired[i], nullptr);
    vkDestroyBuffer(device, buffers[i], nullptr);
    vkFreeMemory(device, memories[i], nullptr);
  }
  vkDestroyFence(device, worker_fence, nullptr);
  vkDestroyCommandPool(device, pool, nullptr);
  vkDestroyDevice(device, nullptr);
  vkDestroySurfaceKHR(instance, surface, nullptr);
  vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
  vkDestroyInstance(instance, nullptr);
  if (remade) printf("remade=%d\n", remade);
  printf("frames=%d fps=%.1f frame_ms=%.2f validation_errors=%d\n", frames, frames / seconds, double(blocked) * 1e-6 / frames,
         g_errors.load());
  return g_errors ? 1 : 0;
}
