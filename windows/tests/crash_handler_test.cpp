#include <windows.h>

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>

#include "../src/platform/ksm_crash_handler.h"

namespace {

bool ContainsWideText(const std::string &bytes, const std::wstring &needle) {
  std::string encoded(needle.size() * 2, '\0');
  for (std::size_t index = 0; index < needle.size(); ++index) {
    encoded[index * 2] = static_cast<char>(needle[index] & 0xFF);
    encoded[index * 2 + 1] =
        static_cast<char>((needle[index] >> 8) & 0xFF);
  }
  return bytes.find(encoded) != std::string::npos;
}

std::string ReadFileBytes(const std::wstring &path) {
  std::ifstream stream(std::filesystem::path(path), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(stream),
                     std::istreambuf_iterator<char>());
}

std::wstring ExecutablePath() {
  wchar_t buffer[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameW(
      nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
  return length > 0 && length < std::size(buffer) ? std::wstring(buffer)
                                                  : std::wstring();
}

DWORD RunChild(const std::wstring &mode, const std::wstring &log_path) {
  const std::wstring executable = ExecutablePath();
  std::wstring command_line = L"\"" + executable + L"\" --child " + mode +
                              L" \"" + log_path + L"\"";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(executable.c_str(), command_line.data(), nullptr,
                      nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                      &startup, &process)) {
    std::fprintf(stderr, "CreateProcessW failed: %lu\n", GetLastError());
    return 0xFFFFFFFFu;
  }
  WaitForSingleObject(process.hProcess, 30000);
  DWORD exit_code = 0xFFFFFFFFu;
  GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return exit_code;
}

bool CheckChild(const wchar_t *mode, DWORD expected_code,
                const std::wstring &log_path,
                const std::initializer_list<const wchar_t *> &required,
                const std::initializer_list<const wchar_t *> &forbidden) {
  DeleteFileW(log_path.c_str());
  const DWORD exit_code = RunChild(mode, log_path);
  if (exit_code != expected_code) {
    std::fprintf(stderr,
                 "[%ls] exit code 0x%08lX, expected 0x%08lX\n", mode,
                 static_cast<unsigned long>(exit_code),
                 static_cast<unsigned long>(expected_code));
    return false;
  }
  const std::string content = ReadFileBytes(log_path);
  if (content.empty()) {
    std::fprintf(stderr, "[%ls] crash log is missing: %ls\n", mode,
                 log_path.c_str());
    return false;
  }
  bool passed = true;
  for (const wchar_t *text : required) {
    if (!ContainsWideText(content, text)) {
      std::fprintf(stderr, "[%ls] crash log is missing %ls\n", mode, text);
      passed = false;
    }
  }
  for (const wchar_t *text : forbidden) {
    if (ContainsWideText(content, text)) {
      std::fprintf(stderr, "[%ls] crash log unexpectedly contains %ls\n",
                   mode, text);
      passed = false;
    }
  }
  DeleteFileW(log_path.c_str());
  return passed;
}

int RunChildMode(const std::wstring &mode, const std::wstring &log_path) {
  KSMCrashHandlerOptions options;
  options.log_path = log_path;
  options.application_name = L"KasumiCrashTest";
  options.application_version = L"0.1.0";
  options.dialog = false;
  options.stack_trace = mode != L"minimal";
  if (!KSMCrashHandler::Install(options)) {
    return 2;
  }
  if (mode == L"terminate") {
    std::terminate();
  }
  ULONG_PTR parameters[2] = {1, 0};
  RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 2, parameters);
  return 3;
}

} // namespace

int main() {
  int argument_count = 0;
  LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
  if (arguments == nullptr) {
    return 1;
  }
  bool child_mode = false;
  std::wstring child_mode_name;
  std::wstring child_log_path;
  if (argument_count >= 4 && std::wstring(arguments[1]) == L"--child") {
    child_mode = true;
    child_mode_name = arguments[2];
    child_log_path = arguments[3];
  }
  LocalFree(arguments);
  if (child_mode) {
    return RunChildMode(child_mode_name, child_log_path);
  }

  wchar_t temp_path[MAX_PATH] = {};
  if (GetTempPathW(MAX_PATH, temp_path) == 0) {
    std::fprintf(stderr, "GetTempPathW failed: %lu\n", GetLastError());
    return 1;
  }
  const std::wstring prefix = std::wstring(temp_path) + L"kasumi-crash-test-" +
                              std::to_wstring(GetCurrentProcessId()) + L"-";
  const std::wstring stack_log = prefix + L"stack.log";
  const std::wstring minimal_log = prefix + L"minimal.log";
  const std::wstring terminate_log = prefix + L"terminate.log";

  bool passed = true;
  passed &= CheckChild(
      L"stack", EXCEPTION_ACCESS_VIOLATION, stack_log,
      {L"=== Kasumi Crash Report ===", L"KasumiCrashTest 0.1.0",
       L"EXCEPTION_ACCESS_VIOLATION",
       L"Memory access: write at 0x0000000000000000", L"Registers:",
       L"Call stack:", L"#00", L"Loaded modules:", L"=== End Crash Report ==="},
      {});
  passed &= CheckChild(
      L"minimal", EXCEPTION_ACCESS_VIOLATION, minimal_log,
      {L"=== Kasumi Crash Report ===", L"EXCEPTION_ACCESS_VIOLATION",
       L"Stack trace: disabled by configuration"},
      {L"Call stack:", L"Loaded modules:", L"Registers:"});
  passed &= CheckChild(
      L"terminate", 0xE06D7363u, terminate_log,
      {L"=== Kasumi Crash Report ===", L"CPP_EH_EXCEPTION",
       L"std::terminate", L"Call stack:"},
      {});
  if (!passed) {
    std::fprintf(stderr, "Kasumi crash handler test failed.\n");
    return 1;
  }
  std::printf("Kasumi crash handler test passed.\n");
  return 0;
}
