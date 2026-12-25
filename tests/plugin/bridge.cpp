// See bridge.h.

#include "bridge.h"

#include <cstring>

Bridge *GBridge = nullptr;

Bridge::Bridge()
{
  GBridge = this;
}

Bridge::~Bridge()
{
  GBridge = nullptr;
}

void Bridge::Encode(uint32_t Index)
{
  CarlaBridgeSource::Slot &Slot = Source.Slots.at(Index);
  check(Slot.State == CarlaBridgeSource::Slot::Submitted);
  VkImageMemoryBarrier Take = {};
  Take.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
  Take.newLayout = VK_IMAGE_LAYOUT_GENERAL;
  Take.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
  Take.dstQueueFamilyIndex = Gpu::ENCODER_FAMILY;
  Take.image = Slot.Image;
  VkImageMemoryBarrier Return = Take;
  std::swap(Return.srcQueueFamilyIndex, Return.dstQueueFamilyIndex);

  GpuBatch Batch;
  Batch.Wait = Slot.Timeline;
  Batch.WaitValue = Slot.Ready;
  Batch.Signal = Slot.Timeline;
  Batch.SignalValue = Slot.Ready + 1;
  Batch.Commands.push_back({{Slot.Image}, [this, Take, Return, Slot](uint32_t Family)
                            {
                              GGpu->Barrier(Take, Family);
                              Pictures.push_back({Slot.Frame, Slot.TimestampUs, Slot.Image->Picture});
                              GGpu->Barrier(Return, Family);
                            }});
  GGpu->Submit(&GGpu->Encoder, std::move(Batch));
  Slot.State = CarlaBridgeSource::Slot::Idle;
  Slot.Previous = CARLA_BRIDGE_SLOT_ENCODED;
  Slot.Wait = Slot.Ready + 1;
}

void Bridge::Skip(uint32_t Index)
{
  CarlaBridgeSource::Slot &Slot = Source.Slots.at(Index);
  check(Slot.State == CarlaBridgeSource::Slot::Submitted);
  Slot.State = CarlaBridgeSource::Slot::Idle;
  Slot.Previous = CARLA_BRIDGE_SLOT_SKIPPED;
  Slot.Wait = Slot.Ready;
}

namespace
{
  /// Whether the call `Name` should fail, leaving a message as the library does.
  bool Refuse(const char *Name)
  {
    if (GGpu->Fault(Name) == VK_SUCCESS)
    {
      return false;
    }
    GBridge->Error = std::string("injected ") + Name;
    return true;
  }

  CarlaBridgeSource::Slot *Find(CarlaBridgeSource *Source, uint32_t Index, int State, const char *By)
  {
    GGpu->Expect(GBridge->Closed == 0, std::string(By) + " on a closed source");
    if (Index >= Source->Slots.size() || Source->Slots[Index].State != State)
    {
      GGpu->Invalid(std::string(By) + " of a slot in the wrong state");
      return nullptr;
    }
    return &Source->Slots[Index];
  }

  int Used(const CarlaBridgeSource::Slot &Slot)
  {
    return Slot.Image->Submitted + Slot.Timeline->Submitted;
  }
}

uint32_t model_abi_version(void)
{
  return GBridge->AbiVersion;
}

CarlaBridgeSource *model_open(const char *socket, const char *stream, const uint8_t *device_uuid,
                              const uint8_t *driver_uuid, uint32_t width, uint32_t height, uint32_t channels,
                              uint32_t slots)
{
  GGpu->Expect(std::memcmp(device_uuid, GGpu->Id.deviceUUID, VK_UUID_SIZE) == 0, "opened with the wrong device UUID");
  GGpu->Expect(std::memcmp(driver_uuid, GGpu->Id.driverUUID, VK_UUID_SIZE) == 0, "opened with the wrong driver UUID");
  if (Refuse("carla_bridge_source_open"))
  {
    return nullptr;
  }
  CarlaBridgeSource &Source = GBridge->Source;
  Source.Socket = socket;
  Source.Stream = stream;
  Source.Width = width;
  Source.Height = height;
  Source.Channels = channels;
  Source.Slots.resize(slots);
  ++GBridge->Opened;
  return &Source;
}

int model_import(CarlaBridgeSource *source, uint32_t slot, int memory_fd, int timeline_fd, uint64_t allocation_size,
                 uint32_t memory_type)
{
  // Both descriptors are consumed whatever the result.
  auto *Memory = dynamic_cast<VkDeviceMemory_T *>(GGpu->Import(memory_fd));
  auto *Timeline = dynamic_cast<VkSemaphore_T *>(GGpu->Import(timeline_fd));
  if (Refuse("carla_bridge_source_import"))
  {
    return -1;
  }
  CarlaBridgeSource::Slot *Slot = Find(source, slot, CarlaBridgeSource::Slot::Empty, "import");
  if (Slot == nullptr || Memory == nullptr || Timeline == nullptr)
  {
    GGpu->Invalid("imported something other than a slot's memory and timeline");
    GBridge->Error = "invalid import";
    return -1;
  }
  VkImage Image = Memory->Dedicated;
  GGpu->Expect(allocation_size == Memory->Size && memory_type == Memory->Type, "an import does not repeat its allocation");
  GGpu->Expect(Image->Memory == Memory, "imported memory its image is not bound to");
  GGpu->Expect(Image->Extent.width == source->Width && Image->Extent.height == source->Height,
               "a slot is not the size the source was opened with");
  Slot->State = CarlaBridgeSource::Slot::Idle;
  Slot->Image = Image;
  Slot->Timeline = Timeline;
  return 0;
}

bool model_wanted(const CarlaBridgeSource *)
{
  return GBridge->Wanted;
}

int model_acquire(CarlaBridgeSource *source, CarlaBridgeAcquired *acquired)
{
  GGpu->Expect(GMockThread == EMockThread::RHI, "acquired off the RHI thread");
  if (Refuse("carla_bridge_source_acquire"))
  {
    return -1;
  }
  for (uint32_t Index = 0; Index < source->Slots.size(); ++Index)
  {
    CarlaBridgeSource::Slot &Slot = source->Slots[Index];
    if (Slot.State == CarlaBridgeSource::Slot::Idle)
    {
      Slot.State = CarlaBridgeSource::Slot::Acquired;
      Slot.Ready = Slot.Wait + 1;
      Slot.Used = Used(Slot);
      *acquired = {Index, Slot.Previous, Slot.Wait, Slot.Ready};
      if (GBridge->Tamper)
      {
        GBridge->Tamper(*acquired);
      }
      ++GBridge->Acquired;
      return 1;
    }
  }
  return 0;
}

int model_submit(CarlaBridgeSource *source, uint32_t slot, uint64_t frame, uint64_t timestamp_us)
{
  CarlaBridgeSource::Slot *Slot = Find(source, slot, CarlaBridgeSource::Slot::Acquired, "submit");
  if (Refuse("carla_bridge_source_submit") || Slot == nullptr)
  {
    return -1;
  }
  GGpu->Expect(Slot->Timeline->Queued == Slot->Ready, "submitted a slot before its ready signal was queued");
  Slot->State = CarlaBridgeSource::Slot::Submitted;
  Slot->Frame = frame;
  Slot->TimestampUs = timestamp_us;
  if (GBridge->Policy == Bridge::Encoding)
  {
    GBridge->Encode(slot);
  }
  else if (GBridge->Policy == Bridge::Skipping)
  {
    GBridge->Skip(slot);
  }
  return 0;
}

int model_cancel(CarlaBridgeSource *source, uint32_t slot)
{
  CarlaBridgeSource::Slot *Slot = Find(source, slot, CarlaBridgeSource::Slot::Acquired, "cancel");
  if (Refuse("carla_bridge_source_cancel") || Slot == nullptr)
  {
    return -1;
  }
  GGpu->Expect(Used(*Slot) == Slot->Used, "cancelled a slot with work queued for it");
  Slot->State = CarlaBridgeSource::Slot::Idle;
  ++GBridge->Cancelled;
  return 0;
}

int model_fail(CarlaBridgeSource *, const char *message)
{
  GGpu->Expect(GBridge->Closed == 0, "fail on a closed source");
  GBridge->Failures.push_back(message);
  return Refuse("carla_bridge_source_fail") ? -1 : 0;
}

void model_close(CarlaBridgeSource *source)
{
  GGpu->Expect(++GBridge->Closed == 1, "closed a source twice");
  // Returns once the encoders are done, and says nothing about the
  // producer's own copies into slots no encoder took.
  for (CarlaBridgeSource::Slot &Slot : source->Slots)
  {
    if (Slot.Previous == CARLA_BRIDGE_SLOT_ENCODED)
    {
      GGpu->Expect(GGpu->Reach(Slot.Timeline, Slot.Wait), "an encoder never finishes");
    }
  }
}

const char *model_error(void)
{
  return GBridge->Error.c_str();
}
