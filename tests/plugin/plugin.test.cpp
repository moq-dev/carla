// Offline tests of plugin/MoqBridge: the real module sources against the mock
// Unreal headers in unreal/, the modeled GPU in gpu.h, and the modeled bridge
// in bridge.h. Run by plugin.test.sh at the repository root.
//
// Each test runs in its own process, because the plugin loads the library once
// per process, and fails if it leaves anything invalid, leaked or in flight.

#include "MoqBridgeCamera.h"

#include "Engine/TextureRenderTarget2D.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "VulkanRHIBridge.h"

#include "bridge.h"
#include "gpu.h"

#include <cstdio>
#include <dlfcn.h>
#include <memory>
#include <random>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
  /// Where plugin.test.sh put the bridge libraries.
  std::string Libraries;

  int Failed = 0;

#define EXPECT(Condition) \
  do \
  { \
    if (!(Condition)) \
    { \
      std::fprintf(stderr, "%s:%d: expected %s\n", __FILE__, __LINE__, #Condition); \
      ++Failed; \
    } \
  } while (false)

  void ExpectText(const FString &Actual, const std::string &Expected, int Line)
  {
    const std::string Text = MockToUtf8(*Actual);
    if (Text != Expected)
    {
      std::fprintf(stderr, "%s:%d: expected \"%s\", got \"%s\"\n", __FILE__, Line, Expected.c_str(), Text.c_str());
      ++Failed;
    }
  }
#define EXPECT_TEXT(Actual, Expected) ExpectText(Actual, Expected, __LINE__)

  void CommandLine(const std::string &Line)
  {
    GMockCommandLine = UTF8_TO_TCHAR(Line.c_str());
  }

  /// A simulator with one render target, and usually a camera on it.
  struct Rig
  {
    static constexpr int32 WIDTH = 1280;
    static constexpr int32 HEIGHT = 720;

    explicit Rig(VkImageLayout Layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    {
      GMockLog.clear();
      CommandLine("-moq-bridge-socket=/run/moq/bridge.sock -moq-bridge-library=" + Libraries + "/libcarla_bridge.so");
      Texture = Gpu.CreateTarget(WIDTH, HEIGHT, Layout);
      Resource.Texture = FTexture2DRHIRef(Texture);
      Target.SizeX = WIDTH;
      Target.SizeY = HEIGHT;
      Target.Resource = &Resource;
    }

    ~Rig()
    {
      Close();
      for (const std::string &Error : Gpu.Errors)
      {
        std::fprintf(stderr, "invalid: %s\n", Error.c_str());
        ++Failed;
      }
      EXPECT(Gpu.OpenFds() == 0);
      if (bLeaks)
      {
        return;
      }
      for (const std::string &Kind : Gpu.Leaked())
      {
        std::fprintf(stderr, "leaked %s\n", Kind.c_str());
        ++Failed;
      }
      EXPECT(Bridge.Closed == Bridge.Opened);
    }

    bool Open()
    {
      Error = FString();
      Camera = IMoqBridgeCamera::Open(TEXT("truck1/front"), Target, Error);
      EXPECT((Camera == nullptr) == !Error.IsEmpty());
      return Camera != nullptr;
    }

    /// As the camera actor does: close, then drop the last reference.
    void Close()
    {
      if (Camera != nullptr)
      {
        Camera->Close();
        Camera.reset();
      }
    }

    /// Draw picture `Frame` and capture it.
    void Frame(uint64 Frame)
    {
      Gpu.Render(Image(), Picture(Frame));
      Camera->Capture(Target, Frame, Frame * 1000);
      FlushRenderingCommands();
    }

    static uint64 Picture(uint64 Frame) { return Frame + 7000; }
    static Encoded Expected(uint64 Frame) { return {Frame, Frame * 1000, Picture(Frame)}; }
    VkImage Image() const { return Texture->Surface.Image; }
    FVulkanImageLayout &Tracked() { return Gpu.Layouts.at(Image()); }

    /// The camera stopped for `Why`, told the worker once, and stays stopped.
    void ExpectStopped(const std::string &Why, int Line)
    {
      ExpectText(Camera->GetError(), Why, Line);
      EXPECT(!Camera->IsWanted());
      EXPECT(Bridge.Failures == std::vector<std::string>{Why});
      const int Acquired = Bridge.Acquired;
      const int Submitted = Image()->Submitted;
      Gpu.Active.bRenderPass = false;
      Frame(99);
      EXPECT(Bridge.Acquired == Acquired);
      EXPECT(Image()->Submitted == Submitted);
      EXPECT(Bridge.Failures.size() == 1);
    }
#define EXPECT_STOPPED(Rig, Why) (Rig).ExpectStopped(Why, __LINE__)

    ::Gpu Gpu;
    ::Bridge Bridge;
    std::shared_ptr<FVulkanTexture2D> Texture;
    FTextureRenderTargetResource Resource;
    UTextureRenderTarget2D Target;
    TSharedPtr<IMoqBridgeCamera, ESPMode::ThreadSafe> Camera;
    FString Error;
    /// Whether the test leaves objects behind on purpose, and checks which.
    bool bLeaks = false;
  };

  /// Open must refuse with `Why` before it touches the device or the bridge.
  void ExpectRefused(Rig &Rig, const std::string &Why, int Line)
  {
    EXPECT(!Rig.Open());
    ExpectText(Rig.Error, Why, Line);
    EXPECT(Rig.Bridge.Opened == 0);
    EXPECT(Rig.Gpu.Leaked().empty());
  }
#define EXPECT_REFUSED(Rig, Why) ExpectRefused(Rig, Why, __LINE__)

  struct Test
  {
    std::string Name;
    std::function<void()> Run;
  };
  std::vector<Test> &Tests()
  {
    static std::vector<Test> All;
    return All;
  }
  struct Register
  {
    Register(const std::string &Name, std::function<void()> Run) { Tests().push_back({Name, std::move(Run)}); }
  };
#define TEST(Name) \
  void Name(); \
  const Register Register_##Name(#Name, Name); \
  void Name()

  // MoqBridgeModule.cpp

  TEST(ModuleLeavesAStockLaunchAlone)
  {
    for (const char *Line : {"", "-RenderOffScreen", "-moq-bridge-socket=", "-moq-bridge-library=/x.so"})
    {
      CommandLine(Line);
      MockCreateModule_MoqBridge()->StartupModule();
      EXPECT(GMockDeviceExtensions.empty());
    }
  }

  TEST(ModuleEnablesTheBridgesExtensions)
  {
    CommandLine("-RenderOffScreen -moq-bridge-socket=/run/moq/bridge.sock");
    MockCreateModule_MoqBridge()->StartupModule();
    EXPECT((GMockDeviceExtensions ==
            std::vector<std::string>{"VK_KHR_external_memory_fd", "VK_KHR_external_semaphore_fd", "VK_KHR_timeline_semaphore"}));
  }

  // LoadApi

  TEST(LoadsTheLibraryBesideTheExecutable)
  {
    Rig Rig;
    CommandLine("-moq-bridge-socket=/run/moq/bridge.sock");
    GMockBaseDir = UTF8_TO_TCHAR(Libraries.c_str());
    EXPECT(Rig.Open());
  }

  TEST(RefusesAMissingLibrary)
  {
    Rig Rig;
    CommandLine("-moq-bridge-socket=/run/moq/bridge.sock -moq-bridge-library=/nonexistent/bridge.so");
    EXPECT(!Rig.Open());
    const std::string First = MockToUtf8(*Rig.Error);
    EXPECT(First.find("load /nonexistent/bridge.so: ") == 0);
    // The loader's own reason follows.
    EXPECT(First.size() > std::string("load /nonexistent/bridge.so: ").size());
    // Every later camera of the process gets the same answer.
    EXPECT_REFUSED(Rig, First);
  }

  /// plugin.test.sh builds one library without each entry point.
  void RefusesALibraryWithout(const std::string &Symbol)
  {
    Rig Rig;
    const std::string Path = Libraries + "/without_" + Symbol + ".so";
    CommandLine("-moq-bridge-socket=/run/moq/bridge.sock -moq-bridge-library=" + Path);
    const std::string Why = Path + ": the bridge library has no " + Symbol;
    EXPECT_REFUSED(Rig, Why);
    void *StillLoaded = dlopen(Path.c_str(), RTLD_NOLOAD | RTLD_NOW);
    EXPECT(StillLoaded == nullptr);
    if (StillLoaded != nullptr)
    {
      dlclose(StillLoaded);
    }
    EXPECT_REFUSED(Rig, Why);
  }
#define WITHOUT(Symbol) \
  const Register Without_##Symbol("RefusesALibraryWithout_" #Symbol, [] { RefusesALibraryWithout(#Symbol); })
  WITHOUT(carla_bridge_abi_version);
  WITHOUT(carla_bridge_source_open);
  WITHOUT(carla_bridge_source_import);
  WITHOUT(carla_bridge_source_wanted);
  WITHOUT(carla_bridge_source_acquire);
  WITHOUT(carla_bridge_source_submit);
  WITHOUT(carla_bridge_source_cancel);
  WITHOUT(carla_bridge_source_fail);
  WITHOUT(carla_bridge_source_close);
  WITHOUT(carla_bridge_error);

  TEST(RefusesAnIncompatibleAbiVersion)
  {
    Rig Rig;
    const uint32_t Other = CARLA_BRIDGE_ABI_VERSION + 1u;
    Rig.Bridge.AbiVersion = Other;
    const std::string Path = Libraries + "/libcarla_bridge.so";
    const std::string Why = Path + ": bridge ABI version " + std::to_string(Other) + ", plugin expects " +
                            std::to_string(CARLA_BRIDGE_ABI_VERSION);
    EXPECT_REFUSED(Rig, Why);
    if (void *StillLoaded = dlopen(Path.c_str(), RTLD_NOLOAD | RTLD_NOW))
    {
      EXPECT(false);
      dlclose(StillLoaded);
    }
    // Later attempts reuse the cached error without reopening the library.
    Rig.Bridge.AbiVersion = CARLA_BRIDGE_ABI_VERSION;
    EXPECT_REFUSED(Rig, Why);
    if (void *StillLoaded = dlopen(Path.c_str(), RTLD_NOLOAD | RTLD_NOW))
    {
      EXPECT(false);
      dlclose(StillLoaded);
    }
  }

  // Open

  TEST(RefusesWithoutASocket)
  {
    Rig Rig;
    CommandLine("-RenderOffScreen");
    EXPECT_REFUSED(Rig, "the simulator was started without -moq-bridge-socket=");
  }

  TEST(RefusesAnotherRhi)
  {
    Rig Rig;
    GVulkanRHI->Name = TEXT("OpenGL");
    EXPECT_REFUSED(Rig, "the bridge needs the Vulkan RHI");
    GDynamicRHI = nullptr;
    EXPECT_REFUSED(Rig, "the bridge needs the Vulkan RHI");
  }

  TEST(RefusesAnotherPixelFormat)
  {
    Rig Rig;
    Rig.Target.Format = PF_FloatRGBA;
    EXPECT_REFUSED(Rig, "the render target is PF_FloatRGBA, not B8G8R8A8");
  }

  TEST(RefusesAnEmptyTarget)
  {
    Rig Rig;
    Rig.Target.SizeX = 0;
    EXPECT_REFUSED(Rig, "the render target is 0x720");
    Rig.Target.SizeX = Rig::WIDTH;
    Rig.Target.SizeY = -1;
    EXPECT_REFUSED(Rig, "the render target is 1280x-1");
  }

  TEST(RefusesADeviceWithoutAUuid)
  {
    Rig Rig;
    Rig.Gpu.Id = {};
    EXPECT_REFUSED(Rig, "the Vulkan device reports no UUID");
  }

  TEST(RefusesADeviceWithoutADriverUuid)
  {
    Rig Rig;
    Rig.Gpu.Id.driverUUID[0] = 0;
    for (uint32 Index = 1; Index < VK_UUID_SIZE; ++Index)
    {
      Rig.Gpu.Id.driverUUID[Index] = 0;
    }
    EXPECT_REFUSED(Rig, "the Vulkan device reports no UUID");
  }

  TEST(RefusesADeviceWithoutTheExtensions)
  {
    for (const char *Proc : {"vkGetMemoryFdKHR", "vkGetSemaphoreFdKHR", "vkWaitSemaphoresKHR"})
    {
      Rig Rig;
      Rig.Gpu.MissingProcs = {Proc};
      EXPECT_REFUSED(Rig, "the Vulkan device lacks external memory, external semaphores or timeline "
                          "semaphores; is the MoqBridge module loaded and the engine patched?");
    }
  }

  TEST(RefusesWithoutDeviceLocalMemory)
  {
    Rig Rig;
    Rig.Gpu.ImageMemoryTypes = 0b0001;
    EXPECT(!Rig.Open());
    EXPECT_TEXT(Rig.Error, "truck1/front slot 0: no device-local memory type for the image");
  }

  TEST(RegistersTheCamera)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    const CarlaBridgeSource &Source = Rig.Bridge.Source;
    EXPECT(Source.Socket == "/run/moq/bridge.sock");
    EXPECT(Source.Stream == "truck1/front");
    EXPECT(Source.Width == uint32(Rig::WIDTH));
    EXPECT(Source.Height == uint32(Rig::HEIGHT));
    EXPECT(Source.Channels == CARLA_BRIDGE_BGRA);
    EXPECT(!Source.Slots.empty());
    for (const CarlaBridgeSource::Slot &Slot : Source.Slots)
    {
      EXPECT(Slot.State == CarlaBridgeSource::Slot::Idle);
    }
    EXPECT(Rig.Camera->IsWanted());
    Rig.Bridge.Wanted = false;
    EXPECT(!Rig.Camera->IsWanted());
    EXPECT_TEXT(Rig.Camera->GetError(), "");
  }

  /// Fail each call Open makes in turn. ~Rig checks that whatever had been
  /// created by then, descriptors included, was released exactly once.
  TEST(ReleasesAPartialOpen)
  {
    std::set<std::string> Seen;
    int Index = 1;
    for (bool Opened = false; !Opened; ++Index)
    {
      Rig Rig;
      Rig.Gpu.FailNth(Index);
      Opened = Rig.Open();
      EXPECT(Opened == Rig.Gpu.Failed.empty());
      if (!Opened)
      {
        Seen.insert(Rig.Gpu.Failed);
        const std::string Error = MockToUtf8(*Rig.Error);
        const bool FromBridge = Rig.Gpu.Failed.find("carla_bridge") == 0;
        EXPECT(Error.find(FromBridge ? "injected " + Rig.Gpu.Failed : "VkResult -2") != std::string::npos);
      }
    }
    EXPECT((Seen == std::set<std::string>{
                        "carla_bridge_source_import",
                        "carla_bridge_source_open",
                        "vkAllocateCommandBuffers",
                        "vkAllocateMemory",
                        "vkBeginCommandBuffer",
                        "vkBindImageMemory",
                        "vkCreateCommandPool",
                        "vkCreateImage",
                        "vkCreateSemaphore",
                        "vkEndCommandBuffer",
                        "vkGetMemoryFdKHR",
                        "vkGetSemaphoreFdKHR",
                    }));
  }

  // The slot lifecycle. The GPU and bridge models check every layout,
  // ownership transfer and timeline value on the way.

  TEST(HandsOverAFreshSlot)
  {
    for (const VkImageLayout Layout : {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL})
    {
      Rig Rig(Layout);
      EXPECT(Rig.Open());
      Rig.Frame(1);
      EXPECT(Rig.Gpu.Drain(&Rig.Gpu.Encoder));
      EXPECT(Rig.Bridge.Pictures == std::vector<Encoded>{Rig::Expected(1)});
      // Unreal finds the target as it left it.
      EXPECT(Rig.Image()->Layout == Layout);
      EXPECT(Rig.Tracked().MainLayout == Layout);
      EXPECT_TEXT(Rig.Camera->GetError(), "");
    }
  }

  TEST(ReusesAnEncodedSlot)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    std::vector<Encoded> Expected;
    for (uint64 Frame = 1; Frame <= 5; ++Frame)
    {
      Rig.Frame(Frame);
      Expected.push_back(Rig::Expected(Frame));
    }
    // Nothing has run yet, so the reuses were queued behind the encoder.
    EXPECT(Rig.Bridge.Pictures.empty());
    EXPECT(Rig.Bridge.Source.Slots[0].Previous == CARLA_BRIDGE_SLOT_ENCODED);
    EXPECT(Rig.Gpu.Drain(&Rig.Gpu.Encoder));
    EXPECT(Rig.Bridge.Pictures == Expected);
  }

  TEST(ReusesASkippedSlot)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Bridge.Policy = Bridge::Skipping;
    Rig.Frame(1);
    Rig.Frame(2);
    EXPECT(Rig.Bridge.Source.Slots[0].Previous == CARLA_BRIDGE_SLOT_SKIPPED);
    Rig.Bridge.Policy = Bridge::Encoding;
    Rig.Frame(3);
    EXPECT(Rig.Gpu.Drain(&Rig.Gpu.Encoder));
    EXPECT(Rig.Bridge.Pictures == std::vector<Encoded>{Rig::Expected(3)});
  }

  TEST(DropsAPictureWhileEverySlotIsBusy)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Bridge.Policy = Bridge::Holding;
    const uint32 Slots = uint32(Rig.Bridge.Source.Slots.size());
    for (uint64 Frame = 0; Frame < Slots; ++Frame)
    {
      Rig.Frame(Frame);
    }
    Rig.Frame(50);
    EXPECT(Rig.Bridge.Acquired == int(Slots));
    EXPECT(Rig.Camera->IsWanted());
    // The next idle slot takes pictures again.
    Rig.Bridge.Encode(1);
    Rig.Frame(51);
    Rig.Bridge.Encode(1);
    EXPECT(Rig.Gpu.Drain(&Rig.Gpu.Encoder));
    EXPECT((Rig.Bridge.Pictures == std::vector<Encoded>{Rig::Expected(1), Rig::Expected(51)}));
  }

  /// The encoder sees exactly the pictures it takes, each with its own pixels,
  /// however the bridge interleaves with the camera and the GPU lags.
  TEST(SurvivesAnyInterleaving)
  {
    for (uint32 Seed = 0; Seed < 200; ++Seed)
    {
      std::mt19937 Random(Seed);
      Rig Rig;
      EXPECT(Rig.Open());
      Rig.Bridge.Policy = Bridge::Holding;
      std::vector<Encoded> Expected;
      for (uint64 Step = 1; Step <= 60; ++Step)
      {
        const uint32 Index = uint32(Random() % Rig.Bridge.Source.Slots.size());
        const CarlaBridgeSource::Slot &Slot = Rig.Bridge.Source.Slots[Index];
        const bool Held = Slot.State == CarlaBridgeSource::Slot::Submitted;
        switch (Random() % 5)
        {
        case 0:
          if (Held)
          {
            Expected.push_back(Rig::Expected(Slot.Frame));
            Rig.Bridge.Encode(Index);
          }
          break;
        case 1:
          if (Held)
          {
            Rig.Bridge.Skip(Index);
          }
          break;
        case 2:
          if (Slot.Previous != CARLA_BRIDGE_SLOT_FRESH)
          {
            EXPECT(Rig.Gpu.Reach(Slot.Timeline, Slot.Wait));
          }
          break;
        default:
          Rig.Frame(Step);
        }
      }
      EXPECT_TEXT(Rig.Camera->GetError(), "");
      EXPECT(Rig.Gpu.Drain(&Rig.Gpu.Encoder));
      EXPECT(Rig.Bridge.Pictures == Expected);
      Rig.Close();
      if (Failed != 0 || !Rig.Gpu.Errors.empty())
      {
        std::fprintf(stderr, "seed %u\n", Seed);
        return;
      }
    }
  }

  // Failures before anything is queued: the slot goes back to the bridge.

  void ExpectAbandoned(Rig &Rig, const std::string &Why, int Line)
  {
    const int Submitted = Rig.Image()->Submitted;
    Rig.Frame(10);
    EXPECT(Rig.Bridge.Cancelled == 1);
    EXPECT(Rig.Image()->Submitted == Submitted);
    Rig.ExpectStopped(Why, Line);
  }
#define EXPECT_ABANDONED(Rig, Why) ExpectAbandoned(Rig, Why, __LINE__)

  TEST(AbandonsInsideARenderPass)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Gpu.Active.bRenderPass = true;
    EXPECT_ABANDONED(Rig, "the capture ended inside a render pass");
  }

  TEST(AbandonsWithoutARecordingCommandBuffer)
  {
    {
      Rig Rig;
      EXPECT(Rig.Open());
      const VkCommandBuffer Active = Rig.Gpu.Active.Handle;
      Rig.Gpu.Active.Handle = nullptr;
      Rig.Camera->Capture(Rig.Target, 1, 1000);
      FlushRenderingCommands();
      Rig.Gpu.Active.Handle = Active;
      EXPECT(Rig.Bridge.Cancelled == 1);
      EXPECT_STOPPED(Rig, "Unreal has no active command buffer");
    }
    {
      Rig Rig;
      EXPECT(Rig.Open());
      Rig.Gpu.Active.bBegun = false;
      EXPECT_ABANDONED(Rig, "Unreal's active command buffer is not recording");
    }
    {
      Rig Rig;
      EXPECT(Rig.Open());
      Rig.Gpu.bNullActiveCmdBuffer = true;
      EXPECT_ABANDONED(Rig, "Unreal has no active command buffer");
    }
  }

  TEST(AbandonsAnUnknownPreviousUse)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Bridge.Tamper = [](CarlaBridgeAcquired &Acquired) { Acquired.previous = 3; };
    EXPECT_ABANDONED(Rig, "the bridge names an unknown previous use 3");
  }

  TEST(AbandonsWithoutASingleTrackedLayout)
  {
    const std::string Why = "the render target has no single tracked layout";
    {
      Rig Rig;
      EXPECT(Rig.Open());
      Rig.Tracked().bMixed = true;
      EXPECT_ABANDONED(Rig, Why);
    }
    {
      Rig Rig;
      EXPECT(Rig.Open());
      Rig.Tracked().MainLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      EXPECT_ABANDONED(Rig, Why);
    }
    {
      Rig Rig;
      EXPECT(Rig.Open());
      const FVulkanImageLayout Tracked = Rig.Tracked();
      Rig.Gpu.Layouts.erase(Rig.Image());
      Rig.Camera->Capture(Rig.Target, 1, 1000);
      FlushRenderingCommands();
      Rig.Gpu.Layouts[Rig.Image()] = Tracked;
      EXPECT(Rig.Bridge.Cancelled == 1);
      EXPECT_STOPPED(Rig, Why);
    }
  }

  TEST(AbandonsWhenTheReacquireIsNotQueued)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Frame(1);
    Rig.Gpu.FailCall("vkQueueSubmit", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    EXPECT_ABANDONED(Rig, "reacquire the slot: VkResult -2");
  }

  TEST(ReportsACancelThatFails)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Gpu.Active.bRenderPass = true;
    Rig.Gpu.FailCall("carla_bridge_source_cancel", VK_ERROR_DEVICE_LOST);
    Rig.Frame(1);
    EXPECT_STOPPED(Rig, "the capture ended inside a render pass; cancel: injected carla_bridge_source_cancel");
  }

  // Failures with part of the sequence queued: the slot must not go back.

  TEST(StopsWhenTheSignalIsNotQueued)
  {
    for (const bool Reuse : {false, true})
    {
      Rig Rig;
      EXPECT(Rig.Open());
      if (Reuse)
      {
        Rig.Frame(1);
      }
      // Past the reacquire when there is one.
      Rig.Gpu.FailCall("vkQueueSubmit", VK_ERROR_OUT_OF_DEVICE_MEMORY, Reuse ? 1 : 0);
      Rig.Frame(2);
      EXPECT(Rig.Bridge.Cancelled == 0);
      EXPECT_STOPPED(Rig, "signal the slot: VkResult -2");
      // No timeline value covers the copy, so only idling the device makes
      // it safe to free; ~Rig checks that.
      EXPECT(Rig.Image()->InFlight > 0);
    }
  }

  TEST(StopsWhenTheBridgeRefusesASubmit)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Gpu.FailCall("carla_bridge_source_submit", VK_ERROR_DEVICE_LOST);
    Rig.Frame(1);
    EXPECT(Rig.Bridge.Cancelled == 0);
    EXPECT_STOPPED(Rig, "submit: injected carla_bridge_source_submit");
    EXPECT(Rig.Image()->InFlight > 0);
  }

  // Other failures

  TEST(StopsWhenTheBridgeRefusesAnAcquire)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Gpu.FailCall("carla_bridge_source_acquire", VK_ERROR_DEVICE_LOST);
    Rig.Frame(1);
    EXPECT(Rig.Bridge.Cancelled == 0);
    EXPECT_STOPPED(Rig, "acquire: injected carla_bridge_source_acquire");
  }

  TEST(StopsOnAnUnknownSlot)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    // One past the end, the first the plugin has no slot for.
    Rig.Bridge.Tamper = [&](CarlaBridgeAcquired &Acquired) { Acquired.slot = uint32(Rig.Bridge.Source.Slots.size()); };
    Rig.Frame(1);
    EXPECT(Rig.Bridge.Cancelled == 0);
    EXPECT_STOPPED(Rig, "the bridge handed out slot 3 of 3");
  }

  TEST(StopsWhenTheTargetChangesSize)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    const auto Resized = Rig.Gpu.CreateTarget(Rig::WIDTH, Rig::HEIGHT / 2, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Rig.Resource.Texture = FTexture2DRHIRef(Resized);
    Rig.Frame(1);
    EXPECT(Rig.Bridge.Acquired == 0);
    EXPECT_STOPPED(Rig, "the render target is 1280x360, not the 1280x720 it opened with");
  }

  TEST(StopsWithoutATexture)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Resource.Texture = FTexture2DRHIRef();
    Rig.Frame(1);
    EXPECT(Rig.Bridge.Acquired == 0);
    EXPECT_STOPPED(Rig, "the render target has no Vulkan texture");
  }

  TEST(StopsWithoutARenderTargetResource)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Target.Resource = nullptr;
    Rig.Camera->Capture(Rig.Target, 1, 1000);
    Rig.Target.Resource = &Rig.Resource;
    EXPECT_STOPPED(Rig, "the render target has no resource");
  }

  TEST(KeepsTheFirstError)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Gpu.Active.bRenderPass = true;
    Rig.Frame(1);
    // The game thread can still fail a camera the RHI thread stopped.
    Rig.Target.Resource = nullptr;
    Rig.Camera->Capture(Rig.Target, 2, 2000);
    Rig.Target.Resource = &Rig.Resource;
    EXPECT_STOPPED(Rig, "the capture ended inside a render pass");
  }

  TEST(StopsEvenWhenTheBridgeCannotBeTold)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Gpu.FailCall("carla_bridge_source_fail", VK_ERROR_DEVICE_LOST);
    Rig.Gpu.Active.bRenderPass = true;
    Rig.Frame(1);
    EXPECT_STOPPED(Rig, "the capture ended inside a render pass");
    EXPECT(GMockLog.back() == "Error: reporting it: injected carla_bridge_source_fail");
  }

  // Teardown

  TEST(WaitsForACopyNoEncoderTook)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Bridge.Policy = Bridge::Skipping;
    Rig.Frame(1);
    Rig.Frame(2);
    EXPECT(Rig.Image()->InFlight > 0);
    Rig.Close();
    EXPECT(Rig.Image()->InFlight == 0);
    EXPECT(Rig.Bridge.Pictures.empty());
  }

  TEST(FreesEverythingOnALostDevice)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Bridge.Policy = Bridge::Skipping;
    Rig.Frame(1);
    Rig.Gpu.FailCall("vkWaitSemaphoresKHR", VK_ERROR_DEVICE_LOST);
    Rig.Close();
    EXPECT(GMockLog.back().find("VkResult -4") != std::string::npos);
  }

  TEST(HandlesAnUnsignaledCopyDuringClose)
  {
    for (const VkResult Idle : {VK_SUCCESS, VK_ERROR_DEVICE_LOST, VK_TIMEOUT})
    {
      Rig Rig;
      EXPECT(Rig.Open());
      Rig.Gpu.FailCall("vkQueueSubmit", VK_ERROR_OUT_OF_DEVICE_MEMORY);
      Rig.Frame(1);
      const std::size_t Opened = Rig.Gpu.Leaked().size();
      Rig.Gpu.FailCall("vkDeviceWaitIdle", Idle);
      Rig.bLeaks = Idle == VK_TIMEOUT;
      Rig.Close();
      EXPECT(Rig.Bridge.Closed == 1);
      if (Idle == VK_TIMEOUT)
      {
        EXPECT(Rig.Gpu.Leaked().size() == Opened);
        EXPECT(GMockLog.back() == "Error: waiting for the device to idle: VkResult 2");
      }
      else
      {
        EXPECT(Rig.Gpu.Leaked().empty());
      }
    }
  }

  /// A copy the GPU never finishes with keeps its slot, and the command pool
  /// its reacquire came from, while the other slots are freed.
  TEST(LeaksASlotThatNeverFinishes)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Bridge.Policy = Bridge::Holding;
    Rig.Frame(1);
    Rig.Frame(2);
    const std::size_t Opened = Rig.Gpu.Leaked().size();
    Rig.Bridge.Skip(0);
    Rig.Bridge.Skip(1);
    Rig.Gpu.FailCall("vkWaitSemaphoresKHR", VK_TIMEOUT);
    Rig.bLeaks = true;
    Rig.Close();
    EXPECT(Rig.Bridge.Closed == 1);
    EXPECT(Rig.Bridge.Source.Slots[0].Image->Alive);
    EXPECT(Rig.Bridge.Source.Slots[0].Timeline->Alive);
    EXPECT(!Rig.Bridge.Source.Slots[1].Image->Alive);
    EXPECT(!Rig.Bridge.Source.Slots[2].Image->Alive);
    // Two slots' image, memory and timeline are gone, and nothing else.
    EXPECT(Rig.Gpu.Leaked().size() == Opened - 6);
    EXPECT(GMockLog.back() == "Error: waiting for slot 0's last copy: VkResult 2");
  }

  TEST(FailsBeforeAndAfterClose)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Camera->Fail(TEXT("manual failure"));
    EXPECT_STOPPED(Rig, "manual failure");
    Rig.Camera->Close();
    Rig.Camera->Fail(TEXT("failure after close"));
    EXPECT(Rig.Bridge.Failures == std::vector<std::string>{"manual failure"});
  }

  TEST(DoesNothingOnceClosed)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    // Still queued when Close is called, which has to run it first.
    Rig.Gpu.Render(Rig.Image(), Rig::Picture(1));
    Rig.Camera->Capture(Rig.Target, 1, 1000);
    Rig.Camera->Close();
    EXPECT(Rig.Bridge.Acquired == 1);
    EXPECT(Rig.Bridge.Closed == 1);
    EXPECT(!Rig.Camera->IsWanted());
    Rig.Frame(2);
    EXPECT(Rig.Bridge.Acquired == 1);
    Rig.Camera->Close();
    EXPECT(Rig.Bridge.Closed == 1);
    EXPECT_TEXT(Rig.Camera->GetError(), "");
  }

  TEST(FreesNothingWhenDroppedWithoutClose)
  {
    Rig Rig;
    EXPECT(Rig.Open());
    Rig.Frame(1);
    const std::vector<std::string> Opened = Rig.Gpu.Leaked();
    Rig.bLeaks = true;
    Rig.Camera.reset();
    EXPECT(Rig.Gpu.Leaked() == Opened);
    EXPECT(Rig.Bridge.Closed == 0);
    EXPECT(Rig.Bridge.Failures == std::vector<std::string>{"the camera was dropped without Close"});
  }

  /// Run one test in a process of its own.
  bool Passes(const Test &Test)
  {
    std::fflush(nullptr);
    const pid_t Child = fork();
    if (Child == 0)
    {
      Test.Run();
      std::exit(Failed == 0 ? 0 : 1);
    }
    int Status = 0;
    const bool Ok = Child > 0 && waitpid(Child, &Status, 0) == Child && WIFEXITED(Status) && WEXITSTATUS(Status) == 0;
    std::printf("%s %s\n", Ok ? "ok  " : "FAIL", Test.Name.c_str());
    return Ok;
  }
}

/// Usage: <libraries> [name substring]
int main(int Argc, char **Argv)
{
  if (Argc < 2 || Argc > 3)
  {
    std::fprintf(stderr, "usage: %s <libraries> [name substring]\n", Argv[0]);
    return 2;
  }
  Libraries = Argv[1];
  const std::string Filter = Argc == 3 ? Argv[2] : "";
  int Ran = 0;
  int Failures = 0;
  for (const Test &Test : Tests())
  {
    if (Test.Name.find(Filter) != std::string::npos)
    {
      ++Ran;
      Failures += Passes(Test) ? 0 : 1;
    }
  }
  std::printf("%d of %d plugin tests passed\n", Ran - Failures, Ran);
  return Ran > 0 && Failures == 0 ? 0 : 1;
}
