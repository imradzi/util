#pragma once

#include <string>

/// Serial-port preparation shared by ppClient and ppSetup.
///
/// A pole display whose line speed is not what the device expects does not fail
/// - it prints garbage. On the field machines the workaround is to run
/// `mode COM2: 9600,n,8,1` once in a command prompt, after which the display is
/// readable again. Opening the port with boost::asio does not reliably leave the
/// driver in that state, so both programs apply the settings to the handle they
/// already have open:
///
///   baud, 8 data bits, no parity, 1 stop bit, binary mode, no flow control,
///   DTR and RTS asserted (many USB-serial VFDs stay silent without DTR)
///
/// and then read the settings back so the operator can be shown what the port is
/// actually running at, instead of guessing from a garbled screen.
///
/// When the driver rejects SetCommState the same settings are applied through
/// `mode COMx: <baud>,n,8,1` - the exact command the technicians run by hand -
/// at the baud rate requested by the caller, never a hardcoded 9600.
///
/// Everything here is standard C++ with Win32 behind #ifdef, so the device-name
/// rules can be unit-tested on any platform.
namespace SerialPortDcb {

/// What the port is actually set to after preparation.
struct Info {
    std::string device;       // "COM2" - as configured, without the \\.\ prefix
    std::string openName;     // "\\\\.\\COM2"
    int requestedBaud = 0;
    int actualBaud = 0;       // read back from the driver
    int byteSize = 0;
    int parity = -1;          // DCB parity value; 0 = none
    int stopBits = -1;        // DCB stop-bit value; 0 = one stop bit
    bool dtr = false;
    bool rts = false;
    bool valid = false;       // a read-back succeeded

    /// "COM2 9600 8N1 DTR/RTS on", or "COM2 (not configured)" when nothing was
    /// read back. Safe to show in a message box.
    std::string Describe() const;
};

/// "COM2", "com2:", "\\\\.\\COM2" - a Windows serial port. Anything else
/// (LPT2:, /dev/ttyUSB0, a printer queue name) is not touched by this module.
bool IsComDevice(const std::string& device);

/// "COM2" / "com2" / "com2:" -> "\\.\COM2". The \\.\ form is required for
/// COM10 and above, and harmless for the rest. Returns the input unchanged when
/// it is not a COM device.
std::string NormalizeComDevice(const std::string& device);

/// The bare name without the \\.\ prefix, for messages and config.xml.
std::string BaseComName(const std::string& device);

/// True for the line speeds the pole displays actually use. Prepare() also
/// accepts the generic 300..921600 range so an unusual device still works.
bool IsSupportedBaud(int baud);

#ifdef _WIN32
/// Applies baud/8N1/DTR/RTS to an open port handle and reads the result back.
/// `assertDtrRts` also raises DTR and RTS, which most VFDs need. Never throws.
bool ApplyToHandle(void* handle, int baud, bool assertDtrRts, Info& info,
                   std::string& error);

/// Short comm timeouts, so a read waiting for a display acknowledgement cannot
/// block the caller for the default 30 s.
bool SetShortTimeouts(void* handle, int readTimeoutMs, int writeTimeoutMs,
                      std::string& error);

/// Writes the whole buffer, reporting the Win32 error when it fails.
bool WriteAll(void* handle, const std::string& bytes, std::string& error);

/// Reads up to `maxBytes` of whatever the device sends. The wait is controlled
/// by SetShortTimeouts; used to report an acknowledgement byte (0x06) -
/// informational only, many display models send nothing at all.
std::string ReadReply(void* handle, size_t maxBytes, std::string& error);
#endif

/// Opens `device`, applies the settings and closes it again, so a machine is
/// prepared before the client ever starts. Falls back to
/// `mode COMx: <baud>,n,8,1` when SetCommState is rejected.
///
/// `info` receives the read-back settings; `method` receives "DCB" or "mode"
/// (or "none" on failure) so the UI can say what happened. On non-Windows
/// builds this returns false - the Linux path writes to /dev/* as a plain file
/// and never configured a line speed.
bool Prepare(const std::string& device, int baud, bool assertDtrRts, Info& info,
             std::string& error, std::string& method);

}  // namespace SerialPortDcb
