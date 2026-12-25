// The slice of vulkan_core.h that plugin/MoqBridge uses, with the
// specification's names, layouts and values.

#pragma once

#include <cstdint>

#define VK_NULL_HANDLE nullptr
#define VK_QUEUE_FAMILY_IGNORED (~0U)
#define VK_QUEUE_FAMILY_EXTERNAL (~1U)
#define VK_UUID_SIZE 16U
#define VK_LUID_SIZE 8U
#define VK_MAX_MEMORY_TYPES 32U
#define VK_MAX_MEMORY_HEAPS 16U
#define VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME "VK_KHR_external_memory_fd"
#define VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME "VK_KHR_external_semaphore_fd"
#define VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME "VK_KHR_timeline_semaphore"

typedef struct VkBuffer_T *VkBuffer;
typedef struct VkCommandBuffer_T *VkCommandBuffer;
typedef struct VkCommandPool_T *VkCommandPool;
typedef struct VkDevice_T *VkDevice;
typedef struct VkDeviceMemory_T *VkDeviceMemory;
typedef struct VkFence_T *VkFence;
typedef struct VkImage_T *VkImage;
typedef struct VkPhysicalDevice_T *VkPhysicalDevice;
typedef struct VkQueue_T *VkQueue;
typedef struct VkSemaphore_T *VkSemaphore;
struct VkAllocationCallbacks;
struct VkBufferMemoryBarrier;
struct VkCommandBufferInheritanceInfo;
struct VkMemoryBarrier;

typedef uint32_t VkBool32;
typedef uint64_t VkDeviceSize;
typedef uint32_t VkFlags;
typedef VkFlags VkAccessFlags;
typedef VkFlags VkCommandBufferUsageFlags;
typedef VkFlags VkCommandPoolCreateFlags;
typedef VkFlags VkDependencyFlags;
typedef VkFlags VkExternalMemoryHandleTypeFlags;
typedef VkFlags VkExternalSemaphoreHandleTypeFlags;
typedef VkFlags VkImageAspectFlags;
typedef VkFlags VkImageCreateFlags;
typedef VkFlags VkImageUsageFlags;
typedef VkFlags VkMemoryHeapFlags;
typedef VkFlags VkMemoryPropertyFlags;
typedef VkFlags VkPipelineStageFlags;
typedef VkFlags VkSemaphoreCreateFlags;
typedef VkFlags VkSemaphoreWaitFlags;

enum VkResult
{
  VK_SUCCESS = 0,
  VK_TIMEOUT = 2,
  VK_ERROR_OUT_OF_DEVICE_MEMORY = -2,
  VK_ERROR_DEVICE_LOST = -4,
};

enum VkStructureType
{
  VK_STRUCTURE_TYPE_SUBMIT_INFO = 4,
  VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO = 5,
  VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO = 9,
  VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO = 14,
  VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO = 39,
  VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO = 40,
  VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO = 42,
  VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER = 45,
  VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO = 1000072001,
  VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO = 1000072002,
  VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR = 1000074002,
  VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO = 1000077000,
  VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR = 1000079001,
  VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO = 1000127001,
  VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO_KHR = 1000207002,
  VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO_KHR = 1000207003,
  VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO_KHR = 1000207004,
};

enum VkImageLayout
{
  VK_IMAGE_LAYOUT_UNDEFINED = 0,
  VK_IMAGE_LAYOUT_GENERAL = 1,
  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL = 2,
  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL = 5,
  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL = 6,
  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL = 7,
};

enum VkAccessFlagBits
{
  VK_ACCESS_TRANSFER_READ_BIT = 0x800,
  VK_ACCESS_TRANSFER_WRITE_BIT = 0x1000,
  VK_ACCESS_MEMORY_READ_BIT = 0x8000,
  VK_ACCESS_MEMORY_WRITE_BIT = 0x10000,
};

enum VkPipelineStageFlagBits
{
  VK_PIPELINE_STAGE_TRANSFER_BIT = 0x1000,
  VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT = 0x2000,
  VK_PIPELINE_STAGE_ALL_COMMANDS_BIT = 0x10000,
};

enum VkImageUsageFlagBits
{
  VK_IMAGE_USAGE_TRANSFER_DST_BIT = 0x2,
  VK_IMAGE_USAGE_SAMPLED_BIT = 0x4,
  VK_IMAGE_USAGE_STORAGE_BIT = 0x8,
};

enum VkCommandBufferLevel { VK_COMMAND_BUFFER_LEVEL_PRIMARY = 0 };
enum VkCommandBufferUsageFlagBits { VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT = 0x4 };
enum VkExternalMemoryHandleTypeFlagBits { VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT = 0x1 };
enum VkExternalSemaphoreHandleTypeFlagBits { VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT = 0x1 };
enum VkFormat { VK_FORMAT_UNDEFINED = 0, VK_FORMAT_B8G8R8A8_UNORM = 44 };
enum VkImageAspectFlagBits { VK_IMAGE_ASPECT_COLOR_BIT = 0x1 };
enum VkImageTiling { VK_IMAGE_TILING_OPTIMAL = 0 };
enum VkImageType { VK_IMAGE_TYPE_2D = 1 };
enum VkMemoryPropertyFlagBits { VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT = 0x1 };
enum VkSampleCountFlagBits { VK_SAMPLE_COUNT_1_BIT = 0x1 };
enum VkSemaphoreType { VK_SEMAPHORE_TYPE_TIMELINE_KHR = 1 };
enum VkSharingMode { VK_SHARING_MODE_EXCLUSIVE = 0 };

struct VkExtent3D
{
  uint32_t width, height, depth;
};

struct VkOffset3D
{
  int32_t x, y, z;
};

struct VkImageSubresourceRange
{
  VkImageAspectFlags aspectMask;
  uint32_t baseMipLevel, levelCount, baseArrayLayer, layerCount;
};

struct VkImageSubresourceLayers
{
  VkImageAspectFlags aspectMask;
  uint32_t mipLevel, baseArrayLayer, layerCount;
};

struct VkImageCopy
{
  VkImageSubresourceLayers srcSubresource;
  VkOffset3D srcOffset;
  VkImageSubresourceLayers dstSubresource;
  VkOffset3D dstOffset;
  VkExtent3D extent;
};

struct VkMemoryRequirements
{
  VkDeviceSize size, alignment;
  uint32_t memoryTypeBits;
};

struct VkMemoryType
{
  VkMemoryPropertyFlags propertyFlags;
  uint32_t heapIndex;
};

struct VkMemoryHeap
{
  VkDeviceSize size;
  VkMemoryHeapFlags flags;
};

struct VkPhysicalDeviceMemoryProperties
{
  uint32_t memoryTypeCount;
  VkMemoryType memoryTypes[VK_MAX_MEMORY_TYPES];
  uint32_t memoryHeapCount;
  VkMemoryHeap memoryHeaps[VK_MAX_MEMORY_HEAPS];
};

struct VkPhysicalDeviceIDPropertiesKHR
{
  VkStructureType sType;
  void *pNext;
  uint8_t deviceUUID[VK_UUID_SIZE];
  uint8_t driverUUID[VK_UUID_SIZE];
  uint8_t deviceLUID[VK_LUID_SIZE];
  uint32_t deviceNodeMask;
  VkBool32 deviceLUIDValid;
};

struct VkCommandPoolCreateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkCommandPoolCreateFlags flags;
  uint32_t queueFamilyIndex;
};

struct VkCommandBufferAllocateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkCommandPool commandPool;
  VkCommandBufferLevel level;
  uint32_t commandBufferCount;
};

struct VkCommandBufferBeginInfo
{
  VkStructureType sType;
  const void *pNext;
  VkCommandBufferUsageFlags flags;
  const VkCommandBufferInheritanceInfo *pInheritanceInfo;
};

struct VkImageMemoryBarrier
{
  VkStructureType sType;
  const void *pNext;
  VkAccessFlags srcAccessMask, dstAccessMask;
  VkImageLayout oldLayout, newLayout;
  uint32_t srcQueueFamilyIndex, dstQueueFamilyIndex;
  VkImage image;
  VkImageSubresourceRange subresourceRange;
};

struct VkExternalMemoryImageCreateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkExternalMemoryHandleTypeFlags handleTypes;
};

struct VkImageCreateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkImageCreateFlags flags;
  VkImageType imageType;
  VkFormat format;
  VkExtent3D extent;
  uint32_t mipLevels, arrayLayers;
  VkSampleCountFlagBits samples;
  VkImageTiling tiling;
  VkImageUsageFlags usage;
  VkSharingMode sharingMode;
  uint32_t queueFamilyIndexCount;
  const uint32_t *pQueueFamilyIndices;
  VkImageLayout initialLayout;
};

struct VkMemoryDedicatedAllocateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkImage image;
  VkBuffer buffer;
};

struct VkExportMemoryAllocateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkExternalMemoryHandleTypeFlags handleTypes;
};

struct VkMemoryAllocateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkDeviceSize allocationSize;
  uint32_t memoryTypeIndex;
};

struct VkMemoryGetFdInfoKHR
{
  VkStructureType sType;
  const void *pNext;
  VkDeviceMemory memory;
  VkExternalMemoryHandleTypeFlagBits handleType;
};

struct VkSemaphoreTypeCreateInfoKHR
{
  VkStructureType sType;
  const void *pNext;
  VkSemaphoreType semaphoreType;
  uint64_t initialValue;
};

struct VkExportSemaphoreCreateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkExternalSemaphoreHandleTypeFlags handleTypes;
};

struct VkSemaphoreCreateInfo
{
  VkStructureType sType;
  const void *pNext;
  VkSemaphoreCreateFlags flags;
};

struct VkSemaphoreGetFdInfoKHR
{
  VkStructureType sType;
  const void *pNext;
  VkSemaphore semaphore;
  VkExternalSemaphoreHandleTypeFlagBits handleType;
};

struct VkSemaphoreWaitInfoKHR
{
  VkStructureType sType;
  const void *pNext;
  VkSemaphoreWaitFlags flags;
  uint32_t semaphoreCount;
  const VkSemaphore *pSemaphores;
  const uint64_t *pValues;
};

struct VkTimelineSemaphoreSubmitInfoKHR
{
  VkStructureType sType;
  const void *pNext;
  uint32_t waitSemaphoreValueCount;
  const uint64_t *pWaitSemaphoreValues;
  uint32_t signalSemaphoreValueCount;
  const uint64_t *pSignalSemaphoreValues;
};

struct VkSubmitInfo
{
  VkStructureType sType;
  const void *pNext;
  uint32_t waitSemaphoreCount;
  const VkSemaphore *pWaitSemaphores;
  const VkPipelineStageFlags *pWaitDstStageMask;
  uint32_t commandBufferCount;
  const VkCommandBuffer *pCommandBuffers;
  uint32_t signalSemaphoreCount;
  const VkSemaphore *pSignalSemaphores;
};

typedef void (*PFN_vkVoidFunction)(void);
typedef VkResult (*PFN_vkGetMemoryFdKHR)(VkDevice, const VkMemoryGetFdInfoKHR *, int *);
typedef VkResult (*PFN_vkGetSemaphoreFdKHR)(VkDevice, const VkSemaphoreGetFdInfoKHR *, int *);
typedef VkResult (*PFN_vkWaitSemaphoresKHR)(VkDevice, const VkSemaphoreWaitInfoKHR *, uint64_t);
