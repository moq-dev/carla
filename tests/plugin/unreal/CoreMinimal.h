// The slice of Unreal 4.26's core that plugin/MoqBridge uses, just strict
// enough to refuse what the engine's own headers would. C++14, like the engine.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using uint8 = std::uint8_t;
using int32 = std::int32_t;
using uint32 = std::uint32_t;
using uint64 = std::uint64_t;
using ANSICHAR = char;
/// Distinct from char, as on Linux, so a missing conversion does not compile.
using TCHAR = char16_t;

#define TEXT(Literal) u##Literal
#define UE_ARRAY_COUNT(Array) (sizeof(Array) / sizeof((Array)[0]))

std::string MockToUtf8(const TCHAR *Text);
std::u16string MockToTchar(const char *Text);
// As in the engine, the converted text lives to the end of the full expression.
#define TCHAR_TO_UTF8(Text) (MockToUtf8(Text).c_str())
#define UTF8_TO_TCHAR(Text) (MockToTchar(Text).c_str())

[[noreturn]] void MockCheckFailed(const char *Expression, const char *File, int Line);
#define check(Expression) \
  do \
  { \
    if (!(Expression)) \
    { \
      MockCheckFailed(#Expression, __FILE__, __LINE__); \
    } \
  } while (false)

/// The threads the plugin's work moves through. The tests run them in turn on
/// one real thread; see FlushRenderingCommands.
enum class EMockThread
{
  Game,
  Render,
  RHI,
};
extern EMockThread GMockThread;
inline bool IsInGameThread()
{
  return GMockThread == EMockThread::Game;
}

/// One argument of FString::Printf.
struct FMockArg
{
  enum class EKind
  {
    Text,
    Signed,
    Unsigned,
  } Kind;
  const TCHAR *Text = nullptr;
  long long Signed = 0;
  unsigned long long Unsigned = 0;

  FMockArg(const TCHAR *Value) : Kind(EKind::Text), Text(Value) {}
  FMockArg(int32 Value) : Kind(EKind::Signed), Signed(Value) {}
  FMockArg(uint32 Value) : Kind(EKind::Unsigned), Unsigned(Value) {}
};

class FString
{
public:
  FString() = default;
  FString(const TCHAR *Text) : Value(Text) {}

  const TCHAR *operator*() const { return Value.c_str(); }
  bool IsEmpty() const { return Value.empty(); }

  /// Only a literal format, and only plain arguments, like the engine's.
  template <std::size_t N, typename... T>
  static FString Printf(const TCHAR (&Format)[N], T... Args)
  {
    return Format_(Format, {FMockArg(Args)...});
  }

private:
  static FString Format_(const TCHAR *Format, std::vector<FMockArg> Args);

  std::u16string Value;
};

struct FCString
{
  static int32 Strcmp(const TCHAR *A, const TCHAR *B) { return std::u16string(A).compare(B); }
};

struct FMemory
{
  template <typename T>
  static void Memzero(T &Out)
  {
    static_assert(std::is_trivially_copyable<T>::value, "zeroing a non-trivial type");
    std::memset(&Out, 0, sizeof(T));
  }
  static int32 Memcmp(const void *A, const void *B, std::size_t Size) { return std::memcmp(A, B, Size); }
};

template <typename T>
class TArray
{
public:
  TArray() = default;
  TArray(std::initializer_list<T> Init) : Items(Init) {}

  void SetNum(int32 Num) { Items.resize(std::size_t(Num)); }
  void Empty() { Items.clear(); }
  int32 Num() const { return int32(Items.size()); }
  T &operator[](int32 Index)
  {
    check(Index >= 0 && Index < Num());
    return Items[std::size_t(Index)];
  }
  T *begin() { return Items.data(); }
  T *end() { return Items.data() + Items.size(); }
  const T *begin() const { return Items.data(); }
  const T *end() const { return Items.data() + Items.size(); }

private:
  std::vector<T> Items;
};

struct FIntVector
{
  int32 X, Y, Z;
};

/// Recursive, like the engine's on Linux.
class FCriticalSection
{
public:
  void Lock()
  {
    Mutex.lock();
    ++Depth;
  }
  void Unlock()
  {
    --Depth;
    Mutex.unlock();
  }
  /// Whether this thread, the only one in the tests, holds it.
  bool IsHeld() const { return Depth > 0; }

private:
  std::recursive_mutex Mutex;
  int Depth = 0;
};
class FScopeLock
{
public:
  explicit FScopeLock(FCriticalSection *InSection) : Section(InSection) { Section->Lock(); }
  ~FScopeLock() { Section->Unlock(); }
  FScopeLock(const FScopeLock &) = delete;
  FScopeLock &operator=(const FScopeLock &) = delete;

private:
  FCriticalSection *Section;
};

enum class ESPMode
{
  Fast,
  ThreadSafe,
};
template <typename T, ESPMode Mode>
using TSharedPtr = std::shared_ptr<T>;
template <typename T, ESPMode Mode>
using TSharedRef = std::shared_ptr<T>;
template <typename T, ESPMode Mode>
class TSharedFromThis : public std::enable_shared_from_this<T>
{
public:
  TSharedRef<T, Mode> AsShared() { return this->shared_from_this(); }
};
template <typename T, ESPMode Mode, typename... A>
TSharedRef<T, Mode> MakeShared(A &&...Args)
{
  return std::make_shared<T>(std::forward<A>(Args)...);
}

/// Every UE_LOG line, as "<Verbosity>: <message>".
extern std::vector<std::string> GMockLog;
struct FMockLogCategory
{
  void Write(const char *Verbosity, const FString &Message) const
  {
    GMockLog.push_back(std::string(Verbosity) + ": " + MockToUtf8(*Message));
  }
};
#define DEFINE_LOG_CATEGORY_STATIC(Name, DefaultVerbosity, CompiledVerbosity) static const FMockLogCategory Name
#define UE_LOG(Category, Verbosity, ...) (Category).Write(#Verbosity, FString::Printf(__VA_ARGS__))
