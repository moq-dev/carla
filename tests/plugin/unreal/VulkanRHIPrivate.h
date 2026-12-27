// The slice of Unreal's private Vulkan RHI that plugin/MoqBridge uses.
// ../gpu.cpp implements it on the modeled GPU.

#pragma once

#include "MockVulkan.h"
#include "RHI.h"

template <typename T>
void ZeroVulkanStruct(T &Struct, VkStructureType Type)
{
  FMemory::Memzero(Struct);
  Struct.sType = Type;
}

namespace VulkanRHI
{
  PFN_vkVoidFunction vkGetDeviceProcAddr(VkDevice Device, const char *Name);
  VkResult vkDeviceWaitIdle(VkDevice Device);
  void vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice Device, VkPhysicalDeviceMemoryProperties *Out);

  VkResult vkCreateCommandPool(VkDevice Device, const VkCommandPoolCreateInfo *Info, const VkAllocationCallbacks *, VkCommandPool *Out);
  void vkDestroyCommandPool(VkDevice Device, VkCommandPool Pool, const VkAllocationCallbacks *);
  VkResult vkAllocateCommandBuffers(VkDevice Device, const VkCommandBufferAllocateInfo *Info, VkCommandBuffer *Out);
  VkResult vkBeginCommandBuffer(VkCommandBuffer Commands, const VkCommandBufferBeginInfo *Info);
  VkResult vkEndCommandBuffer(VkCommandBuffer Commands);

  VkResult vkCreateImage(VkDevice Device, const VkImageCreateInfo *Info, const VkAllocationCallbacks *, VkImage *Out);
  void vkDestroyImage(VkDevice Device, VkImage Image, const VkAllocationCallbacks *);
  void vkGetImageMemoryRequirements(VkDevice Device, VkImage Image, VkMemoryRequirements *Out);
  VkResult vkAllocateMemory(VkDevice Device, const VkMemoryAllocateInfo *Info, const VkAllocationCallbacks *, VkDeviceMemory *Out);
  void vkFreeMemory(VkDevice Device, VkDeviceMemory Memory, const VkAllocationCallbacks *);
  VkResult vkBindImageMemory(VkDevice Device, VkImage Image, VkDeviceMemory Memory, VkDeviceSize Offset);

  VkResult vkCreateSemaphore(VkDevice Device, const VkSemaphoreCreateInfo *Info, const VkAllocationCallbacks *, VkSemaphore *Out);
  void vkDestroySemaphore(VkDevice Device, VkSemaphore Semaphore, const VkAllocationCallbacks *);

  void vkCmdPipelineBarrier(
      VkCommandBuffer Commands, VkPipelineStageFlags Src, VkPipelineStageFlags Dst, VkDependencyFlags Flags,
      uint32_t MemoryCount, const VkMemoryBarrier *Memory,
      uint32_t BufferCount, const VkBufferMemoryBarrier *Buffers,
      uint32_t ImageCount, const VkImageMemoryBarrier *Images);
  void vkCmdCopyImage(
      VkCommandBuffer Commands, VkImage Src, VkImageLayout SrcLayout, VkImage Dst, VkImageLayout DstLayout,
      uint32_t RegionCount, const VkImageCopy *Regions);
  VkResult vkQueueSubmit(VkQueue Queue, uint32_t Count, const VkSubmitInfo *Submits, VkFence Fence);
}

struct FVulkanSurface
{
  VkImage Image = VK_NULL_HANDLE;
};

class FVulkanTextureBase
{
public:
  static FVulkanTextureBase *Cast(FRHITexture *Texture) { return static_cast<FVulkanTextureBase *>(Texture->GetTextureBaseRHI()); }

  FVulkanSurface Surface;
};

class FVulkanTexture2D : public FRHITexture, public FVulkanTextureBase
{
public:
  using FRHITexture::FRHITexture;
  void *GetTextureBaseRHI() override { return static_cast<FVulkanTextureBase *>(this); }
};

struct FVulkanImageLayout
{
  VkImageLayout MainLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  /// Whether some subresource is tracked in another layout.
  bool bMixed = false;

  bool AreAllSubresourcesSameLayout() const { return !bMixed; }
};

class FVulkanLayoutManager
{
public:
  /// Null when Unreal does not track the image.
  FVulkanImageLayout *GetFullLayout(VkImage Image);
};

class FVulkanCommandBufferPool
{
public:
  /// Held across every submission of the manager's.
  FCriticalSection *GetCS() { return &CS; }

private:
  FCriticalSection CS;
};

class FVulkanCmdBuffer
{
public:
  FVulkanCommandBufferPool *GetOwner() { return &Pool; }
  bool HasBegun() const { return bBegun; }
  VkCommandBuffer GetHandle() const { return Handle; }
  /// Also false when it has not begun, as in the engine.
  bool IsOutsideRenderPass() const { return bBegun && !bRenderPass; }

  VkCommandBuffer Handle = VK_NULL_HANDLE;
  bool bBegun = true;
  bool bRenderPass = false;

private:
  FVulkanCommandBufferPool Pool;
};

/// What Unreal believes is bound to its active command buffer.
class FMockPendingState
{
public:
  void Reset() { bStale = false; }
  /// Set once the command buffer it describes has been submitted.
  bool bStale = false;
};
using FVulkanPendingGfxState = FMockPendingState;
using FVulkanPendingComputeState = FMockPendingState;

class FVulkanCommandBufferManager
{
public:
  /// Null between a submission and PrepareForNewActiveCommandBuffer.
  FVulkanCmdBuffer *GetActiveCmdBufferDirect();
  /// Submits a pending upload first.
  FVulkanCmdBuffer *GetActiveCmdBuffer();
  void SubmitActiveCmdBuffer();
  void PrepareForNewActiveCommandBuffer();
};

class FVulkanCommandListContextImmediate
{
public:
  FVulkanCommandBufferManager *GetCommandBufferManager() { return &Manager; }
  FVulkanLayoutManager &GetLayoutManager() { return Layouts; }
  FVulkanPendingGfxState *GetPendingGfxState() { return &Gfx; }
  FVulkanPendingComputeState *GetPendingComputeState() { return &Compute; }

private:
  FVulkanCommandBufferManager Manager;
  FVulkanLayoutManager Layouts;
  FVulkanPendingGfxState Gfx;
  FVulkanPendingComputeState Compute;
};

class FVulkanQueue
{
public:
  uint32 GetFamilyIndex() const;
  VkQueue GetHandle() const;
};

class FVulkanDevice
{
public:
  VkDevice GetInstanceHandle() const;
  VkPhysicalDevice GetPhysicalHandle() const;
  const VkPhysicalDeviceIDPropertiesKHR &GetDeviceIdProperties() const;
  FVulkanQueue *GetGraphicsQueue() { return &Queue; }
  FVulkanCommandListContextImmediate &GetImmediateContext() { return Context; }
  void WaitUntilIdle();

private:
  FVulkanQueue Queue;
  FVulkanCommandListContextImmediate Context;
};

class FVulkanDynamicRHI : public FDynamicRHI
{
public:
  const TCHAR *GetName() override { return *Name; }
  FVulkanDevice *GetDevice() { return &Device; }

  FString Name = TEXT("Vulkan");

private:
  FVulkanDevice Device;
};
extern FVulkanDynamicRHI *GVulkanRHI;
