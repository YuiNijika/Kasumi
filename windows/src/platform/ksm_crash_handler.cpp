#include "ksm_crash_handler.h"

#include <windows.h>
#include <dbghelp.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iterator>
#include <string>

namespace {

constexpr wchar_t kDefaultApplicationName[] = L"Kasumi";
constexpr std::size_t kMaxFrames = 64;
constexpr std::size_t kMaxModules = 256;
constexpr DWORD kFatalApplicationExitCode = 0x40000015u;
constexpr DWORD kCppExceptionCode = 0xE06D7363u;

using SignalHandler = void (*)(int);

struct CrashHandlerState {
  volatile LONG handling = 0;
  bool installed = false;
  bool dialog = true;
  bool stack_trace = true;
  wchar_t log_path[1024] = {};
  wchar_t application_name[256] = {};
  wchar_t application_version[128] = {};
  UINT previous_error_mode = 0;
  LPTOP_LEVEL_EXCEPTION_FILTER previous_filter = nullptr;
  std::terminate_handler previous_terminate = nullptr;
  SignalHandler previous_abort_handler = nullptr;
};

CrashHandlerState g_state;

struct CrashReport {
  DWORD code = 0;
  std::uintptr_t address = 0;
  const EXCEPTION_RECORD *record = nullptr;
  const CONTEXT *context = nullptr;
  const void *const *frames = nullptr;
  std::size_t frame_count = 0;
  const wchar_t *reason = nullptr;
};

const wchar_t *ApplicationName() {
  return g_state.application_name[0] != L'\0' ? g_state.application_name
                                               : kDefaultApplicationName;
}

void WriteText(HANDLE file, const wchar_t *text) {
  if (file == INVALID_HANDLE_VALUE || text == nullptr) {
    return;
  }
  const char *cursor = reinterpret_cast<const char *>(text);
  DWORD remaining = static_cast<DWORD>(std::wcslen(text) * sizeof(wchar_t));
  while (remaining > 0) {
    DWORD written = 0;
    if (!WriteFile(file, cursor, remaining, &written, nullptr) ||
        written == 0) {
      break;
    }
    cursor += written;
    remaining -= written;
  }
}

const wchar_t *ExceptionCodeName(DWORD code) {
  switch (code) {
  case EXCEPTION_ACCESS_VIOLATION:
    return L"EXCEPTION_ACCESS_VIOLATION";
  case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    return L"EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
  case EXCEPTION_BREAKPOINT:
    return L"EXCEPTION_BREAKPOINT";
  case EXCEPTION_DATATYPE_MISALIGNMENT:
    return L"EXCEPTION_DATATYPE_MISALIGNMENT";
  case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    return L"EXCEPTION_FLT_DIVIDE_BY_ZERO";
  case EXCEPTION_ILLEGAL_INSTRUCTION:
    return L"EXCEPTION_ILLEGAL_INSTRUCTION";
  case EXCEPTION_IN_PAGE_ERROR:
    return L"EXCEPTION_IN_PAGE_ERROR";
  case EXCEPTION_INT_DIVIDE_BY_ZERO:
    return L"EXCEPTION_INT_DIVIDE_BY_ZERO";
  case EXCEPTION_STACK_OVERFLOW:
    return L"EXCEPTION_STACK_OVERFLOW";
  case EXCEPTION_PRIV_INSTRUCTION:
    return L"EXCEPTION_PRIV_INSTRUCTION";
  case EXCEPTION_NONCONTINUABLE_EXCEPTION:
    return L"EXCEPTION_NONCONTINUABLE_EXCEPTION";
  case kCppExceptionCode:
    return L"CPP_EH_EXCEPTION";
  case kFatalApplicationExitCode:
    return L"STATUS_FATAL_APP_EXIT";
  default:
    return nullptr;
  }
}

void FormatExceptionCode(DWORD code, wchar_t *buffer, std::size_t size) {
  const wchar_t *name = ExceptionCodeName(code);
  if (name != nullptr) {
    std::swprintf(buffer, size, L"0x%08lX (%ls)", code, name);
  } else {
    std::swprintf(buffer, size, L"0x%08lX", code);
  }
}

void DescribeAddress(std::uintptr_t address, wchar_t *buffer, std::size_t size) {
  wchar_t module_path[MAX_PATH] = {};
  HMODULE module = nullptr;
  if (GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          reinterpret_cast<LPCWSTR>(address),
          &module
      ) &&
      module != nullptr &&
      GetModuleFileNameW(module, module_path, static_cast<DWORD>(std::size(module_path))) > 0) {
    const wchar_t *name = std::wcsrchr(module_path, L'\\');
    name = name != nullptr ? name + 1 : module_path;
    const auto offset =
        address - reinterpret_cast<std::uintptr_t>(module);
    std::swprintf(buffer, size, L"%ls+0x%llX", name,
                  static_cast<unsigned long long>(offset));
    return;
  }
  std::swprintf(buffer, size, L"0x%016llX",
                static_cast<unsigned long long>(address));
}

void WriteRegisters(HANDLE file, const CONTEXT *context) {
#if defined(_M_AMD64)
  if (context == nullptr) {
    return;
  }
  wchar_t line[1024];
  WriteText(file, L"Registers:\r\n");
  std::swprintf(line, std::size(line),
                L"  RIP=0x%016llX RSP=0x%016llX RBP=0x%016llX EFLAGS=0x%08lX\r\n",
                static_cast<unsigned long long>(context->Rip),
                static_cast<unsigned long long>(context->Rsp),
                static_cast<unsigned long long>(context->Rbp),
                static_cast<unsigned long>(context->EFlags));
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"  RAX=0x%016llX RBX=0x%016llX RCX=0x%016llX RDX=0x%016llX\r\n",
                static_cast<unsigned long long>(context->Rax),
                static_cast<unsigned long long>(context->Rbx),
                static_cast<unsigned long long>(context->Rcx),
                static_cast<unsigned long long>(context->Rdx));
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"  RSI=0x%016llX RDI=0x%016llX R08=0x%016llX R09=0x%016llX\r\n",
                static_cast<unsigned long long>(context->Rsi),
                static_cast<unsigned long long>(context->Rdi),
                static_cast<unsigned long long>(context->R8),
                static_cast<unsigned long long>(context->R9));
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"  R10=0x%016llX R11=0x%016llX R12=0x%016llX R13=0x%016llX\r\n",
                static_cast<unsigned long long>(context->R10),
                static_cast<unsigned long long>(context->R11),
                static_cast<unsigned long long>(context->R12),
                static_cast<unsigned long long>(context->R13));
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"  R14=0x%016llX R15=0x%016llX\r\n",
                static_cast<unsigned long long>(context->R14),
                static_cast<unsigned long long>(context->R15));
  WriteText(file, line);
#else
  (void)file;
  (void)context;
#endif
}

void WriteStackFrame(HANDLE file, int index, std::uintptr_t address,
                     HANDLE process, bool symbols_ready) {
  wchar_t module[512] = {};
  DescribeAddress(address, module, std::size(module));
  wchar_t symbol[512] = {};
  wchar_t source[512] = {};
  if (symbols_ready) {
    alignas(SYMBOL_INFOW) BYTE storage[sizeof(SYMBOL_INFOW) +
                                       256 * sizeof(wchar_t)] = {};
    auto *info = reinterpret_cast<SYMBOL_INFOW *>(storage);
    info->SizeOfStruct = sizeof(SYMBOL_INFOW);
    info->MaxNameLen = 256;
    DWORD64 displacement = 0;
    if (SymFromAddrW(process, static_cast<DWORD64>(address), &displacement,
                     info)) {
      std::swprintf(symbol, std::size(symbol), L" %ls+0x%llX", info->Name,
                    static_cast<unsigned long long>(displacement));
    }
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD line_displacement = 0;
    if (SymGetLineFromAddrW64(process, static_cast<DWORD64>(address),
                              &line_displacement, &line) &&
        line.FileName != nullptr) {
      const wchar_t *file_name = std::wcsrchr(line.FileName, L'\\');
      file_name = file_name != nullptr ? file_name + 1 : line.FileName;
      std::swprintf(source, std::size(source), L" (%ls:%lu)", file_name,
                    line.LineNumber);
    }
  }
  wchar_t output[1536];
  std::swprintf(output, std::size(output),
                L"  #%02d 0x%016llX %ls%ls%ls\r\n", index,
                static_cast<unsigned long long>(address), module, symbol,
                source);
  WriteText(file, output);
}

void WriteLoadedModules(HANDLE file) {
  HANDLE snapshot = CreateToolhelp32Snapshot(
      TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
  if (snapshot == INVALID_HANDLE_VALUE) {
    return;
  }
  WriteText(file, L"Loaded modules:\r\n");
  MODULEENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  std::size_t count = 0;
  for (BOOL found = Module32FirstW(snapshot, &entry);
       found && count < kMaxModules;
       found = Module32NextW(snapshot, &entry), ++count) {
    wchar_t line[1024];
    std::swprintf(line, std::size(line), L"  0x%016llX 0x%08lX %ls\r\n",
                  static_cast<unsigned long long>(
                      reinterpret_cast<std::uintptr_t>(entry.modBaseAddr)),
                  static_cast<unsigned long>(entry.modBaseSize),
                  entry.szExePath);
    WriteText(file, line);
  }
  CloseHandle(snapshot);
}

void WriteCallStack(HANDLE file, const CrashReport &report) {
  HANDLE process = GetCurrentProcess();
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES |
                SYMOPT_FAIL_CRITICAL_ERRORS);
  wchar_t executable_path[MAX_PATH] = {};
  wchar_t symbol_search_path[MAX_PATH] = {};
  const DWORD executable_length = GetModuleFileNameW(
      nullptr, executable_path,
      static_cast<DWORD>(std::size(executable_path)));
  if (executable_length > 0 &&
      executable_length < std::size(executable_path)) {
    wcsncpy_s(symbol_search_path, std::size(symbol_search_path),
              executable_path, _TRUNCATE);
    wchar_t *separator = std::wcsrchr(symbol_search_path, L'\\');
    if (separator != nullptr) {
      *separator = L'\0';
    }
  }
  const bool symbols_ready =
      SymInitializeW(process,
                     symbol_search_path[0] != L'\0' ? symbol_search_path
                                                    : nullptr,
                     TRUE) != FALSE;
  WriteText(file, L"Call stack:\r\n");
  std::size_t written_frames = 0;

  if (report.frames != nullptr) {
    for (std::size_t index = 0;
         index < report.frame_count && index < kMaxFrames; ++index) {
      const auto address =
          reinterpret_cast<std::uintptr_t>(report.frames[index]);
      if (address == 0) {
        continue;
      }
      WriteStackFrame(file, static_cast<int>(written_frames), address,
                      process, symbols_ready);
      ++written_frames;
    }
  }
#if defined(_M_AMD64)
  if (written_frames == 0 && report.context != nullptr &&
      report.code != EXCEPTION_STACK_OVERFLOW) {
    CONTEXT context = *report.context;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = context.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;
    HANDLE thread = GetCurrentThread();
    for (std::size_t index = 0; index < kMaxFrames; ++index) {
      if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame,
                       &context, nullptr, SymFunctionTableAccess64,
                       SymGetModuleBase64, nullptr)) {
        break;
      }
      const auto address =
          static_cast<std::uintptr_t>(frame.AddrPC.Offset);
      if (address == 0) {
        break;
      }
      WriteStackFrame(file, static_cast<int>(written_frames), address,
                      process, symbols_ready);
      ++written_frames;
    }
  }
#endif
  if (written_frames == 0) {
    void *frames[kMaxFrames] = {};
    const USHORT count =
        RtlCaptureStackBackTrace(1, kMaxFrames, frames, nullptr);
    for (USHORT index = 0; index < count; ++index) {
      const auto address = reinterpret_cast<std::uintptr_t>(frames[index]);
      if (address == 0) {
        continue;
      }
      WriteStackFrame(file, static_cast<int>(written_frames), address,
                      process, symbols_ready);
      ++written_frames;
    }
  }
  if (written_frames == 0) {
    WriteText(file, L"  <unavailable>\r\n");
  }
  if (symbols_ready) {
    SymCleanup(process);
  }
  WriteLoadedModules(file);
}

void WriteCrashReport(HANDLE file, const CrashReport &report) {
  wchar_t line[2048];
  SYSTEMTIME now{};
  GetLocalTime(&now);
  wchar_t address_text[512] = {};
  DescribeAddress(report.address, address_text, std::size(address_text));
  wchar_t code_text[128] = {};
  FormatExceptionCode(report.code, code_text, std::size(code_text));
  const wchar_t *reason =
      report.reason != nullptr ? report.reason : L"Unhandled exception";

  std::swprintf(
      line, std::size(line),
      L"[%04u-%02u-%02u %02u:%02u:%02u.%03u] [FATAL] %ls 0x%08lX at %ls\r\n",
      now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
      now.wMilliseconds, reason, report.code, address_text);
  WriteText(file, line);
  WriteText(file, L"=== Kasumi Crash Report ===\r\n");

  if (g_state.application_version[0] != L'\0') {
    std::swprintf(line, std::size(line), L"Application: %ls %ls\r\n",
                  ApplicationName(), g_state.application_version);
  } else {
    std::swprintf(line, std::size(line), L"Application: %ls\r\n",
                  ApplicationName());
  }
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"Process ID: %lu\r\nThread ID: %lu\r\n",
                static_cast<unsigned long>(GetCurrentProcessId()),
                static_cast<unsigned long>(GetCurrentThreadId()));
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"Time: %04u-%02u-%02u %02u:%02u:%02u.%03u\r\n", now.wYear,
                now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
                now.wMilliseconds);
  WriteText(file, line);
  std::swprintf(line, std::size(line),
                L"Reason: %ls\r\nException code: %ls\r\n"
                L"Exception address: 0x%016llX (%ls)\r\n",
                reason, code_text,
                static_cast<unsigned long long>(report.address),
                address_text);
  WriteText(file, line);

  if (report.record != nullptr) {
    std::swprintf(line, std::size(line), L"Exception flags: 0x%08lX\r\n",
                  static_cast<unsigned long>(report.record->ExceptionFlags));
    WriteText(file, line);
    const DWORD parameter_count = report.record->NumberParameters <=
                                          EXCEPTION_MAXIMUM_PARAMETERS
                                      ? report.record->NumberParameters
                                      : EXCEPTION_MAXIMUM_PARAMETERS;
    for (DWORD index = 0; index < parameter_count; ++index) {
      std::swprintf(
          line, std::size(line), L"Exception parameter[%lu]: 0x%016llX\r\n",
          static_cast<unsigned long>(index),
          static_cast<unsigned long long>(
              report.record->ExceptionInformation[index]));
      WriteText(file, line);
    }
    if (report.code == EXCEPTION_ACCESS_VIOLATION && parameter_count >= 2) {
      const ULONG_PTR operation = report.record->ExceptionInformation[0];
      const ULONG_PTR target = report.record->ExceptionInformation[1];
      const wchar_t *operation_name = operation == 0   ? L"read"
                                      : operation == 1 ? L"write"
                                      : operation == 8 ? L"execute"
                                                       : L"access";
      std::swprintf(line, std::size(line),
                    L"Memory access: %ls at 0x%016llX\r\n", operation_name,
                    static_cast<unsigned long long>(target));
      WriteText(file, line);
    }
  }

  if (g_state.stack_trace) {
    WriteRegisters(file, report.context);
    WriteCallStack(file, report);
  } else {
    WriteText(file, L"Stack trace: disabled by configuration\r\n");
  }
  WriteText(file, L"=== End Crash Report ===\r\n\r\n");
}

HANDLE OpenCrashLog(const wchar_t *preferred, wchar_t *used_path,
                    std::size_t used_size) {
  if (preferred != nullptr && preferred[0] != L'\0') {
    HANDLE file = CreateFileW(preferred, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      wcsncpy_s(used_path, used_size, preferred, _TRUNCATE);
      return file;
    }
  }
  wchar_t temp_path[MAX_PATH] = {};
  if (GetTempPathW(MAX_PATH, temp_path) > 0) {
    wchar_t fallback[1024];
    std::swprintf(fallback, std::size(fallback), L"%lsKasumi-crash-%lu.log",
                  temp_path, static_cast<unsigned long>(GetCurrentProcessId()));
    HANDLE file = CreateFileW(fallback, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      wcsncpy_s(used_path, used_size, fallback, _TRUNCATE);
      return file;
    }
  }
  return INVALID_HANDLE_VALUE;
}

void ShowCrashDialog(const CrashReport &report, const wchar_t *log_path) {
  wchar_t address_text[512] = {};
  DescribeAddress(report.address, address_text, std::size(address_text));
  wchar_t code_text[128] = {};
  FormatExceptionCode(report.code, code_text, std::size(code_text));
  wchar_t message[2048];
  const wchar_t *stack_state =
      g_state.stack_trace
          ? L"已记录"
          : L"未记录（可通过 windows.crash.stackTrace 开启）";
  if (log_path != nullptr) {
    std::swprintf(message, std::size(message),
                  L"%ls 发生崩溃，已写入崩溃日志。\r\n\r\n"
                  L"异常代码: %ls\r\n异常位置: %ls\r\n调用栈: %ls\r\n\r\n"
                  L"日志文件:\r\n%ls",
                  ApplicationName(), code_text, address_text, stack_state,
                  log_path);
  } else {
    std::swprintf(message, std::size(message),
                  L"%ls 发生崩溃，但崩溃日志写入失败。\r\n\r\n"
                  L"异常代码: %ls\r\n异常位置: %ls\r\n调用栈: %ls\r\n\r\n"
                  L"请检查 %ls 所在目录的写入权限。",
                  ApplicationName(), code_text, address_text, stack_state,
                  g_state.log_path);
  }
  wchar_t title[320];
  std::swprintf(title, std::size(title), L"%ls 已崩溃", ApplicationName());
  MessageBoxW(nullptr, message, title,
              MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
}

[[noreturn]] void CompleteCrashHandling(const CrashReport &report) {
  wchar_t used_path[1024] = {};
  HANDLE file =
      OpenCrashLog(g_state.log_path, used_path, std::size(used_path));
  if (file != INVALID_HANDLE_VALUE) {
    WriteCrashReport(file, report);
    FlushFileBuffers(file);
    CloseHandle(file);
  }
  if (g_state.dialog) {
    ShowCrashDialog(report, used_path[0] != L'\0' ? used_path : nullptr);
  }
  TerminateProcess(GetCurrentProcess(),
                   report.code != 0 ? report.code : 1);
  for (;;) {
    Sleep(INFINITE);
  }
}

LONG WINAPI CrashExceptionFilter(EXCEPTION_POINTERS *info) {
  if (info == nullptr || info->ExceptionRecord == nullptr) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  if (InterlockedCompareExchange(&g_state.handling, 1, 0) != 0) {
    TerminateProcess(GetCurrentProcess(), 1);
  }
  CrashReport report;
  report.code = info->ExceptionRecord->ExceptionCode;
  report.address = reinterpret_cast<std::uintptr_t>(
      info->ExceptionRecord->ExceptionAddress);
  report.record = info->ExceptionRecord;
  report.context = info->ContextRecord;
  report.reason = L"Unhandled exception";
  CompleteCrashHandling(report);
}

void CrashTerminateHandler() {
  if (InterlockedCompareExchange(&g_state.handling, 1, 0) != 0) {
    TerminateProcess(GetCurrentProcess(), 1);
  }
  CONTEXT context{};
  RtlCaptureContext(&context);
  void *frames[kMaxFrames] = {};
  const USHORT count =
      RtlCaptureStackBackTrace(0, kMaxFrames, frames, nullptr);
  CrashReport report;
  report.code = kCppExceptionCode;
  report.address = count > 0 ? reinterpret_cast<std::uintptr_t>(frames[0]) : 0;
  report.context = &context;
  report.frames = frames;
  report.frame_count = count;
  report.reason = L"Unhandled C++ exception (std::terminate)";
  CompleteCrashHandling(report);
}

void CrashSignalHandler(int signal_number) {
  if (InterlockedCompareExchange(&g_state.handling, 1, 0) != 0) {
    TerminateProcess(GetCurrentProcess(), 1);
  }
  CONTEXT context{};
  RtlCaptureContext(&context);
  void *frames[kMaxFrames] = {};
  const USHORT count =
      RtlCaptureStackBackTrace(0, kMaxFrames, frames, nullptr);
  wchar_t reason[96];
  std::swprintf(reason, std::size(reason), L"Runtime signal %d",
                signal_number);
  CrashReport report;
  report.code = kFatalApplicationExitCode;
  report.address = count > 0 ? reinterpret_cast<std::uintptr_t>(frames[0]) : 0;
  report.context = &context;
  report.frames = frames;
  report.frame_count = count;
  report.reason = reason;
  CompleteCrashHandling(report);
}

} // namespace

std::wstring KSMCrashHandler::DefaultLogPath() {
  PWSTR local_app_data = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE,
                                  nullptr, &local_app_data)) ||
      local_app_data == nullptr) {
    return {};
  }
  std::filesystem::path result(local_app_data);
  CoTaskMemFree(local_app_data);

  wchar_t executable_path[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameW(
      nullptr, executable_path, static_cast<DWORD>(std::size(executable_path)));
  const std::wstring executable_name =
      length > 0 && length < std::size(executable_path)
          ? std::filesystem::path(executable_path).stem().wstring()
          : L"Kasumi";
  return (result / L"Kasumi" / L"Logs" / (executable_name + L".log"))
      .wstring();
}

bool KSMCrashHandler::Install(const KSMCrashHandlerOptions &options) {
  if (!options.enabled) {
    Uninstall();
    return false;
  }
  const std::wstring log_path =
      options.log_path.empty() ? DefaultLogPath() : options.log_path;
  if (log_path.empty()) {
    return false;
  }
  std::error_code error;
  const auto parent = std::filesystem::path(log_path).parent_path();
  if (!parent.empty()) {
    std::filesystem::create_directories(parent, error);
  }

  std::wstring application_name = options.application_name;
  if (application_name.empty()) {
    wchar_t executable_path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(
        nullptr, executable_path,
        static_cast<DWORD>(std::size(executable_path)));
    if (length > 0 && length < std::size(executable_path)) {
      application_name =
          std::filesystem::path(executable_path).stem().wstring();
    }
  }

  wcsncpy_s(g_state.log_path, std::size(g_state.log_path), log_path.c_str(),
            _TRUNCATE);
  wcsncpy_s(g_state.application_name, std::size(g_state.application_name),
            application_name.c_str(), _TRUNCATE);
  wcsncpy_s(g_state.application_version,
            std::size(g_state.application_version),
            options.application_version.c_str(), _TRUNCATE);
  g_state.dialog = options.dialog;
  g_state.stack_trace = options.stack_trace;
  InterlockedExchange(&g_state.handling, 0);

  if (!g_state.installed) {
    g_state.previous_error_mode =
        SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    g_state.previous_filter =
        SetUnhandledExceptionFilter(CrashExceptionFilter);
    g_state.previous_terminate = std::set_terminate(CrashTerminateHandler);
    // Hardware exceptions (access violation, divide by zero, illegal
    // instruction) stay with the SEH filter so the report keeps the exception
    // record and faulting context. Installing CRT SIGSEGV/SIGFPE/SIGILL
    // handlers would intercept them first and lose that detail.
    g_state.previous_abort_handler =
        std::signal(SIGABRT, CrashSignalHandler);
    g_state.installed = true;
  }
  return true;
}

void KSMCrashHandler::Uninstall() {
  if (!g_state.installed) {
    return;
  }
  SetUnhandledExceptionFilter(g_state.previous_filter);
  if (g_state.previous_terminate != nullptr) {
    std::set_terminate(g_state.previous_terminate);
  }
  if (g_state.previous_abort_handler != SIG_ERR) {
    std::signal(SIGABRT, g_state.previous_abort_handler);
  }
  SetErrorMode(g_state.previous_error_mode);
  g_state.installed = false;
  InterlockedExchange(&g_state.handling, 0);
}

bool KSMCrashHandler::installed() noexcept {
  return g_state.installed;
}
