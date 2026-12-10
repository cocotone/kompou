// A minimal Windows service used by the samples and the install/uninstall round trip.
// It reports SERVICE_RUNNING and exits when the service control manager asks it to stop.
// Run from a console (not by the SCM), it prints its arguments and exits, so it can also
// serve as the "program" behind the sample file association.
#include <windows.h>

#include <cstdio>

namespace {

SERVICE_STATUS_HANDLE g_status = nullptr;
HANDLE g_stop = nullptr;
wchar_t g_name[] = L"KompouSampleService";

void report(DWORD state) {
    SERVICE_STATUS st{};
    st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    st.dwCurrentState = state;
    st.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    st.dwWaitHint = 3000;
    SetServiceStatus(g_status, &st);
}

DWORD WINAPI handler(DWORD control, DWORD, LPVOID, LPVOID) {
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        report(SERVICE_STOP_PENDING);
        SetEvent(g_stop);
    }
    return NO_ERROR;
}

void WINAPI serviceMain(DWORD, LPWSTR*) {
    g_status = RegisterServiceCtrlHandlerExW(g_name, handler, nullptr);
    if (!g_status) return;
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    report(SERVICE_RUNNING);
    WaitForSingleObject(g_stop, INFINITE);
    report(SERVICE_STOPPED);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SERVICE_TABLE_ENTRYW table[] = {{g_name, serviceMain}, {nullptr, nullptr}};
    if (StartServiceCtrlDispatcherW(table)) return 0;
    // Not started by the SCM: behave like a tiny console program.
    wprintf(L"Kompou sample program");
    for (int i = 1; i < argc; ++i) wprintf(L" [%ls]", argv[i]);
    wprintf(L"\n");
    return 0;
}
