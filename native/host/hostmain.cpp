// Solstice's host engine process. Sunshine's host code is compiled into this
// executable; this file is the entry point Solstice owns: it runs the Windows
// service wrapper (launching the engine in the logged-in user's session, as
// Sunshine's own service helper did) and forwards other commands straight to
// Sunshine's main.

#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

extern int sunshine_main(int argc, char *argv[]);

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wtsapi32.h>

// PROC_THREAD_ATTRIBUTE_JOB_LIST is missing from some MinGW headers
#ifndef PROC_THREAD_ATTRIBUTE_JOB_LIST
#define PROC_THREAD_ATTRIBUTE_JOB_LIST ProcThreadAttributeValue(13, FALSE, TRUE, FALSE)
#endif

namespace {

SERVICE_STATUS_HANDLE gStatusHandle = nullptr;
SERVICE_STATUS gStatus = {};
HANDLE gStopEvent = nullptr;
HANDLE gSessionChangeEvent = nullptr;
std::wstring gServiceName = L"SolsticeHost";
std::wstring gModulePath;

DWORD WINAPI handlerEx(DWORD control, DWORD eventType, LPVOID, LPVOID) {
  switch (control) {
  case SERVICE_CONTROL_INTERROGATE:
    return NO_ERROR;
  case SERVICE_CONTROL_SESSIONCHANGE:
    if (eventType == WTS_CONSOLE_CONNECT) SetEvent(gSessionChangeEvent);
    return NO_ERROR;
  case SERVICE_CONTROL_PRESHUTDOWN:
  case SERVICE_CONTROL_STOP:
    gStatus.dwCurrentState = SERVICE_STOP_PENDING;
    gStatus.dwControlsAccepted = 0;
    gStatus.dwWaitHint = 30000;
    SetServiceStatus(gStatusHandle, &gStatus);
    SetEvent(gStopEvent);
    return NO_ERROR;
  default:
    return ERROR_CALL_NOT_IMPLEMENTED;
  }
}

HANDLE createJobObjectForChild() {
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (!job) return nullptr;
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {};
  info.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  info.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_BREAKAWAY_OK;
  if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
    CloseHandle(job);
    return nullptr;
  }
  return job;
}

LPPROC_THREAD_ATTRIBUTE_LIST allocateAttributeList(DWORD count) {
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, count, 0, &size);
  auto list = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(), 0, size));
  if (!list) return nullptr;
  if (!InitializeProcThreadAttributeList(list, count, 0, &size)) {
    HeapFree(GetProcessHeap(), 0, list);
    return nullptr;
  }
  return list;
}

HANDLE duplicateTokenForSession(DWORD sessionId) {
  HANDLE current = nullptr;
  const DWORD access = TOKEN_ASSIGN_PRIMARY | TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID;
  if (!OpenProcessToken(GetCurrentProcess(), access, &current)) return nullptr;
  HANDLE token = nullptr;
  const BOOL ok = DuplicateTokenEx(current, TOKEN_ALL_ACCESS, nullptr, SecurityImpersonation,
                                   TokenPrimary, &token);
  CloseHandle(current);
  if (!ok) return nullptr;
  if (!SetTokenInformation(token, TokenSessionId, &sessionId, sizeof(sessionId))) {
    CloseHandle(token);
    return nullptr;
  }
  return token;
}

HANDLE openLogFile() {
  WCHAR path[MAX_PATH];
  const DWORD length = GetTempPathW(_countof(path), path);
  if (length == 0 || length >= _countof(path)) return INVALID_HANDLE_VALUE;
  std::wstring logPath(path, length);
  logPath += L"solstice-host.log";
  SECURITY_ATTRIBUTES attributes = {sizeof(attributes), nullptr, TRUE};
  return CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_ALWAYS, 0, nullptr);
}

bool runTerminationHelper(HANDLE consoleToken, DWORD pid) {
  std::wstring command = L"\"" + gModulePath + L"\" --terminate " + std::to_wstring(pid);
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  startup.lpDesktop = const_cast<LPWSTR>(L"winsta0\\default");
  PROCESS_INFORMATION process = {};
  if (!CreateProcessAsUserW(consoleToken, gModulePath.c_str(), command.data(), nullptr, nullptr, FALSE,
                            CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS, nullptr, nullptr,
                            &startup, &process)) {
    return false;
  }
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hProcess);
  CloseHandle(process.hThread);
  return code == 0;
}

int gracefulTermination(DWORD pid) {
  if (!AttachConsole(pid)) return static_cast<int>(GetLastError());
  SetConsoleCtrlHandler(nullptr, TRUE);
  if (!GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0)) return static_cast<int>(GetLastError());
  return 0;
}

VOID WINAPI serviceMain(DWORD, LPWSTR *argv) {
  if (argv && argv[0]) gServiceName = argv[0];
  gStatusHandle = RegisterServiceCtrlHandlerExW(gServiceName.c_str(), handlerEx, nullptr);
  if (!gStatusHandle) {
    ExitProcess(GetLastError());
    return;
  }
  gStatus.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
  gStatus.dwCheckPoint = 0;
  gStatus.dwCurrentState = SERVICE_START_PENDING;
  SetServiceStatus(gStatusHandle, &gStatus);

  gStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  gSessionChangeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  HANDLE logFile = openLogFile();
  if (!gStopEvent || !gSessionChangeEvent || logFile == INVALID_HANDLE_VALUE) {
    gStatus.dwWin32ExitCode = GetLastError();
    gStatus.dwCurrentState = SERVICE_STOPPED;
    SetServiceStatus(gStatusHandle, &gStatus);
    return;
  }

  STARTUPINFOEXW startup = {};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.lpDesktop = const_cast<LPWSTR>(L"winsta0\\default");
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = nullptr;
  startup.StartupInfo.hStdOutput = logFile;
  startup.StartupInfo.hStdError = logFile;
  startup.lpAttributeList = allocateAttributeList(2);
  if (!startup.lpAttributeList) {
    gStatus.dwWin32ExitCode = GetLastError();
    gStatus.dwCurrentState = SERVICE_STOPPED;
    SetServiceStatus(gStatusHandle, &gStatus);
    CloseHandle(logFile);
    CloseHandle(gStopEvent);
    CloseHandle(gSessionChangeEvent);
    return;
  }
  if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                 &logFile, sizeof(logFile), nullptr, nullptr)) {
    gStatus.dwWin32ExitCode = GetLastError();
    gStatus.dwCurrentState = SERVICE_STOPPED;
    SetServiceStatus(gStatusHandle, &gStatus);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    HeapFree(GetProcessHeap(), 0, startup.lpAttributeList);
    CloseHandle(logFile);
    CloseHandle(gStopEvent);
    CloseHandle(gSessionChangeEvent);
    return;
  }

  gStatus.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_PRESHUTDOWN | SERVICE_ACCEPT_SESSIONCHANGE;
  gStatus.dwCurrentState = SERVICE_RUNNING;
  SetServiceStatus(gStatusHandle, &gStatus);

  std::wstring command = L"\"" + gModulePath + L"\" --engine";
  while (WaitForSingleObject(gStopEvent, 3000) != WAIT_OBJECT_0) {
    DWORD sessionId = WTSGetActiveConsoleSessionId();
    if (sessionId == 0xFFFFFFFF) continue;
    HANDLE token = duplicateTokenForSession(sessionId);
    if (!token) continue;
    HANDLE job = createJobObjectForChild();
    if (!job) {
      CloseHandle(token);
      continue;
    }
    UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                              &job, sizeof(job), nullptr, nullptr);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessAsUserW(token, gModulePath.c_str(), command.data(), nullptr, nullptr, TRUE,
                              CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                              nullptr, nullptr, reinterpret_cast<LPSTARTUPINFOW>(&startup), &process)) {
      CloseHandle(token);
      CloseHandle(job);
      continue;
    }
    bool running = true;
    while (running) {
      const HANDLE waits[] = {gStopEvent, process.hProcess, gSessionChangeEvent};
      switch (WaitForMultipleObjects(_countof(waits), waits, FALSE, INFINITE)) {
      case WAIT_OBJECT_0 + 2:
        if (WTSGetActiveConsoleSessionId() == sessionId) continue;
        // The console session changed; restart below.
        [[fallthrough]];
      case WAIT_OBJECT_0:
        if (!runTerminationHelper(token, process.dwProcessId) ||
            WaitForSingleObject(process.hProcess, 20000) != WAIT_OBJECT_0) {
          TerminateProcess(process.hProcess, ERROR_PROCESS_ABORTED);
        }
        running = false;
        break;
      case WAIT_OBJECT_0 + 1: {
        DWORD exitCode = 0;
        if (GetExitCodeProcess(process.hProcess, &exitCode) && exitCode == ERROR_SHUTDOWN_IN_PROGRESS) {
          SetEvent(gStopEvent);
        }
        running = false;
        break;
      }
      default:
        running = false;
        break;
      }
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(token);
    CloseHandle(job);
  }
  CloseHandle(logFile);
  gStatus.dwCurrentState = SERVICE_STOPPED;
  SetServiceStatus(gStatusHandle, &gStatus);
}

bool fillModulePath() {
  WCHAR path[MAX_PATH];
  const DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
  if (length == 0 || length >= _countof(path)) return false;
  gModulePath = path;
  const size_t slash = gModulePath.find_last_of(L"\\/");
  if (slash != std::wstring::npos) {
    SetCurrentDirectoryW(gModulePath.substr(0, slash).c_str());
  }
  return true;
}

} // namespace

int main(int argc, char *argv[]) {
  if (!fillModulePath()) return 1;
  if (argc == 3 && std::strcmp(argv[1], "--terminate") == 0) {
    return gracefulTermination(static_cast<DWORD>(std::strtoul(argv[2], nullptr, 10)));
  }
  if (argc >= 2 && std::strcmp(argv[1], "--engine") == 0) {
    char *childArgs[] = {argv[0], nullptr};
    return sunshine_main(1, childArgs);
  }
  if (argc == 1) {
    static const SERVICE_TABLE_ENTRYW serviceTable[] = {
      {const_cast<LPWSTR>(L"SolsticeHost"), serviceMain},
      {nullptr, nullptr}
    };
    if (StartServiceCtrlDispatcherW(serviceTable)) return 0;
    if (GetLastError() != ERROR_FAILED_SERVICE_CONTROLLER_CONNECT) {
      return static_cast<int>(GetLastError());
    }
  }
  return sunshine_main(argc, argv);
}

#else

int main(int argc, char *argv[]) {
  return sunshine_main(argc, argv);
}

#endif
