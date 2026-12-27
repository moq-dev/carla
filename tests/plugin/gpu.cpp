// See gpu.h. The first half is the device, the second the Vulkan and Unreal
// entry points onto it.

#include "gpu.h"

#include "VulkanRHIBridge.h"

#include <algorithm>
#include <fcntl.h>
#include <unistd.h>

Gpu *GGpu = nullptr;
FDynamicRHI *GDynamicRHI = nullptr;
FVulkanDynamicRHI *GVulkanRHI = nullptr;
std::vector<std::string> GMockDeviceExtensions;

Gpu::Gpu()
{
  Graphics.Family = UNREAL_FAMILY;
  Encoder.Family = ENCODER_FAMILY;
  for (uint8_t Index = 0; Index < VK_UUID_SIZE; ++Index)
  {
    Id.deviceUUID[Index] = uint8_t(0x10 + Index);
    Id.driverUUID[Index] = uint8_t(0x20 + Index);
  }
  // Type 1 is device-local but no image may use it, type 0 is host memory.
  Memory.memoryTypeCount = 4;
  Memory.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  Memory.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  Memory.memoryTypes[3].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  ImageMemoryTypes = 0b1101;
  GGpu = this;
  GVulkanRHI = &Rhi;
  GDynamicRHI = &Rhi;
  Rhi.GetDevice()->GetImmediateContext().GetCommandBufferManager()->PrepareForNewActiveCommandBuffer();
}

Gpu::~Gpu()
{
  GDynamicRHI = nullptr;
  GVulkanRHI = nullptr;
  GGpu = nullptr;
}

std::shared_ptr<FVulkanTexture2D> Gpu::CreateTarget(int32 Width, int32 Height, VkImageLayout Layout)
{
  VkImage Image = Create<VkImage_T>("Unreal's render target");
  Image->Extent = {uint32_t(Width), uint32_t(Height), 1};
  Image->Layout = Layout;
  Image->Owner = UNREAL_FAMILY;
  Layouts[Image].MainLayout = Layout;
  auto Texture = std::make_shared<FVulkanTexture2D>(FIntVector{Width, Height, 1});
  Texture->Surface.Image = Image;
  return Texture;
}

void Gpu::Render(VkImage Target, uint64_t Picture)
{
  const VkImageLayout Tracked = Layouts.at(Target).MainLayout;
  if (Active.Handle == nullptr)
  {
    Invalid("Unreal is left without an active command buffer");
    return;
  }
  FVulkanCommandListContextImmediate &Context = Rhi.GetDevice()->GetImmediateContext();
  Expect(!Context.GetPendingGfxState()->bStale && !Context.GetPendingComputeState()->bStale,
         "Unreal draws with bindings of a command buffer already submitted");
  Active.Handle->Commands.push_back(
      {{Target}, [this, Target, Tracked, Picture](uint32_t)
       {
         Expect(Target->Layout == Tracked, "the render target is not in the layout Unreal tracks");
         Target->Picture = Picture;
       }});
}

void Gpu::FailCall(const std::string &Name, VkResult Result, int Skip)
{
  Faults[Name] = {Skip, Result};
}

VkResult Gpu::Fault(const std::string &Name)
{
  const auto Found = Faults.find(Name);
  if (Found != Faults.end() && Found->second.first-- == 0)
  {
    const VkResult Result = Found->second.second;
    Faults.erase(Found);
    Failed = Name;
    return Result;
  }
  if (Countdown > 0 && --Countdown == 0)
  {
    Failed = Name;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  }
  return VK_SUCCESS;
}

void Gpu::Submit(VkQueue Queue, GpuBatch Batch)
{
  for (const GpuCommand &Command : Batch.Commands)
  {
    Batch.Uses.insert(Batch.Uses.end(), Command.Uses.begin(), Command.Uses.end());
  }
  if (Batch.Wait != nullptr)
  {
    Batch.Uses.push_back(Batch.Wait);
  }
  if (Batch.Signal != nullptr)
  {
    Batch.Uses.push_back(Batch.Signal);
    Expect(Batch.SignalValue > Batch.Signal->Queued, "a timeline signal does not increase");
    Batch.Signal->Queued = Batch.SignalValue;
  }
  for (GpuObject *Object : Batch.Uses)
  {
    Use(Object, "a submission");
    ++Object->InFlight;
    ++Object->Submitted;
  }
  Queue->Batches.push_back(std::move(Batch));
}

void Gpu::Run(GpuBatch &Batch, uint32_t Family)
{
  for (const GpuCommand &Command : Batch.Commands)
  {
    Command.Run(Family);
  }
  if (Batch.Signal != nullptr)
  {
    Batch.Signal->Value = Batch.SignalValue;
  }
  for (GpuObject *Object : Batch.Uses)
  {
    --Object->InFlight;
  }
}

bool Gpu::Reach(VkSemaphore Semaphore, uint64_t Value)
{
  for (VkQueue Queue : {&Graphics, &Encoder})
  {
    while (Semaphore->Value < Value &&
           std::any_of(Queue->Batches.begin(), Queue->Batches.end(), [&](const GpuBatch &Batch)
                       { return Batch.Signal == Semaphore && Batch.SignalValue >= Value; }))
    {
      // This queue is itself waiting for the value, so its own later signals
      // cannot provide it: only the other queue can.
      if (Queue->Running)
      {
        break;
      }
      GpuBatch &Head = Queue->Batches.front();
      Queue->Running = true;
      const bool Ready = Head.Wait == nullptr || Reach(Head.Wait, Head.WaitValue);
      Queue->Running = false;
      if (!Ready)
      {
        break;
      }
      Run(Head, Queue->Family);
      Queue->Batches.pop_front();
    }
  }
  return Semaphore->Value >= Value;
}

bool Gpu::Drain(VkQueue Queue)
{
  while (!Queue->Batches.empty())
  {
    GpuBatch &Head = Queue->Batches.front();
    if (Head.Wait != nullptr && !Reach(Head.Wait, Head.WaitValue))
    {
      return false;
    }
    Run(Head, Queue->Family);
    Queue->Batches.pop_front();
  }
  return true;
}

void Gpu::Barrier(const VkImageMemoryBarrier &Barrier, uint32_t Family)
{
  VkImage Image = Barrier.image;
  const uint32_t From = Barrier.srcQueueFamilyIndex;
  const uint32_t To = Barrier.dstQueueFamilyIndex;
  if (From == To)
  {
    if (Barrier.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED)
    {
      // Vulkan allows discarding an image another queue holds, but then
      // nothing orders this queue after that one's use of it.
      Expect(Image->Owner == Family || Image->Owner == VK_QUEUE_FAMILY_IGNORED,
             "discarded an image another queue family holds");
      Image->Picture = 0;
    }
    else
    {
      Expect(Image->Owner == Family, "a barrier on an image this queue family does not own");
      Expect(Image->Layout == Barrier.oldLayout, "a barrier from a layout the image is not in");
    }
    Image->Owner = Family;
  }
  else
  {
    Expect(From == Family || To == Family, "an ownership transfer on neither of its queue families");
    Expect(Image->Owner == From, From == Family ? "released an image this queue family does not own"
                                                : "acquired an image nobody released");
    Expect(Image->Layout == Barrier.oldLayout, "an ownership transfer from a layout the image is not in");
    Image->Owner = To;
  }
  Image->Layout = Barrier.newLayout;
}

void Gpu::Destroy(GpuObject *Object)
{
  Use(Object, "a destroy");
  Expect(Object->InFlight == 0, "destroyed " + Object->Kind + " the GPU still uses");
  Object->Alive = false;
}

void Gpu::Use(const GpuObject *Object, const char *By)
{
  Expect(Object->Alive, std::string(By) + " uses " + Object->Kind + " after it was destroyed");
}

std::vector<std::string> Gpu::Leaked() const
{
  std::vector<std::string> Out;
  for (const auto &Object : Objects)
  {
    if (Object->Alive && Object->Kind.find("Unreal's") != 0)
    {
      Out.push_back(Object->Kind);
    }
  }
  return Out;
}

int Gpu::Export(GpuObject *Object)
{
  // Never reuse a number, so a descriptor names one object for good.
  static int Next = 100;
  const int Null = open("/dev/null", O_RDONLY | O_CLOEXEC);
  const int Fd = fcntl(Null, F_DUPFD_CLOEXEC, Next);
  close(Null);
  check(Fd >= 0);
  Next = Fd + 1;
  Fds[Fd] = Object;
  return Fd;
}

GpuObject *Gpu::Import(int Fd)
{
  const auto Found = Fds.find(Fd);
  if (Found == Fds.end() || close(Fd) != 0)
  {
    Invalid("imported a descriptor that is not an open export");
    return nullptr;
  }
  return Found->second;
}

int Gpu::OpenFds() const
{
  return int(std::count_if(Fds.begin(), Fds.end(), [](const std::pair<const int, GpuObject *> &Fd)
                           { return fcntl(Fd.first, F_GETFD) != -1; }));
}

namespace
{
  void ExpectType(VkStructureType Actual, VkStructureType Expected)
  {
    GGpu->Expect(Actual == Expected, "a structure's sType is " + std::to_string(Actual) + ", not " + std::to_string(Expected));
  }

  /// The structure of type `Type` in a pNext chain.
  template <typename T>
  const T *Chained(const void *Next, VkStructureType Type)
  {
    struct Header
    {
      VkStructureType sType;
      const void *pNext;
    };
    for (; Next != nullptr; Next = static_cast<const Header *>(Next)->pNext)
    {
      if (static_cast<const Header *>(Next)->sType == Type)
      {
        return static_cast<const T *>(Next);
      }
    }
    return nullptr;
  }

  void ExpectRecording(VkCommandBuffer Commands)
  {
    GGpu->Use(Commands, "recording");
    GGpu->Expect(Commands->State == VkCommandBuffer_T::Recording, "recorded into a command buffer that is not recording");
  }

  /// Take a command buffer's commands for a submission.
  void Take(VkCommandBuffer Commands, uint32_t Family, GpuBatch &Batch)
  {
    GGpu->Expect(Commands->State == VkCommandBuffer_T::Executable, "submitted a command buffer that is not executable");
    GGpu->Expect(Commands->Family == Family, "submitted a command buffer to another queue family");
    GGpu->Expect(Commands->InFlight == 0 || Commands->Reusable,
                 "resubmitted a pending command buffer without simultaneous use");
    Batch.Commands.insert(Batch.Commands.end(), Commands->Commands.begin(), Commands->Commands.end());
    Batch.Uses.push_back(Commands);
  }

  VkResult GetMemoryFd(VkDevice, const VkMemoryGetFdInfoKHR *Info, int *Out)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR);
    GGpu->Expect(Info->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT, "memory is not exported as an opaque fd");
    const VkResult Result = GGpu->Fault("vkGetMemoryFdKHR");
    if (Result == VK_SUCCESS)
    {
      *Out = GGpu->Export(Info->memory);
    }
    return Result;
  }

  VkResult GetSemaphoreFd(VkDevice, const VkSemaphoreGetFdInfoKHR *Info, int *Out)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR);
    GGpu->Expect(Info->handleType == VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT, "a semaphore is not exported as an opaque fd");
    const VkResult Result = GGpu->Fault("vkGetSemaphoreFdKHR");
    if (Result == VK_SUCCESS)
    {
      *Out = GGpu->Export(Info->semaphore);
    }
    return Result;
  }

  VkResult WaitSemaphores(VkDevice, const VkSemaphoreWaitInfoKHR *Info, uint64_t Timeout)
  {
    GGpu->Expect(Timeout != UINT64_MAX, "a wait without a bound");
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO_KHR);
    const VkResult Result = GGpu->Fault("vkWaitSemaphoresKHR");
    if (Result == VK_ERROR_DEVICE_LOST)
    {
      // A lost device runs nothing more, so nothing is in flight.
      for (VkQueue Queue : {&GGpu->Graphics, &GGpu->Encoder})
      {
        for (const GpuBatch &Batch : Queue->Batches)
        {
          for (GpuObject *Object : Batch.Uses)
          {
            --Object->InFlight;
          }
        }
        Queue->Batches.clear();
      }
    }
    if (Result != VK_SUCCESS)
    {
      return Result;
    }
    for (uint32_t Index = 0; Index < Info->semaphoreCount; ++Index)
    {
      GGpu->Use(Info->pSemaphores[Index], "a wait");
      if (!GGpu->Reach(Info->pSemaphores[Index], Info->pValues[Index]))
      {
        GGpu->Invalid("waited for a timeline value nothing signals");
        return VK_TIMEOUT;
      }
    }
    return VK_SUCCESS;
  }
}

namespace VulkanRHI
{
  PFN_vkVoidFunction vkGetDeviceProcAddr(VkDevice, const char *Name)
  {
    const std::string Proc(Name);
    if (GGpu->MissingProcs.count(Proc) != 0)
    {
      return nullptr;
    }
    if (Proc == "vkGetMemoryFdKHR")
    {
      return reinterpret_cast<PFN_vkVoidFunction>(&GetMemoryFd);
    }
    if (Proc == "vkGetSemaphoreFdKHR")
    {
      return reinterpret_cast<PFN_vkVoidFunction>(&GetSemaphoreFd);
    }
    if (Proc == "vkWaitSemaphoresKHR")
    {
      return reinterpret_cast<PFN_vkVoidFunction>(&WaitSemaphores);
    }
    return nullptr;
  }

  VkResult vkDeviceWaitIdle(VkDevice)
  {
    const VkResult Result = GGpu->Fault("vkDeviceWaitIdle");
    if (Result == VK_ERROR_DEVICE_LOST)
    {
      for (VkQueue Queue : {&GGpu->Graphics, &GGpu->Encoder})
      {
        for (const GpuBatch &Batch : Queue->Batches)
        {
          for (GpuObject *Object : Batch.Uses)
          {
            --Object->InFlight;
          }
        }
        Queue->Batches.clear();
      }
      return Result;
    }
    if (Result != VK_SUCCESS)
    {
      return Result;
    }
    return GGpu->Drain(&GGpu->Graphics) ? VK_SUCCESS : VK_TIMEOUT;
  }

  void vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *Out)
  {
    *Out = GGpu->Memory;
  }

  VkResult vkCreateCommandPool(VkDevice, const VkCommandPoolCreateInfo *Info, const VkAllocationCallbacks *, VkCommandPool *Out)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    const VkResult Result = GGpu->Fault("vkCreateCommandPool");
    if (Result == VK_SUCCESS)
    {
      *Out = GGpu->Create<VkCommandPool_T>("a command pool");
      (*Out)->Family = Info->queueFamilyIndex;
    }
    return Result;
  }

  void vkDestroyCommandPool(VkDevice, VkCommandPool Pool, const VkAllocationCallbacks *)
  {
    for (VkCommandBuffer Buffer : Pool->Buffers)
    {
      GGpu->Destroy(Buffer);
    }
    GGpu->Destroy(Pool);
  }

  VkResult vkAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo *Info, VkCommandBuffer *Out)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    GGpu->Use(Info->commandPool, "a command buffer allocation");
    const VkResult Result = GGpu->Fault("vkAllocateCommandBuffers");
    for (uint32_t Index = 0; Result == VK_SUCCESS && Index < Info->commandBufferCount; ++Index)
    {
      Out[Index] = GGpu->Create<VkCommandBuffer_T>("a command buffer");
      Out[Index]->Family = Info->commandPool->Family;
      Info->commandPool->Buffers.push_back(Out[Index]);
    }
    return Result;
  }

  VkResult vkBeginCommandBuffer(VkCommandBuffer Commands, const VkCommandBufferBeginInfo *Info)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    GGpu->Expect(Commands->State == VkCommandBuffer_T::Initial, "began a command buffer twice");
    const VkResult Result = GGpu->Fault("vkBeginCommandBuffer");
    if (Result == VK_SUCCESS)
    {
      Commands->State = VkCommandBuffer_T::Recording;
      Commands->Reusable = (Info->flags & VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT) != 0;
    }
    return Result;
  }

  VkResult vkEndCommandBuffer(VkCommandBuffer Commands)
  {
    ExpectRecording(Commands);
    const VkResult Result = GGpu->Fault("vkEndCommandBuffer");
    if (Result == VK_SUCCESS)
    {
      Commands->State = VkCommandBuffer_T::Executable;
    }
    return Result;
  }

  VkResult vkCreateImage(VkDevice, const VkImageCreateInfo *Info, const VkAllocationCallbacks *, VkImage *Out)
  {
    // What carla_bridge.h requires of a slot's image.
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    const auto *External = Chained<VkExternalMemoryImageCreateInfo>(
        Info->pNext, VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO);
    GGpu->Expect(External != nullptr && External->handleTypes == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
                 "a slot's image is not exportable as an opaque fd");
    GGpu->Expect(Info->flags == 0 && Info->imageType == VK_IMAGE_TYPE_2D && Info->format == VK_FORMAT_B8G8R8A8_UNORM &&
                     Info->extent.width > 0 && Info->extent.height > 0 && Info->extent.depth == 1 &&
                     Info->mipLevels == 1 && Info->arrayLayers == 1 && Info->samples == VK_SAMPLE_COUNT_1_BIT &&
                     Info->tiling == VK_IMAGE_TILING_OPTIMAL && Info->sharingMode == VK_SHARING_MODE_EXCLUSIVE &&
                     Info->initialLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
                     Info->usage == (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT),
                 "a slot's image is not what carla_bridge.h describes");
    const VkResult Result = GGpu->Fault("vkCreateImage");
    if (Result == VK_SUCCESS)
    {
      *Out = GGpu->Create<VkImage_T>("an image");
      (*Out)->Extent = Info->extent;
    }
    return Result;
  }

  void vkDestroyImage(VkDevice, VkImage Image, const VkAllocationCallbacks *)
  {
    GGpu->Destroy(Image);
  }

  void vkGetImageMemoryRequirements(VkDevice, VkImage Image, VkMemoryRequirements *Out)
  {
    *Out = {};
    // Larger than the pixels, so an import must repeat this size.
    Out->size = VkDeviceSize(Image->Extent.width) * Image->Extent.height * 4 + 4096;
    Out->alignment = 4096;
    Out->memoryTypeBits = GGpu->ImageMemoryTypes;
  }

  VkResult vkAllocateMemory(VkDevice, const VkMemoryAllocateInfo *Info, const VkAllocationCallbacks *, VkDeviceMemory *Out)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    const auto *Export = Chained<VkExportMemoryAllocateInfo>(Info->pNext, VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO);
    const auto *Dedicated = Chained<VkMemoryDedicatedAllocateInfo>(Info->pNext, VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO);
    GGpu->Expect(Export != nullptr && Export->handleTypes == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
                 "a slot's memory is not exportable as an opaque fd");
    GGpu->Expect(Dedicated != nullptr, "a slot's memory is not dedicated to its image");
    GGpu->Expect(Info->memoryTypeIndex < GGpu->Memory.memoryTypeCount &&
                     (GGpu->ImageMemoryTypes & (1u << Info->memoryTypeIndex)) != 0 &&
                     (GGpu->Memory.memoryTypes[Info->memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0,
                 "a slot's memory type is not a device-local one its image may use");
    const VkResult Result = GGpu->Fault("vkAllocateMemory");
    if (Result == VK_SUCCESS)
    {
      *Out = GGpu->Create<VkDeviceMemory_T>("device memory");
      (*Out)->Size = Info->allocationSize;
      (*Out)->Type = Info->memoryTypeIndex;
      (*Out)->Dedicated = Dedicated != nullptr ? Dedicated->image : nullptr;
    }
    return Result;
  }

  void vkFreeMemory(VkDevice, VkDeviceMemory Memory, const VkAllocationCallbacks *)
  {
    GGpu->Destroy(Memory);
    GGpu->Expect(Memory->Dedicated == nullptr || Memory->Dedicated->InFlight == 0, "freed memory the GPU still uses");
  }

  VkResult vkBindImageMemory(VkDevice, VkImage Image, VkDeviceMemory Memory, VkDeviceSize Offset)
  {
    GGpu->Expect(Memory->Dedicated == Image && Offset == 0, "bound an image to memory not dedicated to it");
    const VkResult Result = GGpu->Fault("vkBindImageMemory");
    if (Result == VK_SUCCESS)
    {
      Image->Memory = Memory;
    }
    return Result;
  }

  VkResult vkCreateSemaphore(VkDevice, const VkSemaphoreCreateInfo *Info, const VkAllocationCallbacks *, VkSemaphore *Out)
  {
    ExpectType(Info->sType, VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    const auto *Export = Chained<VkExportSemaphoreCreateInfo>(Info->pNext, VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO);
    const auto *Kind = Chained<VkSemaphoreTypeCreateInfoKHR>(Info->pNext, VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO_KHR);
    GGpu->Expect(Export != nullptr && Export->handleTypes == VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT,
                 "a slot's semaphore is not exportable as an opaque fd");
    GGpu->Expect(Kind != nullptr && Kind->semaphoreType == VK_SEMAPHORE_TYPE_TIMELINE_KHR && Kind->initialValue == 0,
                 "a slot's semaphore is not a timeline starting at 0");
    const VkResult Result = GGpu->Fault("vkCreateSemaphore");
    if (Result == VK_SUCCESS)
    {
      *Out = GGpu->Create<VkSemaphore_T>("a semaphore");
    }
    return Result;
  }

  void vkDestroySemaphore(VkDevice, VkSemaphore Semaphore, const VkAllocationCallbacks *)
  {
    GGpu->Destroy(Semaphore);
  }

  void vkCmdPipelineBarrier(
      VkCommandBuffer Commands, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags,
      uint32_t MemoryCount, const VkMemoryBarrier *, uint32_t BufferCount, const VkBufferMemoryBarrier *,
      uint32_t ImageCount, const VkImageMemoryBarrier *Images)
  {
    ExpectRecording(Commands);
    GGpu->Expect(MemoryCount == 0 && BufferCount == 0, "a barrier the model does not run");
    for (uint32_t Index = 0; Index < ImageCount; ++Index)
    {
      const VkImageMemoryBarrier Barrier = Images[Index];
      const VkImageSubresourceRange &Range = Barrier.subresourceRange;
      ExpectType(Barrier.sType, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
      GGpu->Expect(Range.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT && Range.baseMipLevel == 0 && Range.levelCount == 1 &&
                       Range.baseArrayLayer == 0 && Range.layerCount == 1,
                   "a barrier does not cover the whole color subresource");
      Commands->Commands.push_back({{Barrier.image}, [Barrier](uint32_t Family)
                                    { GGpu->Barrier(Barrier, Family); }});
    }
  }

  void vkCmdCopyImage(
      VkCommandBuffer Commands, VkImage Src, VkImageLayout SrcLayout, VkImage Dst, VkImageLayout DstLayout,
      uint32_t RegionCount, const VkImageCopy *Regions)
  {
    ExpectRecording(Commands);
    GGpu->Expect(RegionCount == 1, "a copy of other than one region");
    // A partial copy would leave part of the last picture, and one past
    // either image is out of bounds, so it must cover both exactly.
    const VkImageCopy Region = Regions[0];
    for (const VkImage Image : {Src, Dst})
    {
      GGpu->Expect(Region.extent.width == Image->Extent.width && Region.extent.height == Image->Extent.height &&
                       Region.extent.depth == 1,
                   "a copy does not cover the whole of both images");
    }
    for (const VkOffset3D &Offset : {Region.srcOffset, Region.dstOffset})
    {
      GGpu->Expect(Offset.x == 0 && Offset.y == 0 && Offset.z == 0, "a copy starts past an image's origin");
    }
    for (const VkImageSubresourceLayers &Layers : {Region.srcSubresource, Region.dstSubresource})
    {
      GGpu->Expect(Layers.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT && Layers.mipLevel == 0 && Layers.baseArrayLayer == 0 &&
                       Layers.layerCount == 1,
                   "a copy of other than the color subresource");
    }
    Commands->Commands.push_back(
        {{Src, Dst}, [=](uint32_t Family)
         {
           GGpu->Expect(Src->Owner == Family && Dst->Owner == Family, "copied an image this queue family does not own");
           GGpu->Expect(SrcLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && Src->Layout == SrcLayout &&
                            DstLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && Dst->Layout == DstLayout,
                        "copied an image outside its transfer layout");
           Dst->Picture = Src->Picture;
         }});
  }

  VkResult vkQueueSubmit(VkQueue Queue, uint32_t Count, const VkSubmitInfo *Submits, VkFence)
  {
    GGpu->Expect(GGpu->Active.GetOwner()->GetCS()->IsHeld(), "submitted without the lock Unreal submits under");
    const VkResult Result = GGpu->Fault("vkQueueSubmit");
    for (uint32_t Index = 0; Result == VK_SUCCESS && Index < Count; ++Index)
    {
      const VkSubmitInfo &Info = Submits[Index];
      ExpectType(Info.sType, VK_STRUCTURE_TYPE_SUBMIT_INFO);
      const auto *Timeline = Chained<VkTimelineSemaphoreSubmitInfoKHR>(
          Info.pNext, VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO_KHR);
      if (Info.waitSemaphoreCount > 1 || Info.signalSemaphoreCount > 1 || Timeline == nullptr ||
          Timeline->waitSemaphoreValueCount != Info.waitSemaphoreCount ||
          Timeline->signalSemaphoreValueCount != Info.signalSemaphoreCount)
      {
        GGpu->Invalid("a submission without one value per timeline");
        continue;
      }
      GpuBatch Batch;
      if (Info.waitSemaphoreCount == 1)
      {
        Batch.Wait = Info.pWaitSemaphores[0];
        Batch.WaitValue = Timeline->pWaitSemaphoreValues[0];
        GGpu->Expect(Info.pWaitDstStageMask != nullptr && Info.pWaitDstStageMask[0] == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                     "a wait does not hold back every command");
      }
      if (Info.signalSemaphoreCount == 1)
      {
        Batch.Signal = Info.pSignalSemaphores[0];
        Batch.SignalValue = Timeline->pSignalSemaphoreValues[0];
      }
      for (uint32_t Buffer = 0; Buffer < Info.commandBufferCount; ++Buffer)
      {
        Take(Info.pCommandBuffers[Buffer], Queue->Family, Batch);
      }
      GGpu->Submit(Queue, std::move(Batch));
    }
    return Result;
  }
}

FVulkanImageLayout *FVulkanLayoutManager::GetFullLayout(VkImage Image)
{
  const auto Found = GGpu->Layouts.find(Image);
  return Found == GGpu->Layouts.end() ? nullptr : &Found->second;
}

FVulkanCmdBuffer *FVulkanCommandBufferManager::GetActiveCmdBufferDirect()
{
  return GGpu->Active.Handle == nullptr ? nullptr : &GGpu->Active;
}

FVulkanCmdBuffer *FVulkanCommandBufferManager::GetActiveCmdBuffer()
{
  return GGpu->bNullActiveCmdBuffer ? nullptr : GetActiveCmdBufferDirect();
}

void FVulkanCommandBufferManager::SubmitActiveCmdBuffer()
{
  VkCommandBuffer Commands = GGpu->Active.Handle;
  check(Commands != nullptr && !GGpu->Active.bRenderPass);
  Commands->State = VkCommandBuffer_T::Executable;
  GpuBatch Batch;
  Take(Commands, Gpu::UNREAL_FAMILY, Batch);
  GGpu->Submit(&GGpu->Graphics, std::move(Batch));
  GGpu->Active.Handle = nullptr;
  FVulkanCommandListContextImmediate &Context = GVulkanRHI->GetDevice()->GetImmediateContext();
  Context.GetPendingGfxState()->bStale = true;
  Context.GetPendingComputeState()->bStale = true;
}

void FVulkanCommandBufferManager::PrepareForNewActiveCommandBuffer()
{
  check(GGpu->Active.Handle == nullptr);
  VkCommandBuffer Commands = GGpu->Create<VkCommandBuffer_T>("Unreal's command buffer");
  Commands->State = VkCommandBuffer_T::Recording;
  Commands->Family = Gpu::UNREAL_FAMILY;
  GGpu->Active.Handle = Commands;
}

uint32 FVulkanQueue::GetFamilyIndex() const
{
  return Gpu::UNREAL_FAMILY;
}

VkQueue FVulkanQueue::GetHandle() const
{
  return &GGpu->Graphics;
}

VkDevice FVulkanDevice::GetInstanceHandle() const
{
  return nullptr;
}

VkPhysicalDevice FVulkanDevice::GetPhysicalHandle() const
{
  return nullptr;
}

const VkPhysicalDeviceIDPropertiesKHR &FVulkanDevice::GetDeviceIdProperties() const
{
  return GGpu->Id;
}

void FVulkanDevice::WaitUntilIdle()
{
  GGpu->Expect(GGpu->Drain(&GGpu->Graphics), "waited for a queue that never finishes");
}

void VulkanRHIBridge::AddEnabledDeviceExtensionsAndLayers(
    const TArray<const ANSICHAR *> &Extensions, const TArray<const ANSICHAR *> &Layers)
{
  check(Layers.Num() == 0);
  GMockDeviceExtensions.insert(GMockDeviceExtensions.end(), Extensions.begin(), Extensions.end());
}
