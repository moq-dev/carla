// A small Vulkan device, just enough to run what plugin/MoqBridge submits and
// to refuse what a validation layer or a real GPU would trip over. It is lazy:
// a submission runs only once something waits for its result, so freeing an
// object too early always finds it in flight.

#pragma once

#include "CoreMinimal.h"
#include "VulkanRHIPrivate.h"

#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

/// What every handle points to. The model keeps destroyed objects, so a use
/// after destruction is reported rather than undefined.
struct GpuObject
{
  virtual ~GpuObject() = default;
  std::string Kind;
  bool Alive = true;
  /// Queued submissions using it, and how many ever did.
  int InFlight = 0;
  int Submitted = 0;
};

struct VkDeviceMemory_T : GpuObject
{
  VkDeviceSize Size = 0;
  uint32_t Type = 0;
  /// The image it is dedicated to.
  VkImage Dedicated = nullptr;
};

struct VkImage_T : GpuObject
{
  VkExtent3D Extent = {};
  VkDeviceMemory Memory = nullptr;
  VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
  /// The owning queue family: IGNORED before the first use, EXTERNAL while
  /// changing hands.
  uint32_t Owner = VK_QUEUE_FAMILY_IGNORED;
  /// Stands in for the pixels.
  uint64_t Picture = 0;
};

struct VkSemaphore_T : GpuObject
{
  /// The timeline's value now, and once everything queued has run.
  uint64_t Value = 0;
  uint64_t Queued = 0;
};

struct GpuCommand
{
  std::vector<GpuObject *> Uses;
  std::function<void(uint32_t Family)> Run;
};

struct VkCommandPool_T : GpuObject
{
  uint32_t Family = 0;
  std::vector<VkCommandBuffer> Buffers;
};

struct VkCommandBuffer_T : GpuObject
{
  enum
  {
    Initial,
    Recording,
    Executable,
  } State = Initial;
  uint32_t Family = 0;
  bool Reusable = false;
  std::vector<GpuCommand> Commands;
};

struct GpuBatch
{
  VkSemaphore Wait = nullptr;
  uint64_t WaitValue = 0;
  VkSemaphore Signal = nullptr;
  uint64_t SignalValue = 0;
  std::vector<GpuCommand> Commands;
  std::vector<GpuObject *> Uses;
};

struct VkQueue_T
{
  uint32_t Family = 0;
  std::deque<GpuBatch> Batches;
  bool Running = false;
};

class Gpu
{
public:
  static constexpr uint32_t UNREAL_FAMILY = 3;
  static constexpr uint32_t ENCODER_FAMILY = 5;

  Gpu();
  ~Gpu();

  // The world Unreal runs in.

  /// A render target Unreal tracks in `Layout`.
  std::shared_ptr<FVulkanTexture2D> CreateTarget(int32 Width, int32 Height, VkImageLayout Layout);
  /// Record drawing `Picture` into Unreal's active command buffer.
  void Render(VkImage Target, uint64_t Picture);

  // Faults.

  /// Fail the `Skip`+1st next call of `Name` with `Result`.
  void FailCall(const std::string &Name, VkResult Result, int Skip = 0);
  /// Fail the `Index`th fallible call from now, whichever it is.
  void FailNth(int Index) { Countdown = Index; }
  /// The call that failed because of FailNth or FailCall, once one has.
  std::string Failed;
  /// Whether to fail the call `Name`; the bridge model asks too.
  VkResult Fault(const std::string &Name);

  // Running.

  /// Run whatever `Semaphore` reaching `Value` depends on, and nothing else.
  bool Reach(VkSemaphore Semaphore, uint64_t Value);
  /// Run everything `Queue` holds.
  bool Drain(VkQueue Queue);
  void Submit(VkQueue Queue, GpuBatch Batch);
  /// An image barrier as the queue `Family` would execute it.
  void Barrier(const VkImageMemoryBarrier &Barrier, uint32_t Family);

  // Objects.

  template <typename T>
  T *Create(const char *Kind)
  {
    Objects.emplace_back(new T);
    T *Out = static_cast<T *>(Objects.back().get());
    Out->Kind = Kind;
    return Out;
  }
  void Destroy(GpuObject *Object);
  /// Report `Object` unless it exists.
  void Use(const GpuObject *Object, const char *By);
  /// Objects the plugin created and has not destroyed.
  std::vector<std::string> Leaked() const;

  /// Export `Object` as a descriptor, and find it again by that descriptor.
  int Export(GpuObject *Object);
  GpuObject *Import(int Fd);
  /// Exported descriptors still open.
  int OpenFds() const;

  /// Record a use of the API that is not valid.
  void Invalid(const std::string &Why) { Errors.push_back(Why); }
  void Expect(bool Valid, const std::string &Why)
  {
    if (!Valid)
    {
      Invalid(Why);
    }
  }
  std::vector<std::string> Errors;

  VkQueue_T Graphics;
  VkQueue_T Encoder;
  VkPhysicalDeviceIDPropertiesKHR Id = {};
  VkPhysicalDeviceMemoryProperties Memory = {};
  /// The memory types an image may use.
  uint32_t ImageMemoryTypes = 0;
  /// Device entry points the device was created without.
  std::set<std::string> MissingProcs;
  /// What Unreal tracks for its images; one it does not track is absent.
  std::map<VkImage, FVulkanImageLayout> Layouts;
  FVulkanCmdBuffer Active;
  /// Make the manager's second active-buffer lookup return null.
  bool bNullActiveCmdBuffer = false;

private:
  void Run(GpuBatch &Batch, uint32_t Family);

  std::vector<std::unique_ptr<GpuObject>> Objects;
  std::map<int, GpuObject *> Fds;
  std::map<std::string, std::pair<int, VkResult>> Faults;
  int Countdown = 0;
  FVulkanDynamicRHI Rhi;
};

/// The one device; a test creates it before anything else.
extern Gpu *GGpu;
