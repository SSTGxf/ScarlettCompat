// scarlett_verify.cpp — verification harness.
// The bar for this scaffolding (research brief §8): a loader + shimmed boot
// path for a synthetic guest title and a first d3d12_xs frame — NOT the title
// playable. This harness proves that bar per subsystem.
//
// Usage: scarlett_verify.exe <guest_pe_path> [timeout_ms]
// The parent process spawns itself as a child (--run) because a normal EXE
// entry point (mainCRTStartup) calls ExitProcess on return, and because a
// guest crash must not kill the harness: the child may die, the parent
// reports CRASH with the exit code. The child writes load_report.txt, the
// guest writes guest_report.txt; the parent reads both and prints the
// per-subsystem PASS/FAIL table.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <cstring>
#include <cwchar>
#include <set>
#include "pe_loader.h"

typedef bool (*ScLoadFn)(const wchar_t*, sc::LoadedPe*, char*, size_t);
typedef bool (*ScRunFn)(sc::LoadedPe*, DWORD*);
typedef void (*ScFreeFn)(sc::LoadedPe*);

// LoadedPe layout must match src/pe_loader.h (first fields only are read
// here via the report file; the struct itself is opaque to the harness).
static std::wstring ExeDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (!n || n >= MAX_PATH) return L"";
    std::wstring s(buf, n);
    size_t p = s.find_last_of(L"\\/");
    return p == std::wstring::npos ? L"." : s.substr(0, p);
}

static std::string ReadFileStr(const std::wstring& path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return "";
    std::string out;
    char tmp[4096];
    size_t n;
    constexpr size_t maxReport = 4 * 1024 * 1024;
    while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0) {
        if (n > maxReport - out.size()) { fclose(f); return ""; }
        out.append(tmp, n);
    }
    bool ok = !ferror(f);
    fclose(f);
    return ok ? out : std::string();
}

static bool WriteFileStr(const std::wstring& path, const std::string& data) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

static std::wstring JoinDir(const std::wstring& dir, const wchar_t* name) {
    return dir + L"\\" + name;
}

// A run must not consume a previous run's reports. All verifier parents
// in this Windows session serialize because guests use fixed report names.
struct RunLock {
    HANDLE handle = CreateMutexW(nullptr, FALSE, L"Local\\ScarlettCompat.VerifyReports.v1");
    bool held = false;
    bool Acquire() {
        if (!handle) return false;
        DWORD result = WaitForSingleObject(handle, 0);
        held = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
        return held;
    }
    ~RunLock() { if (held) ReleaseMutex(handle); if (handle) CloseHandle(handle); }
};

static bool RemoveOldReport(const std::wstring& path) {
    if (DeleteFileW(path.c_str())) return true;
    return GetLastError() == ERROR_FILE_NOT_FOUND;
}

// Strict stage records; detail text is diagnostic only.
static bool ReportPasses(const std::string& report) {
    if (report.empty() || report.back() != '\n') return false;
    std::set<std::string> stages;
    size_t pos = 0;
    while (pos < report.size()) {
        size_t end = report.find('\n', pos);
        std::string line = report.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == 0 || eq == std::string::npos) return false;
        std::string key = line.substr(0, eq);
        if (key.size() >= 7 && key.compare(key.size() - 7, 7, "_detail") == 0) continue;
        if (line.substr(eq + 1) != "PASS" || !stages.insert(key).second) return false;
    }
    return !stages.empty();
}

static bool ParseTimeout(const wchar_t* arg, DWORD& value) {
    if (!arg || !*arg) return false;
    unsigned long long n = 0;
    for (; *arg; ++arg) {
        if (*arg < L'0' || *arg > L'9') return false;
        n = n * 10 + (*arg - L'0');
        if (n >= INFINITE) return false;
    }
    if (!n) return false;
    value = static_cast<DWORD>(n);
    return true;
}

static int SelfTest() {
    DWORD timeout = 0;
    bool ok = ReportPasses("runtime=PASS\nruntime_detail=contains =FAIL\n")
        && ReportPasses("a=PASS\r\nb=PASS\r\n")
        && !ReportPasses("a=PASSING\n")
        && !ReportPasses("a_detail=PASS\n")
        && !ReportPasses("a=PASS\nb=FAIL\n")
        && !ReportPasses("a=PASS")
        && !ReportPasses("a=PASS\na=PASS\n")
        && !ReportPasses("")
        && ParseTimeout(L"60000", timeout) && timeout == 60000
        && !ParseTimeout(L"0", timeout) && !ParseTimeout(L"-1", timeout)
        && !ParseTimeout(L"4294967295", timeout) && !ParseTimeout(L"12x", timeout);
    printf("[verify] self-test: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

// ---- child mode: load + run the guest in-process ----
static int ChildRun(const wchar_t* guestPath, DWORD timeoutMs) {
    (void)timeoutMs;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    std::wstring dir = ExeDir();
    if (dir.empty()) return 0xE0000001;
    // Keep the loader report beside the harness, never in the game folder,
    // but honour an inherited SCARLETT_LOG_PATH so each boot can rotate the
    // log instead of appending to one cumulative file (boot #78: 970 runs,
    // 4.4 GB, filled F:).
    wchar_t inheritedLog[2] = {};
    if (GetEnvironmentVariableW(L"SCARLETT_LOG_PATH", inheritedLog, 2) == 0) {
        std::wstring logPath = JoinDir(dir, L"scarlett.log");
        SetEnvironmentVariableW(L"SCARLETT_LOG_PATH", logPath.c_str());
    }
    std::wstring layerPath = JoinDir(dir, L"ScarlettCompat.dll");
    HMODULE layer = LoadLibraryW(layerPath.c_str());
    if (!layer) {
        printf("[verify] FATAL: cannot load ScarlettCompat.dll (%lu)\n",
               GetLastError());
        return 0xE0000001;
    }
    auto scLoad = (ScLoadFn)GetProcAddress(layer, "ScLoadXboxPe");
    auto scRun = (ScRunFn)GetProcAddress(layer, "ScRunXboxPe");
    auto scFree = (ScFreeFn)GetProcAddress(layer, "ScFreeXboxPe");
    if (!scLoad || !scRun || !scFree) {
        printf("[verify] FATAL: layer exports missing\n");
        return 0xE0000001;
    }

    sc::LoadedPe pe{};
    char err[1024] = {};
    std::string report;
    bool ok = scLoad(guestPath, &pe, err, sizeof(err));
    if (!ok) {
        report = "loader=FAIL\nloader_detail=" + std::string(err) + "\n";
        WriteFileStr(JoinDir(dir, L"load_report.txt"), report);
        printf("[verify] LOAD FAIL: %s\n", err);
        return 0xE0000002;
    }
    report = "loader=PASS\n";
    if (!WriteFileStr(JoinDir(dir, L"load_report.txt"), report)) {
        scFree(&pe);
        return 0xE0000002;
    }
    printf("[verify] LOAD PASS\n");

    // Run the guest. Its entry point is a normal EXE entry: on return it
    // calls ExitProcess with the guest's exit code, so this process ends
    // here. A crash also ends this process with the exception code.
    DWORD exitCode = 0;
    bool ran = scRun(&pe, &exitCode);
    // Reached only if the entry returned without exiting the process
    // (e.g. a DLL guest). Report and exit with the guest's code.
    printf("[verify] RUN %s exit=0x%08x\n", ran ? "PASS" : "FAIL", exitCode);
    // Exit the disposable process; avoid unloading while guest workers may still run.
    return ran ? (int)exitCode : 0xE0000003;
}

// ---- parent mode: spawn child, wait, collect reports ----
static int ParentRun(const wchar_t* guestPath, DWORD timeoutMs) {
    std::wstring exePath;
    {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
        if (!n || n >= MAX_PATH) return 1;
        exePath.assign(buf, n);
    }
    std::wstring harnessDir = ExeDir();
    // Guest dir becomes the child cwd, so guest_report.txt lands next to
    // the guest.
    std::wstring guestDir = guestPath;
    size_t p = guestDir.find_last_of(L"\\/");
    if (p == std::wstring::npos) return 1;
    guestDir = guestDir.substr(0, p + 1);
    RunLock lock;
    if (!lock.Acquire()) {
        printf("[verify] FATAL: another verification is active or lock unavailable\n");
        return 1;
    }
    if (harnessDir.empty() ||
        !RemoveOldReport(JoinDir(harnessDir, L"scarlett_verify_report.txt")) ||
        !RemoveOldReport(JoinDir(harnessDir, L"load_report.txt")) ||
        !RemoveOldReport(JoinDir(guestDir, L"guest_report.txt"))) {
        printf("[verify] FATAL: cannot clear old reports (%lu)\n", GetLastError());
        return 1;
    }

    std::wstring cmd = L"\"" + exePath + L"\" --run \"" +
                       std::wstring(guestPath) + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exePath.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0,
                        nullptr, guestDir.c_str(), &si, &pi)) {
        printf("[verify] FATAL: CreateProcess failed (%lu)\n", GetLastError());
        return 1;
    }
    DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD childCode = 0;
    bool timedOut = wait == WAIT_TIMEOUT;
    bool completed = wait == WAIT_OBJECT_0;
    if (!completed) {
        if (!timedOut) printf("[verify] FATAL: wait failed (%lu)\n", GetLastError());
        if (!TerminateProcess(pi.hProcess, 0xE0000004))
            printf("[verify] terminate failed (%lu)\n", GetLastError());
        if (WaitForSingleObject(pi.hProcess, 5000) != WAIT_OBJECT_0)
            printf("[verify] WARNING: child termination not confirmed\n");
    }
    bool exitKnown = GetExitCodeProcess(pi.hProcess, &childCode) != FALSE;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::string loadRep =
        ReadFileStr(JoinDir(harnessDir, L"load_report.txt"));
    std::string guestRep =
        ReadFileStr(JoinDir(guestDir, L"guest_report.txt"));

    printf("\n===== ScarlettCompat verification =====\n");
    printf("guest:   %ls\n", guestPath);
    printf("child exit: 0x%08x%s\n", childCode,
           timedOut ? " (TIMEOUT)" : "");
    printf("--- loader ---\n%s",
           loadRep.empty() ? "loader=NO REPORT (child died during load)\n"
                           : loadRep.c_str());
    printf("--- guest subsystems ---\n%s",
           guestRep.empty()
               ? "guest=NO REPORT (guest died before writing results)\n"
               : guestRep.c_str());

    // Proof report (phase 4): if the guest wrote proof_* stages, surface
    // them as a dedicated block with a stage count. The verdict logic
    // below already counts these lines, so this is presentation only.
    int proofTotal = 0, proofPassed = 0;
    std::string proofBlock;
    {
        size_t pos = 0;
        while (pos < guestRep.size()) {
            size_t eol = guestRep.find('\n', pos);
            std::string line = guestRep.substr(
                pos, eol == std::string::npos ? eol : eol - pos);
            if (line.rfind("proof", 0) == 0) {
                proofBlock += line + "\n";
                if (line.rfind("proof_", 0) == 0 &&
                    line.find("_detail") == std::string::npos) {
                    proofTotal++;
                    if (line.find("=PASS") != std::string::npos)
                        proofPassed++;
                }
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
        }
    }
    if (!proofBlock.empty()) {
        printf("--- proof report ---\n%sproof stages: %d/%d pass\n",
               proofBlock.c_str(), proofPassed, proofTotal);
    }

    // ERA report (phase 5): same shape as the proof block, for lines
    // the ERA guest writes (era_<stage>). The verdict logic below
    // already counts these lines, so this is presentation only.
    int eraTotal = 0, eraPassed = 0;
    std::string eraBlock;
    {
        size_t pos = 0;
        while (pos < guestRep.size()) {
            size_t eol = guestRep.find('\n', pos);
            std::string line = guestRep.substr(
                pos, eol == std::string::npos ? eol : eol - pos);
            if (line.rfind("era", 0) == 0) {
                eraBlock += line + "\n";
                if (line.rfind("era_", 0) == 0 &&
                    line.find("_detail") == std::string::npos) {
                    eraTotal++;
                    if (line.find("=PASS") != std::string::npos)
                        eraPassed++;
                }
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
        }
    }
    if (!eraBlock.empty()) {
        printf("--- era report ---\n%sera stages: %d/%d pass\n",
               eraBlock.c_str(), eraPassed, eraTotal);
    }

    // Software-RT report: same shape as the proof block, for lines the
    // software-RT guest writes (srt_<stage>). Presentation only.
    int srtTotal = 0, srtPassed = 0;
    std::string srtBlock;
    {
        size_t pos = 0;
        while (pos < guestRep.size()) {
            size_t eol = guestRep.find('\n', pos);
            std::string line = guestRep.substr(
                pos, eol == std::string::npos ? eol : eol - pos);
            if (line.rfind("srt", 0) == 0) {
                srtBlock += line + "\n";
                if (line.rfind("srt_", 0) == 0 &&
                    line.find("_detail") == std::string::npos) {
                    srtTotal++;
                    if (line.find("=PASS") != std::string::npos)
                        srtPassed++;
                }
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
        }
    }
    if (!srtBlock.empty()) {
        // RT mode (item 8): the harness prints which mode this run
        // used, read from the environment the child inherited
        // (SCARLETT_RT_MODE; unset = software default).
        char rtMode[64] = {};
        DWORD n = GetEnvironmentVariableA("SCARLETT_RT_MODE", rtMode,
                                          sizeof(rtMode));
        if (n == 0) rtMode[0] = 0;
        printf("--- software-rt report (RT mode: %s) ---\n%ssrt stages: "
               "%d/%d pass\n",
               rtMode[0] ? rtMode : "(unset, default software)",
               srtBlock.c_str(), srtPassed, srtTotal);
    }

    // Optimization report: same shape as the software-RT block, for
    // lines the optimization guest writes (opt_<stage>). Presentation
    // only.
    int optTotal = 0, optPassed = 0;
    std::string optBlock;
    {
        size_t pos = 0;
        while (pos < guestRep.size()) {
            size_t eol = guestRep.find('\n', pos);
            std::string line = guestRep.substr(
                pos, eol == std::string::npos ? eol : eol - pos);
            if (line.rfind("opt", 0) == 0) {
                optBlock += line + "\n";
                if (line.rfind("opt_", 0) == 0 &&
                    line.find("_detail") == std::string::npos) {
                    optTotal++;
                    if (line.find("=PASS") != std::string::npos)
                        optPassed++;
                }
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
        }
    }
    if (!optBlock.empty()) {
        printf("--- optimization report ---\n%sopt stages: %d/%d pass\n",
               optBlock.c_str(), optPassed, optTotal);
    }

    // Fixed-timestep report: same shape as the optimization block, for
    // lines the physics guest writes (ft_<stage>). Presentation only.
    int ftTotal = 0, ftPassed = 0;
    std::string ftBlock;
    {
        size_t pos = 0;
        while (pos < guestRep.size()) {
            size_t eol = guestRep.find('\n', pos);
            std::string line = guestRep.substr(
                pos, eol == std::string::npos ? eol : eol - pos);
            if (line.rfind("ft", 0) == 0) {
                ftBlock += line + "\n";
                if (line.rfind("ft_", 0) == 0 &&
                    line.find("_detail") == std::string::npos) {
                    ftTotal++;
                    if (line.find("=PASS") != std::string::npos)
                        ftPassed++;
                }
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
        }
    }
    if (!ftBlock.empty()) {
        printf("--- fixed-timestep report ---\n%sft stages: %d/%d pass\n",
               ftBlock.c_str(), ftPassed, ftTotal);
    }

    // WinRT report: same shape as the fixed-timestep block, for lines
    // the WinRT guest writes (winrt_<stage>). Presentation only.
    int winrtTotal = 0, winrtPassed = 0;
    std::string winrtBlock;
    {
        size_t pos = 0;
        while (pos < guestRep.size()) {
            size_t eol = guestRep.find('\n', pos);
            std::string line = guestRep.substr(
                pos, eol == std::string::npos ? eol : eol - pos);
            if (line.rfind("winrt", 0) == 0) {
                winrtBlock += line + "\n";
                if (line.rfind("winrt_", 0) == 0 &&
                    line.find("_detail") == std::string::npos) {
                    winrtTotal++;
                    if (line.find("=PASS") != std::string::npos)
                        winrtPassed++;
                }
            }
            if (eol == std::string::npos) break;
            pos = eol + 1;
        }
    }
    if (!winrtBlock.empty()) {
        printf("--- winrt report ---\n%swinrt stages: %d/%d pass\n",
               winrtBlock.c_str(), winrtPassed, winrtTotal);
    }

    bool allPass = completed && exitKnown && childCode == 0 &&
                   loadRep == "loader=PASS\n" && ReportPasses(guestRep);
    printf("--- verdict: %s ---\n", allPass ? "ALL PASS" : "FAIL");
    printf("=======================================\n");

    std::string out = "child_exit=0x";
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%08x", childCode);
    out += tmp;
    out += timedOut ? " (TIMEOUT)\n" : "\n";
    out += loadRep;
    out += guestRep;
    out += std::string("verdict=") + (allPass ? "ALL PASS\n" : "FAIL\n");
    if (!WriteFileStr(JoinDir(harnessDir, L"scarlett_verify_report.txt"), out)) {
        printf("[verify] FATAL: cannot persist verification report\n");
        return 1;
    }
    return allPass ? 0 : 1;
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && wcscmp(argv[1], L"--self-test") == 0) return SelfTest();
    bool child = argc >= 2 && wcscmp(argv[1], L"--run") == 0;
    if ((child && argc != 3) || (!child && (argc < 2 || argc > 3))) {
        printf("usage: scarlett_verify.exe <guest_pe_path> [timeout_ms]\n");
        return 2;
    }
    DWORD timeout = 60000;
    if (!child && argc == 3 && !ParseTimeout(argv[2], timeout)) {
        printf("[verify] invalid timeout_ms (expected 1..4294967294)\n");
        return 2;
    }
    wchar_t guest[MAX_PATH] = {};
    DWORD length = GetFullPathNameW(argv[child ? 2 : 1], MAX_PATH, guest, nullptr);
    if (!length || length >= MAX_PATH) {
        printf("[verify] invalid or unsupported guest path\n");
        return 2;
    }
    DWORD attr = GetFileAttributesW(guest);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        printf("[verify] guest file not found\n");
        return 2;
    }
    return child ? ChildRun(guest, timeout) : ParentRun(guest, timeout);
}
