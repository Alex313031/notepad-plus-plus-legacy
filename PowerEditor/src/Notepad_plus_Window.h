// This file is part of Notepad++ project
// Copyright (C)2021 Don HO <don.h@free.fr>

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// at your option any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.


#pragma once

#include <windows.h>

#include <string>

#include "Notepad_plus.h"
#include "Parameters.h"
#include "Window.h"
#include "dpiManagerV2.h"
#include "resource.h"

inline constexpr int splitterSize = 8;

class Notepad_plus_Window : public Window
{
public:
	void init(HINSTANCE hInst, HWND parent, const wchar_t* cmdLine, CmdLineParams* cmdLineParams);

	bool isDlgsMsg(MSG *msg) const;

	HACCEL getAccTable() const {
		return _notepad_plus_plus_core.getAccTable();
	}

	bool emergency(const wchar_t* emergencySavedDir) {
		return _notepad_plus_plus_core.emergency(emergencySavedDir);
	}

	bool isPrelaunch() const {
		return _isPrelaunch;
	}

	void setIsPrelaunch(bool val) {
		_isPrelaunch = val;
	}

	std::wstring getPluginListVerStr() const {
		return _notepad_plus_plus_core.getPluginListVerStr();
	}

	void destroy() override {
		if (_hIconAbsent)
			::DestroyIcon(_hIconAbsent);
		::DestroyWindow(_hSelf);
	}

	static const wchar_t * getClassName() {
		return _className;
	}

	HICON getAbsentIcoHandle() const {
		return _hIconAbsent;
	}

	static HWND gNppHWND;	//static handle to Notepad++ window, NULL if non-existent

	void setStartupBgColor(COLORREF BgColor);

	static void loadTrayIcon(HINSTANCE hinst, HICON* icon) {
		DPIManagerV2::loadIcon(hinst, MAKEINTRESOURCE(IDI_M30ICON), ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON), icon);
	}

	// Notepad++ Legacy: AddClipboardFormatListener and RemoveClipboardFormatListener are in
	// Windows Vista and later. They are looked up and not called directly, so that Windows XP
	// can load the program. There the window joins the chain of clipboard viewers instead,
	// which is how a window was told of clipboard changes before Vista: it is sent
	// WM_DRAWCLIPBOARD where a listener is sent WM_CLIPBOARDUPDATE, and has to pass that
	// message on to the next viewer in the chain and keep track of which window that is.
	typedef BOOL (WINAPI *CLIPBOARDFORMATLISTENERFUNC)(HWND hwnd);
	static CLIPBOARDFORMATLISTENERFUNC getClipboardListenerFunc(const char* name) {
		HMODULE hUser32 = ::GetModuleHandleW(L"user32.dll");
		return hUser32 ? reinterpret_cast<CLIPBOARDFORMATLISTENERFUNC>(reinterpret_cast<void*>(::GetProcAddress(hUser32, name))) : nullptr;
	}

	bool addClipboardListener() {
		if (!_isClipboardListener)
		{
			CLIPBOARDFORMATLISTENERFUNC addListener = getClipboardListenerFunc("AddClipboardFormatListener");
			if (addListener)
			{
				_isClipboardListener = addListener(_hSelf);
			}
			else
			{
				// SetClipboardViewer returns the next viewer, which is NULL when there is none
				// and also when it fails; only the last error tells the two apart.
				// It sends WM_DRAWCLIPBOARD to this window before it returns.
				::SetLastError(ERROR_SUCCESS);
				_hwndNextClipboardViewer = ::SetClipboardViewer(_hSelf);
				_isClipboardViewer = (_hwndNextClipboardViewer != nullptr || ::GetLastError() == ERROR_SUCCESS);
				_isClipboardListener = _isClipboardViewer;
			}
#ifndef NDEBUG
			if (!_isClipboardListener)
			{
				std::wstring msg = L"AddClipboardFormatListener failed!\n\nErrorCode: ";
				msg += std::to_wstring(::GetLastError());
				::MessageBoxW(_hSelf, msg.c_str(), L"Notepad_plus_Window::addClipboardListener", MB_OK | MB_APPLMODAL | MB_ICONWARNING);
			}
#endif
		}
		return _isClipboardListener;
	}

	void removeClipboardListener() {
		if (_isClipboardListener)
		{
			_isClipboardListener = false;

			if (_isClipboardViewer)
			{
				_isClipboardViewer = false;
				::ChangeClipboardChain(_hSelf, _hwndNextClipboardViewer);
				_hwndNextClipboardViewer = nullptr;
				return;
			}

			CLIPBOARDFORMATLISTENERFUNC removeListener = getClipboardListenerFunc("RemoveClipboardFormatListener");
			if (!removeListener)
				return;
#ifdef NDEBUG
			removeListener(_hSelf);
#else
			BOOL bRemoved = removeListener(_hSelf);
			if (!bRemoved)
			{
				std::wstring msg = L"RemoveClipboardFormatListener failed!\n\nErrorCode: ";
				msg += std::to_wstring(::GetLastError());
				::MessageBoxW(_hSelf, msg.c_str(), L"Notepad_plus_Window::removeClipboardListener", MB_OK | MB_APPLMODAL | MB_ICONWARNING);
			}
#endif
		}
	}

	// Notepad++ Legacy: the two messages of the clipboard viewer chain, for the window that
	// joined it in addClipboardListener(). Each returns whether this window is in the chain.
	bool passToNextClipboardViewer(UINT message, WPARAM wParam, LPARAM lParam) const {
		if (!_isClipboardViewer)
			return false;

		if (_hwndNextClipboardViewer)
			::SendMessage(_hwndNextClipboardViewer, message, wParam, lParam);
		return true;
	}

	bool clipboardViewerChainChanged(UINT message, WPARAM wParam, LPARAM lParam) {
		if (!_isClipboardViewer)
			return false;

		// wParam is the window leaving the chain, lParam the one that came after it
		if (_hwndNextClipboardViewer == reinterpret_cast<HWND>(wParam))
			_hwndNextClipboardViewer = reinterpret_cast<HWND>(lParam);
		else if (_hwndNextClipboardViewer)
			::SendMessage(_hwndNextClipboardViewer, message, wParam, lParam);
		return true;
	}

private:
	Notepad_plus _notepad_plus_plus_core;
	static LRESULT CALLBACK Notepad_plus_Proc(HWND hwnd, UINT Message, WPARAM wParam, LPARAM lParam);
	LRESULT runProc(HWND hwnd, UINT Message, WPARAM wParam, LPARAM lParam);

	static constexpr wchar_t _className[32] = L"Notepad++";
	bool _isPrelaunch = false;
	bool _disablePluginsManager = false;

	QuoteParams _quoteParams; // keep the availability of quote parameters for thread using
	std::wstring _userQuote; // keep the availability of this string for thread using

	HICON _hIconAbsent = nullptr;

	bool _isClipboardListener = false;

	// Notepad++ Legacy: set where the window is a clipboard viewer and not a clipboard listener
	bool _isClipboardViewer = false;
	HWND _hwndNextClipboardViewer = nullptr;

	using Window::init;
};
