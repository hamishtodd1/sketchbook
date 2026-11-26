// When the app crashes, it says where.
//
// A crash with nobody at a debugger is otherwise a window that vanishes. So an
// unhandled fault prints its code and the faulting thread's stack -- each frame
// as an offset into the executable, which `nm -C` on the build turns into the
// function it was in -- and then lets Windows carry on as it would have. It
// prints it twice: on stderr, and into `%APPDATA%\sketchbook\crash.txt`, since
// an app started without a terminal (or from one nobody can see, in a headset)
// otherwise loses it.
// Win32 and raylib-free, like the rest of that layer.
#include "crash.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace sb::crash {
namespace {

// Found at start, so a crash has nothing to look up.
wchar_t reportPath[MAX_PATH] = {};

// The report, as it is written: to stderr, and kept for the file.
char        kept[8192];
std::size_t keptLength = 0;
void Say(const char* line) {
  std::fputs(line, stderr);
  const std::size_t length = std::strlen(line);
  if (keptLength + length < sizeof(kept)) {
    std::memcpy(kept + keptLength, line, length);
    keptLength += length;
  }
}

LONG WINAPI Report(EXCEPTION_POINTERS* info) {
  const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
  char line[256];
  std::snprintf(line, sizeof(line), "CRASH: exception 0x%08lx, thread %lu, executable at 0x%llx\n",
                static_cast<unsigned long>(info->ExceptionRecord->ExceptionCode),
                static_cast<unsigned long>(GetCurrentThreadId()),
                static_cast<unsigned long long>(base));
  Say(line);
  // Walked from the fault itself rather than from here, using the unwind
  // tables every x64 function carries, so the frames are the ones that failed.
  CONTEXT context = *info->ContextRecord;
  for (int i = 0; i < 40 && context.Rip != 0; ++i) {
    const std::uintptr_t at = static_cast<std::uintptr_t>(context.Rip);
    std::snprintf(line, sizeof(line), "CRASH:   0x%llx  (exe+0x%llx)\n",
                  static_cast<unsigned long long>(at), static_cast<unsigned long long>(at - base));
    Say(line);
    DWORD64           imageBase = 0;
    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
    if (function == nullptr) {
      // A leaf function: its caller's address is the top of the stack.
      context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
      context.Rsp += 8;
      continue;
    }
    void*   handlerData = nullptr;
    DWORD64 establisher = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData,
                     &establisher, nullptr);
  }
  std::fflush(stderr);
  if (reportPath[0] != L'\0') {
    const HANDLE file = CreateFileW(reportPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      WriteFile(file, kept, static_cast<DWORD>(keptLength), &written, nullptr);
      CloseHandle(file);
    }
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void Install() {
  wchar_t appData[MAX_PATH];
  const DWORD got = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
  if (got > 0 && got < MAX_PATH - 32) {
    std::swprintf(reportPath, MAX_PATH, L"%ls\\sketchbook\\crash.txt", appData);
  }
  SetUnhandledExceptionFilter(Report);
}

}  // namespace sb::crash

#else

namespace sb::crash {
void Install() {}
}  // namespace sb::crash

#endif
