// Definitions behind the mock core headers.

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"

#include <cstdio>
#include <deque>

EMockThread GMockThread = EMockThread::Game;
std::vector<std::string> GMockLog;
FString GMockCommandLine;
FString GMockBaseDir;

std::string MockToUtf8(const TCHAR *Text)
{
  std::string Out;
  for (; *Text != 0; ++Text)
  {
    // The tests are ASCII: anything else is garbage read as text.
    check(*Text < 0x80);
    Out.push_back(char(*Text));
  }
  return Out;
}

std::u16string MockToTchar(const char *Text)
{
  std::u16string Out;
  for (; *Text != 0; ++Text)
  {
    check(static_cast<unsigned char>(*Text) < 0x80);
    Out.push_back(TCHAR(*Text));
  }
  return Out;
}

void MockCheckFailed(const char *Expression, const char *File, int Line)
{
  std::fprintf(stderr, "%s:%d: check(%s) failed\n", File, Line, Expression);
  std::abort();
}

FString FString::Format_(const TCHAR *Format, std::vector<FMockArg> Args)
{
  FString Out;
  std::size_t Next = 0;
  for (; *Format != 0; ++Format)
  {
    if (*Format != u'%')
    {
      Out.Value.push_back(*Format);
      continue;
    }
    ++Format;
    check(Next < Args.size());
    const FMockArg &Arg = Args[Next++];
    switch (*Format)
    {
    case u's':
      check(Arg.Kind == FMockArg::EKind::Text);
      Out.Value += Arg.Text;
      break;
    case u'd':
      check(Arg.Kind == FMockArg::EKind::Signed);
      Out.Value += MockToTchar(std::to_string(Arg.Signed).c_str());
      break;
    case u'u':
      check(Arg.Kind == FMockArg::EKind::Unsigned);
      Out.Value += MockToTchar(std::to_string(Arg.Unsigned).c_str());
      break;
    default:
      check(!"a format the mock does not know");
    }
  }
  check(Next == Args.size());
  return Out;
}

const TCHAR *FCommandLine::Get()
{
  return *GMockCommandLine;
}

const TCHAR *FPlatformProcess::BaseDir()
{
  return *GMockBaseDir;
}

bool FParse::Value(const TCHAR *Stream, const TCHAR *Match, FString &Out)
{
  const std::u16string Line(Stream);
  const std::size_t Found = Line.find(Match);
  if (Found == std::u16string::npos)
  {
    return false;
  }
  const std::size_t Start = Found + std::u16string(Match).size();
  const std::size_t End = Line.find_first_of(u" ,)", Start);
  Out = FString(Line.substr(Start, End == std::u16string::npos ? End : End - Start).c_str());
  return true;
}

namespace
{
  std::deque<std::function<void(FRHICommandListImmediate &)>> RenderCommands;
  std::deque<std::function<void(FRHICommandListImmediate &)>> RhiCommands;

  void Drain(std::deque<std::function<void(FRHICommandListImmediate &)>> &Commands, EMockThread Thread)
  {
    GMockThread = Thread;
    FRHICommandListImmediate List;
    while (!Commands.empty())
    {
      // Destroyed on this thread, along with whatever it captured.
      const std::function<void(FRHICommandListImmediate &)> Command = std::move(Commands.front());
      Commands.pop_front();
      Command(List);
    }
    GMockThread = EMockThread::Game;
  }
}

void MockEnqueueRenderCommand(std::function<void(FRHICommandListImmediate &)> Command)
{
  check(IsInGameThread());
  RenderCommands.push_back(std::move(Command));
}

void FRHICommandListImmediate::EnqueueLambda(std::function<void(FRHICommandListImmediate &)> Command)
{
  check(GMockThread == EMockThread::Render);
  RhiCommands.push_back(std::move(Command));
}

void FlushRenderingCommands()
{
  check(IsInGameThread());
  Drain(RenderCommands, EMockThread::Render);
  Drain(RhiCommands, EMockThread::RHI);
}
