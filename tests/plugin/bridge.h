// The bridge library's half of carla_bridge.h, holding the producer to its
// contract and encoding each picture on a second queue of the modeled GPU.

#pragma once

#include "bridge_model.h"
#include "gpu.h"

#include <string>
#include <vector>

struct CarlaBridgeSource
{
  struct Slot
  {
    enum
    {
      Empty,
      Idle,
      Acquired,
      Submitted,
    } State = Empty;
    VkImage Image = nullptr;
    VkSemaphore Timeline = nullptr;
    uint32_t Previous = CARLA_BRIDGE_SLOT_FRESH;
    uint64_t Wait = 0;
    uint64_t Ready = 0;
    uint64_t Frame = 0;
    uint64_t TimestampUs = 0;
    /// The submissions that had used the slot when it was acquired.
    int Used = 0;
  };

  std::string Socket;
  std::string Stream;
  uint32_t Width = 0;
  uint32_t Height = 0;
  uint32_t Channels = 0;
  std::vector<Slot> Slots;
};

/// One picture as the encoder saw it.
struct Encoded
{
  uint64_t Frame;
  uint64_t TimestampUs;
  uint64_t Picture;

  bool operator==(const Encoded &Other) const
  {
    return Frame == Other.Frame && TimestampUs == Other.TimestampUs && Picture == Other.Picture;
  }
};

/// The one source a test opens, which outlives its close.
struct Bridge
{
  Bridge();
  ~Bridge();

  /// Finish with a submitted slot: the encoder reads it, or nobody does.
  void Encode(uint32_t Slot);
  void Skip(uint32_t Slot);

  /// What happens to a submitted picture.
  enum
  {
    /// Stays with the bridge until Encode or Skip.
    Holding,
    Encoding,
    Skipping,
  } Policy = Encoding;
  bool Wanted = true;
  uint32_t AbiVersion = CARLA_BRIDGE_ABI_VERSION;
  /// Corrupts what an acquire returns, as a broken library would.
  std::function<void(CarlaBridgeAcquired &)> Tamper;

  CarlaBridgeSource Source;
  std::vector<Encoded> Pictures;
  std::vector<std::string> Failures;
  int Opened = 0;
  int Closed = 0;
  int Acquired = 0;
  int Cancelled = 0;
  std::string Error;
};
extern Bridge *GBridge;
