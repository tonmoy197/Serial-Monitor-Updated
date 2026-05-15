#pragma once
#include <afxwin.h>

// ═══════════════════════════════════════════════════════════
// CUSTOM WINDOWS MESSAGE
// WM_USER = base value (0x0400) for app-defined messages.
// We add 1 to create our own unique message ID.
// This message is sent from the reader thread → UI thread.
// ═══════════════════════════════════════════════════════════
#define WM_SERIAL_DATA (WM_USER + 1)

class CSerialMonitorDlg : public CDialogEx
{
// ─── Construction ────────────────────────────────────────
public:
    CSerialMonitorDlg(CWnd* pParent = nullptr);
    ~CSerialMonitorDlg();

    // IDD = resource ID that links this class to the dialog
    // you designed in the resource editor (.rc file).
    enum { IDD = IDD_SERIALMONITOR_DIALOG };

// ─── MFC Overrides ───────────────────────────────────────
protected:
    // DoDataExchange: MFC calls this to bind C++ member
    // variables to actual on-screen controls.
    // DDX = Dialog Data Exchange.
    virtual void DoDataExchange(CDataExchange* pDX);

    // OnInitDialog: called ONCE when window first appears.
    // Used to populate dropdowns, set initial button states.
    virtual BOOL OnInitDialog();

    // MFC message map macro — maps events to handler functions.
    DECLARE_MESSAGE_MAP()

// ─── UI Control Variables ────────────────────────────────
// Each variable is bound to a control via DDX_Control() in
// DoDataExchange. After that, the variable IS the control.
public:
    CComboBox   m_comboPort;        // COM1–COM20 dropdown
    CComboBox   m_comboBaud;        // 9600–115200 dropdown
    CComboBox   m_comboParity;      // None/Odd/Even dropdown
    CListBox    m_listLog;          // Scrolling log display
    CEdit       m_editSend;         // Text input to transmit
    CStatic     m_staticStatus;     // Status bar at bottom

// ─── Serial Port State ───────────────────────────────────
    HANDLE      m_hSerial;          // Win32 handle to open COM port.
                                    // == INVALID_HANDLE_VALUE when closed.

// ─── Threading ───────────────────────────────────────────
    CWinThread* m_pReaderThread;    // Background thread that reads COM port.
    volatile bool m_bRunning;       // Stop flag for the reader thread loop.
                                    // 'volatile' = always read from RAM,
                                    // never cache in a CPU register.
                                    // Without this, thread may never see
                                    // the updated value from the UI thread.

// ─── Methods ─────────────────────────────────────────────
    // Opens the COM port with given settings.
    // Returns true on success, false + log message on failure.
    bool OpenSerialPort(const CString& port, DWORD baud, BYTE parity);

    // Cleanly shuts down: stop thread → cancel I/O → close handle.
    void CloseSerialPort();

    // Thread-safe log function.
    // DO NOT call m_listLog.AddString() directly from the reader thread!
    // This function allocates a heap CString and posts it to the UI thread.
    void LogMessage(const CString& msg);

    // Updates the status bar text (UI thread only).
    void UpdateStatus(const CString& status);

// ─── Button Click Handlers ───────────────────────────────
// afx_msg = MFC keyword marking a message-handler function.
// Each is registered in BEGIN_MESSAGE_MAP in the .cpp file.
    afx_msg void OnBtnConnect();
    afx_msg void OnBtnDisconnect();
    afx_msg void OnBtnSend();
    afx_msg void OnBtnSave();

    // Handler for our custom WM_SERIAL_DATA message.
    // Runs on UI thread — safe to touch controls here.
    // wParam = pointer to heap-allocated CString from reader thread.
    afx_msg LRESULT OnSerialData(WPARAM wParam, LPARAM lParam);

// ─── Static Thread Function ──────────────────────────────
    // MUST be static! Non-static members have a hidden 'this'
    // pointer that Win32 AfxBeginThread cannot pass automatically.
    // We manually pass 'this' as pParam and cast it back inside.
    static UINT ReaderThread(LPVOID pParam);
};
