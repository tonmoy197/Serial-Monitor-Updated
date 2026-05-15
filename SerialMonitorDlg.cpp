// ═══════════════════════════════════════════════════════════════════
// SerialMonitorDlg.cpp
// Main logic for the Serial Port Monitor dialog application.
//
// ARCHITECTURE OVERVIEW:
//   UI Thread        ── handles all button clicks, controls
//   Reader Thread    ── only reads COM port bytes, never touches UI
//   PostMessage      ── the bridge: thread-safe one-way message passing
//
// DATA FLOW:
//   [COM Port] → ReadFile() → ReaderThread → PostMessage(WM_SERIAL_DATA)
//            → OnSerialData() on UI thread → m_listLog.AddString()
// ═══════════════════════════════════════════════════════════════════

#include "pch.h"
#include "SerialMonitor.h"
#include "SerialMonitorDlg.h"
#include "afxdialogex.h"

// Add a file-scope declaration for portPath (place this after the #include lines)
static CString portPath;


// ═══════════════════════════════════════════════════════════════════
// MESSAGE MAP
// This macro table is MFC's event routing system.
// Format: ON_BN_CLICKED(BUTTON_RESOURCE_ID, &Class::HandlerFunction)
//
// When user clicks IDC_BTN_CONNECT → MFC calls OnBtnConnect().
// ON_MESSAGE handles custom messages we define ourselves.
// ═══════════════════════════════════════════════════════════════════
BEGIN_MESSAGE_MAP(CSerialMonitorDlg, CDialogEx)
    ON_BN_CLICKED(IDC_BTN_CONNECT,    &CSerialMonitorDlg::OnBtnConnect)
    ON_BN_CLICKED(IDC_BTN_DISCONNECT, &CSerialMonitorDlg::OnBtnDisconnect)
    ON_BN_CLICKED(IDC_BTN_SEND,       &CSerialMonitorDlg::OnBtnSend)
    ON_BN_CLICKED(IDC_BTN_SAVE,       &CSerialMonitorDlg::OnBtnSave)
    ON_MESSAGE(WM_SERIAL_DATA,        &CSerialMonitorDlg::OnSerialData)
END_MESSAGE_MAP()


// ═══════════════════════════════════════════════════════════════════
// CONSTRUCTOR
// Initializes all member variables to safe defaults BEFORE
// the window is created. Critical: handle must be INVALID,
// thread pointer must be nullptr, flag must be false.
// ═══════════════════════════════════════════════════════════════════
CSerialMonitorDlg::CSerialMonitorDlg(CWnd* pParent)
    : CDialogEx(IDD, pParent)
    , m_hSerial(INVALID_HANDLE_VALUE)   // Port not open
    , m_pReaderThread(nullptr)           // No thread running
    , m_bRunning(false)                  // Thread stop flag = off
{
    // Nothing else needed — all other members (CComboBox, etc.)
    // initialize themselves via their own default constructors.
}


// ═══════════════════════════════════════════════════════════════════
// DESTRUCTOR
// Called when dialog is destroyed (user closes window).
// Always clean up resources here as a safety net.
// ═══════════════════════════════════════════════════════════════════
CSerialMonitorDlg::~CSerialMonitorDlg()
{
    CloseSerialPort();  // Shuts down thread + closes handle
}


// ═══════════════════════════════════════════════════════════════════
// DoDataExchange
// MFC calls this automatically to "bind" C++ variables to controls.
//
// DDX_Control(pDX, RESOURCE_ID, member_variable)
//   → After this: m_comboPort IS the combo box with IDC_COMBO_PORT.
//   → You don't need GetDlgItem() to work with controls anymore.
//
// This runs BEFORE OnInitDialog, so controls are ready by the time
// OnInitDialog runs.
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);                           // Always call base first
    DDX_Control(pDX, IDC_COMBO_PORT,    m_comboPort);        // Port dropdown
    DDX_Control(pDX, IDC_COMBO_BAUD,    m_comboBaud);        // Baud dropdown
    DDX_Control(pDX, IDC_COMBO_PARITY,  m_comboParity);      // Parity dropdown
    DDX_Control(pDX, IDC_LIST_LOG,      m_listLog);          // Log list box
    DDX_Control(pDX, IDC_EDIT_SEND,     m_editSend);         // Send text box
    DDX_Control(pDX, IDC_STATIC_STATUS, m_staticStatus);     // Status label
}


// ═══════════════════════════════════════════════════════════════════
// OnInitDialog
// Called ONCE when dialog window is first shown.
// Populate dropdowns with valid options and set initial UI state.
// Return TRUE to let Windows set keyboard focus automatically.
// ═══════════════════════════════════════════════════════════════════
BOOL CSerialMonitorDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();  // Let base class do its initialization

    // ── Populate COM Port dropdown ────────────────────────
    // COM1–COM20 covers virtually all real and virtual serial ports.
    for (int i = 1; i <= 20; i++) {
        CString port;
        port.Format(L"COM%d", i);   // L prefix = wide string literal
        m_comboPort.AddString(port);
    }
    m_comboPort.SetCurSel(0);       // Default selection: COM1

    // ── Populate Baud Rate dropdown ───────────────────────
    // These are the standard baud rates recognized by virtually
    // all serial devices. 115200 is the most common modern rate.
    const wchar_t* bauds[] = {
        L"9600", L"19200", L"38400", L"57600", L"115200"
    };
    for (auto b : bauds)
        m_comboBaud.AddString(b);
    m_comboBaud.SetCurSel(4);       // Default: 115200 (index 4)

    // ── Populate Parity dropdown ──────────────────────────
    // Parity is an error-detection bit added to each byte.
    // "None" = no parity bit (most common for modern devices).
    m_comboParity.AddString(L"None");
    m_comboParity.AddString(L"Odd");
    m_comboParity.AddString(L"Even");
    m_comboParity.SetCurSel(0);     // Default: None

    // ── Set initial button states ─────────────────────────
    // Cannot Disconnect or Send until we're connected.
    // Using GetDlgItem() here because we need the raw HWND.
    GetDlgItem(IDC_BTN_DISCONNECT)->EnableWindow(FALSE);
    GetDlgItem(IDC_BTN_SEND)->EnableWindow(FALSE);

    UpdateStatus(L"Status: Disconnected");


    return TRUE;  // TRUE = Windows manages focus automatically
}


// ═══════════════════════════════════════════════════════════════════
// OpenSerialPort
// Win32 treats serial ports as files — we open them with CreateFile().
//
// FILE_FLAG_OVERLAPPED is essential for our multi-threaded design:
//   WITHOUT it: ReadFile blocks until data arrives (can't stop thread)
//   WITH it:    ReadFile returns immediately; we use events to wait
//
// DCB (Device Control Block) = the struct that holds all port config:
//   baud rate, byte size, parity, stop bits.
// ═══════════════════════════════════════════════════════════════════
bool CSerialMonitorDlg::OpenSerialPort(const CString& port,
                                        DWORD baud,
                                        BYTE parity)
{
    // COM ports above COM9 REQUIRE the \\.\ prefix.
    // COM1–COM9 work without it but the prefix always works.
    // The double backslashes in code = single backslash in string:
    //   L"\\\\.\\" → actual string: \\.\
    
    portPath = L"\\\\.\\" + port;  // e.g. "\\.\COM10"

    m_hSerial = CreateFile(
        (LPCWSTR)portPath,                       // Port path string
        GENERIC_READ | GENERIC_WRITE,   // Need both read and write
        0,                              // 0 = exclusive access (no sharing)
        nullptr,                        // Default security descriptor
        OPEN_EXISTING,                  // Port must already exist in system
        FILE_FLAG_OVERLAPPED,           // ASYNC I/O — critical for threading
        nullptr                         // No template file
    );

    // CreateFile returns INVALID_HANDLE_VALUE on failure.
    // Common causes: port in use by another app, port doesn't exist.
    if (m_hSerial == INVALID_HANDLE_VALUE) {
        LogMessage(L"[ERROR] Cannot open " + port +
                   L". Check: port exists? Another app using it?");
        return false;
    }

    // ── Configure port settings via DCB ──────────────────
    DCB dcb = { 0 };
    dcb.DCBlength = sizeof(DCB);   // Must set this first!

    // GetCommState reads the port's CURRENT settings into dcb.
    // We then modify only what we need and write it back.
    // This preserves any hardware-specific defaults.
    if (!GetCommState(m_hSerial, &dcb)) {
        LogMessage(L"[ERROR] GetCommState failed.");
        CloseHandle(m_hSerial);
        m_hSerial = INVALID_HANDLE_VALUE;
        return false;
    }

    dcb.BaudRate = baud;        // e.g. CBR_115200 or raw 115200
    dcb.ByteSize = 8;           // 8 data bits — standard "8N1" format
    dcb.Parity   = parity;      // NOPARITY=0, ODDPARITY=1, EVENPARITY=2
    dcb.StopBits = ONESTOPBIT;  // 1 stop bit — standard

    if (!SetCommState(m_hSerial, &dcb)) {
        LogMessage(L"[ERROR] SetCommState failed. "
                   L"Hardware may not support these settings.");
        CloseHandle(m_hSerial);
        m_hSerial = INVALID_HANDLE_VALUE;
        return false;
    }

    // ── Configure read timeouts ───────────────────────────
    // COMMTIMEOUTS tells ReadFile how long to wait for data.
    //
    // ReadIntervalTimeout = MAXDWORD with both Totals = 0:
    //   → Return IMMEDIATELY with whatever bytes are in the buffer.
    //   → If no bytes, return 0 bytes. Never block.
    //   → This makes our OVERLAPPED I/O pattern work correctly.
    COMMTIMEOUTS timeouts = { 0 };
    timeouts.ReadIntervalTimeout        = MAXDWORD;  // Return immediately
    timeouts.ReadTotalTimeoutConstant   = 0;
    timeouts.ReadTotalTimeoutMultiplier = 0;
    SetCommTimeouts(m_hSerial, &timeouts);

    return true;    // Port is open and configured
}


// ═══════════════════════════════════════════════════════════════════
// CloseSerialPort
// Shutdown sequence — ORDER MATTERS:
//   1. Set stop flag first (so thread starts exiting its loop)
//   2. CancelIo() to unblock any pending ReadFile in the thread
//   3. CloseHandle() to release the port to the OS
//   4. Wait for thread to finish (prevents use-after-free)
//
// If you close the handle BEFORE cancelling I/O, the thread may
// access a dangling handle and crash.
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::CloseSerialPort()
{
    // Step 1: Signal thread to exit its while loop
    m_bRunning = false;

    if (m_hSerial != INVALID_HANDLE_VALUE) {
        // Step 2: Cancel any blocked ReadFile — this unblocks
        // the WaitForSingleObject call in the reader thread.
        CancelIo(m_hSerial);

        // Step 3: Release the port handle back to Windows
        CloseHandle(m_hSerial);
        m_hSerial = INVALID_HANDLE_VALUE;
    }

    if (m_pReaderThread) {
        // Step 4: Wait up to 2000ms for thread to exit cleanly.
        // m_hThread = the underlying Win32 HANDLE for this CWinThread.
        // WAIT_TIMEOUT means thread is stuck — shouldn't happen normally.
        WaitForSingleObject(m_pReaderThread->m_hThread, 2000);
        m_pReaderThread = nullptr;
    }
}


// ═══════════════════════════════════════════════════════════════════
// LogMessage  ← THE CORE THREAD-SAFETY MECHANISM
//
// ╔══════════════════════════════════════════════════════════════╗
// ║  RULE: NEVER call m_listLog.AddString() from ReaderThread!  ║
// ║  MFC controls are NOT thread-safe. Doing so causes:         ║
// ║  - Race conditions  - Silent data corruption  - Crashes     ║
// ╚══════════════════════════════════════════════════════════════╝
//
// SOLUTION: Allocate a CString on the HEAP, post its address
// via PostMessage to the UI thread's message queue.
// The UI thread receives it in OnSerialData() and safely calls
// AddString() there.
//
// WHY HEAP? Stack memory is destroyed when this function returns.
// The UI thread might not process the message until later.
// Heap memory persists until WE delete it (in OnSerialData).
//
// WHY PostMessage NOT SendMessage?
//   SendMessage = synchronous, blocks caller until handler returns
//   PostMessage = asynchronous, puts message in queue and returns
//   PostMessage is safe from any thread; SendMessage can deadlock.
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::LogMessage(const CString& msg)
{
    CString* pMsg = new CString(msg);               // Allocate on heap
    PostMessage(WM_SERIAL_DATA, (WPARAM)pMsg, 0);   // Cast pointer to WPARAM
    // UI thread will receive this message and delete pMsg
}


// ═══════════════════════════════════════════════════════════════════
// UpdateStatus
// Simple wrapper to set the status bar text.
// Only call from UI thread.
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::UpdateStatus(const CString& status)
{
    m_staticStatus.SetWindowText(status);
}


// ═══════════════════════════════════════════════════════════════════
// OnSerialData
// This handler runs on the UI THREAD in response to PostMessage.
// It is completely safe to call any MFC control method here.
//
// wParam = pointer to heap-allocated CString (from LogMessage)
// We own this memory — we MUST delete it to avoid a memory leak.
// ═══════════════════════════════════════════════════════════════════
LRESULT CSerialMonitorDlg::OnSerialData(WPARAM wParam, LPARAM lParam)
{
    CString* pMsg = reinterpret_cast<CString*>(wParam);
    if (pMsg) {
        m_listLog.AddString(*pMsg);             // Dereference ptr to get CString

        // Auto-scroll: always show the newest entry at the bottom.
        // GetCount() = total items; SetTopIndex() sets the first
        // visible item, so (count-1) scrolls to show last item.
        int count = m_listLog.GetCount();
        m_listLog.SetTopIndex(count - 1);

        delete pMsg;    // FREE the heap memory we allocated in LogMessage
    }
    return 0;   // Return 0 = message handled
}


// ═══════════════════════════════════════════════════════════════════
// OnBtnConnect
// Called when user clicks the Connect button.
// Sequence: Read UI → Open port → Start thread → Update UI
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::OnBtnConnect()
{
    // ── Read current UI selections ────────────────────────
    CString port, baudStr, parityStr;
    m_comboPort.GetWindowText(port);        // e.g. "COM5"
    m_comboBaud.GetWindowText(baudStr);     // e.g. "115200"
    m_comboParity.GetWindowText(parityStr); // e.g. "None"

    // Convert baud rate string to integer
    // _wtoi = wide-char string to int (Unicode version of atoi)
    DWORD baud = (DWORD)_wtoi(baudStr);

    // Map parity string to Win32 DCB constants
    BYTE parity = NOPARITY;                 // Win32 constant = 0
    if (parityStr == L"Odd")  parity = ODDPARITY;   // = 1
    if (parityStr == L"Even") parity = EVENPARITY;  // = 2

    // ── Attempt to open the port ──────────────────────────
    if (!OpenSerialPort(port, baud, parity))
        return;  // OpenSerialPort already logged the error

    // ── Log connection info ───────────────────────────────
    LogMessage(L"[INFO] Connected to " + port +
               L" at " + baudStr + L" baud.");
    UpdateStatus(L"Status: Connected — " + port);

    // ── Start background reader thread ────────────────────
    // AfxBeginThread(function, parameter) creates a new CWinThread
    // and starts it. The thread function receives pParam = this.
    // The thread runs ReaderThread() in parallel with the UI.
    m_bRunning = true;          // Set flag BEFORE starting thread
    m_pReaderThread = AfxBeginThread(ReaderThread, this);

    // ── Update button states ──────────────────────────────
    GetDlgItem(IDC_BTN_CONNECT)->EnableWindow(FALSE);       // Gray out Connect
    GetDlgItem(IDC_BTN_DISCONNECT)->EnableWindow(TRUE);     // Enable Disconnect
    GetDlgItem(IDC_BTN_SEND)->EnableWindow(TRUE);           // Enable Send
}


// ═══════════════════════════════════════════════════════════════════
// OnBtnDisconnect
// Reverse of connect: shut down port, reset UI.
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::OnBtnDisconnect()
{
    CloseSerialPort();
    UpdateStatus(L"Status: Disconnected");
    LogMessage(L"[INFO] Disconnected.");

    GetDlgItem(IDC_BTN_CONNECT)->EnableWindow(TRUE);
    GetDlgItem(IDC_BTN_DISCONNECT)->EnableWindow(FALSE);
    GetDlgItem(IDC_BTN_SEND)->EnableWindow(FALSE);
}


// ═══════════════════════════════════════════════════════════════════
// OnBtnSend
// Reads the text input, converts it to ANSI bytes, and writes
// to the COM port using WriteFile (same API as writing to a file).
//
// WHY CStringA (not CString)?
//   CString = wide chars (16-bit Unicode, Windows default)
//   Serial ports operate on raw bytes (8-bit)
//   CStringA = narrow ANSI string = raw bytes ready to transmit
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::OnBtnSend()
{
    if (m_hSerial == INVALID_HANDLE_VALUE) return;  // Not connected

    CString text;
    m_editSend.GetWindowText(text);
    if (text.IsEmpty()) return;     // Nothing to send

    // Convert wide Unicode → narrow ANSI bytes for serial transmission
    CStringA narrow(text);
    narrow += "\r\n";   // Append CR+LF so receiver knows where message ends

    DWORD written = 0;
    WriteFile(
        m_hSerial,              // The open port handle
        narrow.GetString(),     // Pointer to raw byte data
        narrow.GetLength(),     // Number of bytes to write
        &written,               // Output: how many bytes actually sent
        nullptr                 // nullptr = synchronous write (simpler)
    );

    LogMessage(L"[SENT] " + text);
    m_editSend.SetWindowText(L"");  // Clear input box after send
}


// ═══════════════════════════════════════════════════════════════════
// OnBtnSave
// Iterates through every item in the list box and writes to a file
// chosen by the standard Windows Save dialog.
// ═══════════════════════════════════════════════════════════════════
void CSerialMonitorDlg::OnBtnSave()
{
    // CFileDialog wraps the standard Windows "Save As" dialog.
    // FALSE = Save dialog (TRUE would be Open dialog).
    CFileDialog dlg(
        FALSE,                  // Save dialog
        L"txt",                 // Default file extension
        L"serial_log.txt",      // Default filename
        OFN_OVERWRITEPROMPT,    // Warn before overwriting
        L"Text Files (*.txt)|*.txt||"   // Filter string
    );

    if (dlg.DoModal() != IDOK) return;  // User hit Cancel

    // Open the chosen file for writing.
    // modeCreate = create new / truncate existing
    // modeWrite  = write-only access
    // typeText   = write in text mode (handles newlines)
    CStdioFile file;
    if (!file.Open(dlg.GetPathName(),
        CFile::modeCreate | CFile::modeWrite | CFile::typeText))
    {
        AfxMessageBox(L"Could not create the file.");
        return;
    }

    // Iterate every item in the log list box
    int count = m_listLog.GetCount();
    for (int i = 0; i < count; i++) {
        CString line;
        m_listLog.GetText(i, line);         // Fetch item text by index
        file.WriteString(line + L"\n");     // Write + newline
    }

    file.Close();
    AfxMessageBox(L"Log saved to:\n" + dlg.GetPathName());
}


// ═══════════════════════════════════════════════════════════════════
// ReaderThread  ← MOST COMPLEX AND MOST IMPORTANT FUNCTION
//
// This runs ENTIRELY on a separate thread, parallel to UI.
// It loops until m_bRunning is false or port is closed.
//
// WIN32 ASYNC I/O PATTERN:
//   1. Open handle with FILE_FLAG_OVERLAPPED
//   2. Create an Event (hEvent) — a synchronization primitive
//   3. Put event handle in OVERLAPPED struct
//   4. Call ReadFile() → it returns immediately (doesn't block)
//   5. If no data yet → ReadFile returns FALSE + ERROR_IO_PENDING
//   6. WaitForSingleObject(hEvent, 100ms) → blocks for up to 100ms
//   7. If event fires → data arrived → GetOverlappedResult() gets it
//   8. If timeout → no data yet → loop back, check m_bRunning
//
// The 100ms timeout is the key to responsive shutdown:
//   When user clicks Disconnect → m_bRunning=false
//   Thread checks it every 100ms → exits cleanly
// ═══════════════════════════════════════════════════════════════════
UINT CSerialMonitorDlg::ReaderThread(LPVOID pParam)
{
    // Recover 'this' pointer from the pParam we passed in OnBtnConnect.
    // static_cast is safer than C-style cast — checked at compile time.
    CSerialMonitorDlg* pDlg = static_cast<CSerialMonitorDlg*>(pParam);

    char  buffer[256];      // Raw byte buffer (serial data is bytes, not wchar)
    DWORD bytesRead = 0;

    // ── Create OVERLAPPED struct ──────────────────────────
    // Required when handle was opened with FILE_FLAG_OVERLAPPED.
    // hEvent is a Win32 Event object — a binary signal (set/not set).
    // ReadFile will SET this event when I/O completes.
    OVERLAPPED ov = { 0 };
    ov.hEvent = CreateEvent(
        nullptr,    // Default security
        TRUE,       // Manual-reset: stays signalled until we call ResetEvent()
        FALSE,      // Initial state: NOT signalled
        nullptr     // Anonymous (no name needed)
    );

    if (!ov.hEvent) {
        pDlg->LogMessage(L"[ERROR] Failed to create I/O event.");
        return 1;
    }

    // ══════════════════════════════════════════════════════
    // MAIN READ LOOP
    // Continues as long as m_bRunning is true AND port is open.
    // ══════════════════════════════════════════════════════
    while (pDlg->m_bRunning &&
           pDlg->m_hSerial != INVALID_HANDLE_VALUE)
    {
        ZeroMemory(buffer, sizeof(buffer));  // Clear buffer each iteration
        bytesRead = 0;

        // ReadFile with OVERLAPPED handle:
        //   → Returns TRUE immediately if data was already in buffer
        //   → Returns FALSE with ERROR_IO_PENDING if no data yet
        //   → Returns FALSE with other error on port failure
        BOOL result = ReadFile(
            pDlg->m_hSerial,
            buffer,
            sizeof(buffer) - 1,     // -1 to always have room for '\0'
            &bytesRead,
            &ov                     // Pass OVERLAPPED struct for async I/O
        );

        if (!result)
        {
            DWORD err = GetLastError();

            if (err == ERROR_IO_PENDING)
            {
                // ── Normal: no data yet ───────────────────
                // Block for up to 100ms waiting for the I/O event.
                // WAIT_OBJECT_0 = event was signalled (data arrived)
                // WAIT_TIMEOUT  = 100ms passed, no data
                DWORD wait = WaitForSingleObject(ov.hEvent, 100);

                if (wait == WAIT_OBJECT_0)
                {
                    // Data arrived! Get the actual byte count.
                    // FALSE = don't wait again (already signalled)
                    GetOverlappedResult(
                        pDlg->m_hSerial,
                        &ov,
                        &bytesRead,
                        FALSE
                    );
                    // Fall through to process bytesRead below
                }
                else
                {
                    // Timeout — no data in 100ms.
                    // Loop back and check m_bRunning.
                    // This is how Disconnect remains responsive!
                    ResetEvent(ov.hEvent);
                    continue;   // Skip to next loop iteration
                }
            }
            else
            {
                // ── Real I/O error ────────────────────────
                // Port was closed, USB device unplugged, etc.
                pDlg->LogMessage(L"[ERROR] Port read error. "
                                  L"Disconnecting.");
                break;  // Exit the while loop
            }
        }

        // ── Process received bytes ────────────────────────
        if (bytesRead > 0)
        {
            buffer[bytesRead] = '\0';           // Null-terminate the byte array

            // CString(char*) converts ANSI bytes → Unicode for display
            CString received(buffer);
            received.TrimRight(L"\r\n");        // Remove trailing CR and LF

            if (!received.IsEmpty())
            {
                // ╔═══════════════════════════════════════════╗
                // ║  NEVER call m_listLog.AddString() here!  ║
                // ║  We're on the READER thread.             ║
                // ║  LogMessage() does the safe handoff.     ║
                // ╚═══════════════════════════════════════════╝
                pDlg->LogMessage(L"[RECV] " + received);
            }
        }

        ResetEvent(ov.hEvent);  // Manual reset: clear event for next ReadFile
    }
    // ══════════════════════════════════════════════════════
    // END OF MAIN LOOP
    // ══════════════════════════════════════════════════════

    CloseHandle(ov.hEvent);     // Release the event handle resource
    return 0;                   // Thread exits cleanly — return code 0
}
