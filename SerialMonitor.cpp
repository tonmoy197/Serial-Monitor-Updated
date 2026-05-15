// ═══════════════════════════════════════════════════════════════════
// SerialMonitor.cpp  —  Application entry point
// YOU DO NOT NEED TO MODIFY THIS FILE.
//
// This is where MFC starts the application.
// InitInstance() creates the dialog window and shows it.
// When the dialog closes, the app exits.
// ═══════════════════════════════════════════════════════════════════

#include "pch.h"
#include "framework.h"
#include "SerialMonitor.h"
#include "SerialMonitorDlg.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

// The one global application instance
// MFC framework uses this object internally
CSerialMonitorApp theApp;

BEGIN_MESSAGE_MAP(CSerialMonitorApp, CWinApp)
END_MESSAGE_MAP()

CSerialMonitorApp::CSerialMonitorApp()
{
    // Nothing to initialize here
}

// ═══════════════════════════════════════════════════════════════════
// InitInstance
// MFC calls this instead of WinMain. This is the real entry point.
// For dialog-based apps: create dialog → show it → app exits when
// dialog is closed.
// ═══════════════════════════════════════════════════════════════════
BOOL CSerialMonitorApp::InitInstance()
{
    CWinApp::InitInstance();

    // Create the main dialog window
    CSerialMonitorDlg dlg;
    m_pMainWnd = &dlg;

    // DoModal() shows the dialog and blocks until user closes it.
    // Returns IDOK or IDCANCEL.
    dlg.DoModal();

    // Return FALSE so MFC knows not to start the message pump.
    // The dialog already ran its own message loop inside DoModal().
    return FALSE;
}
