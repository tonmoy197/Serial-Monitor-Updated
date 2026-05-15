// ═══════════════════════════════════════════════════════════════════
// SerialMonitor.h  —  Application class header
// This is the MFC application object — it's the entry point.
// YOU DO NOT NEED TO MODIFY THIS FILE.
//
// CSerialMonitorApp inherits from CWinApp (the MFC application class).
// It handles the WinMain entry point behind the scenes.
// ═══════════════════════════════════════════════════════════════════

#pragma once

#ifndef __AFXWIN_H__
    #error "include 'pch.h' before including this file for PCH"
#endif

#include "resource.h"  // main symbols

class CSerialMonitorApp : public CWinApp
{
public:
    CSerialMonitorApp();

    // Called by MFC framework at startup.
    // Creates and shows the dialog window.
    virtual BOOL InitInstance();

    DECLARE_MESSAGE_MAP()
};

extern CSerialMonitorApp theApp;  // The one global app object
