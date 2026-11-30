#include "serialportdcb.h"

#include <algorithm>
#include <cctype>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace SerialPortDcb {
namespace {

std::string Trim(const std::string& value) {
    size_t first = 0;
    size_t last = value.size();
    while (first < last && std::isspace(static_cast<unsigned char>(value[first]))) ++first;
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1]))) --last;
    return value.substr(first, last - first);
}

std::string ToUpperAscii(std::string value) {
    for (auto& ch : value) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    return value;
}

constexpr const char* kDevicePrefix = "\\\\.\\";

char ParityLetter(int parity) {
    switch (parity) {
        case 1: return 'O';
        case 2: return 'E';
        case 3: return 'M';
        case 4: return 'S';
        default: return 'N';
    }
}

std::string StopBitsText(int stopBits) {
    switch (stopBits) {
        case 1: return "1.5";
        case 2: return "2";
        default: return "1";
    }
}

#ifdef _WIN32

std::string Win32ErrorMessage(DWORD code) {
    wchar_t* message = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&message), 0, nullptr);
    std::string result;
    if (length && message) {
        std::wstring wide(message, length);
        while (!wide.empty() && (wide.back() == L'\r' || wide.back() == L'\n' || wide.back() == L' '))
            wide.pop_back();
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                             static_cast<int>(wide.size()), nullptr, 0, nullptr,
                                             nullptr);
        if (bytes > 0) {
            result.resize(static_cast<size_t>(bytes));
            WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                                result.data(), bytes, nullptr, nullptr);
        }
    }
    if (result.empty()) result = "Win32 error " + std::to_string(code);
    if (message) LocalFree(message);
    return result;
}

std::wstring ToWide(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return std::wstring();
    std::wstring wide(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(),
                        length);
    return wide;
}

HANDLE OpenPort(const std::string& device, DWORD shareMode, DWORD& errorCode) {
    const std::string name = NormalizeComDevice(device);
    const std::wstring wide = ToWide(name);
    HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, shareMode, nullptr,
                                OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) errorCode = GetLastError();
    return handle;
}

// Reads the driver's current settings into `info` without changing anything.
bool ReadState(HANDLE handle, Info& info, std::string& error) {
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(handle, &dcb)) {
        error = "GetCommState failed: " + Win32ErrorMessage(GetLastError());
        return false;
    }
    info.actualBaud = static_cast<int>(dcb.BaudRate);
    info.byteSize = dcb.ByteSize;
    info.parity = dcb.Parity;
    info.stopBits = dcb.StopBits;
    info.dtr = dcb.fDtrControl == DTR_CONTROL_ENABLE;
    info.rts = dcb.fRtsControl == RTS_CONTROL_ENABLE;
    info.valid = true;
    return true;
}

// The exact command the technicians type by hand. Note the baud rate is the one
// the caller asked for, so a display that runs at 2400 gets 2400 rather than a
// hardcoded 9600.
bool RunModeCommand(const std::string& device, int baud, std::string& error) {
    const std::string base = BaseComName(device);
    const std::wstring command = L"cmd.exe /c mode " + ToWide(base) + L": " +
                                 std::to_wstring(baud) + L",n,8,1";
    std::wstring mutableCommand = command;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        error = "cannot run 'mode " + base + ":' - " + Win32ErrorMessage(GetLastError());
        return false;
    }
    WaitForSingleObject(process.hProcess, 5000);
    DWORD exitCode = static_cast<DWORD>(-1);
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (exitCode != 0) {
        error = "'mode " + base + ": " + std::to_string(baud) + ",n,8,1' failed (exit " +
                std::to_string(exitCode) + ")";
        return false;
    }
    return true;
}

#endif  // _WIN32

}  // namespace

std::string Info::Describe() const {
    if (!valid) return device.empty() ? std::string("no port") : device + " (not configured)";
    std::string text = device;
    text += ' ';
    text += std::to_string(actualBaud);
    text += ' ';
    text += std::to_string(byteSize);
    text += ParityLetter(parity);
    text += StopBitsText(stopBits);
    text += dtr && rts ? " DTR/RTS on" : (dtr ? " DTR on" : (rts ? " RTS on" : " DTR/RTS off"));
    return text;
}

bool IsComDevice(const std::string& device) {
    std::string name = Trim(device);
    if (name.size() >= 4 && name.compare(0, 4, kDevicePrefix) == 0) name = name.substr(4);
    // "COM2:" is how the DOS-style name is usually typed.
    if (!name.empty() && name.back() == ':') name.pop_back();
    if (name.size() <= 3) return false;
    const std::string upper = ToUpperAscii(name.substr(0, 3));
    if (upper != "COM") return false;
    // The digit requirement keeps a model name such as "Compaq LaserJet" from
    // being mistaken for COM1.
    for (size_t i = 3; i < name.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(name[i])) == 0) return false;
    }
    return true;
}

std::string BaseComName(const std::string& device) {
    std::string name = Trim(device);
    if (name.size() >= 4 && name.compare(0, 4, kDevicePrefix) == 0) name = name.substr(4);
    if (!name.empty() && name.back() == ':') name.pop_back();
    const std::string upper = ToUpperAscii(name);
    if (upper.compare(0, 3, "COM") == 0) return "COM" + name.substr(3);
    return name;
}

std::string NormalizeComDevice(const std::string& device) {
    if (!IsComDevice(device)) return device;
    return std::string(kDevicePrefix) + BaseComName(device);
}

bool IsSupportedBaud(int baud) {
    switch (baud) {
        case 1200:
        case 2400:
        case 4800:
        case 9600:
        case 14400:
        case 19200:
        case 38400:
        case 57600:
        case 115200:
        case 230400:
            return true;
        default:
            return false;
    }
}

#ifdef _WIN32

bool ApplyToHandle(void* handle, int baud, bool assertDtrRts, Info& info, std::string& error) {
    error.clear();
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        error = "no port handle";
        return false;
    }
    if (baud < 300 || baud > 921600) {
        error = "baud rate " + std::to_string(baud) + " is out of range";
        return false;
    }
    HANDLE port = static_cast<HANDLE>(handle);

    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(port, &dcb)) {
        error = "GetCommState failed: " + Win32ErrorMessage(GetLastError());
        return false;
    }

    dcb.BaudRate = static_cast<DWORD>(baud);
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fErrorChar = FALSE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;
    dcb.XonChar = 0x11;
    dcb.XoffChar = 0x13;
    if (assertDtrRts) {
        // Most USB-serial VFDs stay dark until DTR is raised.
        dcb.fDtrControl = DTR_CONTROL_ENABLE;
        dcb.fRtsControl = RTS_CONTROL_ENABLE;
    }

    if (!SetCommState(port, &dcb)) {
        error = "SetCommState failed: " + Win32ErrorMessage(GetLastError());
        return false;
    }

    SetupComm(port, 4096, 4096);
    PurgeComm(port, PURGE_RXCLEAR | PURGE_TXCLEAR);

    info.requestedBaud = baud;
    std::string readError;
    if (!ReadState(port, info, readError)) {
        // The settings are in place; only the report is missing.
        error = readError;
        return true;
    }
    if (info.actualBaud != baud) {
        error = "the driver kept " + std::to_string(info.actualBaud) + " baud instead of " +
                std::to_string(baud);
        return false;
    }
    return true;
}

bool SetShortTimeouts(void* handle, int readTimeoutMs, int writeTimeoutMs, std::string& error) {
    error.clear();
    COMMTIMEOUTS timeouts{};
    timeouts.ReadIntervalTimeout = MAXDWORD;
    timeouts.ReadTotalTimeoutMultiplier = 0;
    timeouts.ReadTotalTimeoutConstant = static_cast<DWORD>(readTimeoutMs < 0 ? 0 : readTimeoutMs);
    timeouts.WriteTotalTimeoutMultiplier = 0;
    timeouts.WriteTotalTimeoutConstant = static_cast<DWORD>(writeTimeoutMs < 0 ? 0 : writeTimeoutMs);
    if (!SetCommTimeouts(static_cast<HANDLE>(handle), &timeouts)) {
        error = "SetCommTimeouts failed: " + Win32ErrorMessage(GetLastError());
        return false;
    }
    return true;
}

bool WriteAll(void* handle, const std::string& bytes, std::string& error) {
    error.clear();
    if (bytes.empty()) return true;
    HANDLE port = static_cast<HANDLE>(handle);
    size_t written = 0;
    while (written < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - written, 4096));
        DWORD sent = 0;
        if (!WriteFile(port, bytes.data() + written, chunk, &sent, nullptr)) {
            error = "WriteFile failed: " + Win32ErrorMessage(GetLastError());
            return false;
        }
        if (sent == 0) {
            error = "the port accepted no bytes";
            return false;
        }
        written += sent;
    }
    return true;
}

std::string ReadReply(void* handle, size_t maxBytes, std::string& error) {
    error.clear();
    HANDLE port = static_cast<HANDLE>(handle);
    std::string reply;
    // A single ReadFile is enough: the total-timeout constant set by
    // SetShortTimeouts makes it return as soon as anything arrives, or empty
    // after the timeout.
    std::string buffer(maxBytes == 0 ? static_cast<size_t>(32) : maxBytes, '\0');
    DWORD read = 0;
    if (!ReadFile(port, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) {
        const DWORD code = GetLastError();
        if (code != ERROR_OPERATION_ABORTED) {
            error = "ReadFile failed: " + Win32ErrorMessage(code);
        }
        return reply;
    }
    reply.assign(buffer.data(), read);
    return reply;
}

#endif  // _WIN32

bool Prepare(const std::string& device, int baud, bool assertDtrRts, Info& info,
             std::string& error, std::string& method) {
    error.clear();
    method = "none";
    info = Info{};
    if (!IsComDevice(device)) {
        error = "'" + device + "' is not a COM port";
        return false;
    }
    info.device = BaseComName(device);
    info.openName = NormalizeComDevice(device);
    info.requestedBaud = baud;
    if (baud < 300 || baud > 921600) {
        error = "baud rate " + std::to_string(baud) + " is out of range";
        return false;
    }

#ifdef _WIN32
    DWORD openError = 0;
    HANDLE port = OpenPort(device, 0, openError);
    if (port == INVALID_HANDLE_VALUE) {
        error = "cannot open " + info.device + ": " + Win32ErrorMessage(openError);
        if (openError == ERROR_ACCESS_DENIED) {
            error += " - the port is in use by another program";
        }
        return false;
    }

    std::string dcbError;
    if (ApplyToHandle(port, baud, assertDtrRts, info, dcbError)) {
        CloseHandle(port);
        method = "DCB";
        return true;
    }
    CloseHandle(port);

    // The driver rejected the settings. Apply them the way the field engineers
    // do, then read the result back.
    std::string modeError;
    if (!RunModeCommand(device, baud, modeError)) {
        error = dcbError.empty() ? modeError : dcbError + "; " + modeError;
        return false;
    }

    port = OpenPort(device, 0, openError);
    if (port == INVALID_HANDLE_VALUE) {
        error = "cannot reopen " + info.device + " after 'mode': " + Win32ErrorMessage(openError);
        return false;
    }
    std::string readError;
    const bool read = ReadState(port, info, readError);
    CloseHandle(port);
    if (!read) {
        error = readError;
        return false;
    }
    if (info.actualBaud != baud) {
        error = "'mode' left the port at " + std::to_string(info.actualBaud) + " baud instead of " +
                std::to_string(baud);
        return false;
    }
    method = "mode";
    return true;
#else
    // Linux writes to /dev/* as a plain file (SerialPort) and never set a line
    // speed; there is nothing to prepare here.
    error = "COM port preparation is Windows-only";
    return false;
#endif
}

}  // namespace SerialPortDcb
