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

// Notepad++ Legacy: see FileDialog.h for why this file is back.

#include "FileDialog.h"

#include <dlgs.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>

#include "Parameters.h"

using namespace std;

FileDialog* FileDialog::staticThis = nullptr;

// The file name is in a combo box since Windows 2000, and was in an edit
// control before it.
const int FileDialog::_dialogFileBoxId = cmb13;

namespace // anonymous
{
	// Room for many selected files: the open dialog answers with all of them
	// in one buffer.
	const size_t fileNameBufferLen = 32768;

	HWND hFileDlg = nullptr;
	WNDPROC oldProc = nullptr;
	wstring currentExt;

	// The position of the dot that starts the extension of `fn`, or npos when
	// its last component has none.
	size_t findExtPos(const wstring& fn)
	{
		const size_t dot = fn.find_last_of(L'.');
		if (dot == wstring::npos)
			return wstring::npos;
		const size_t separator = fn.find_last_of(L"\\/");
		if (separator != wstring::npos && separator > dot)
			return wstring::npos;
		return dot;
	}

	// `fn` with the extension `ext` (given without its dot). A file name that
	// has an extension already keeps it unless `forceReplaced`.
	wstring changeExt(const wstring& fn, const wstring& ext, bool forceReplaced = true)
	{
		if (ext.empty())
			return fn;

		wstring fnExt = fn;
		const size_t index = findExtPos(fnExt);
		if (index == wstring::npos)
		{
			fnExt += L'.';
			fnExt += ext;
		}
		else if (forceReplaced)
		{
			fnExt.erase(index);
			fnExt += L'.';
			fnExt += ext;
		}
		return fnExt;
	}

	void goToCenter(HWND hwnd)
	{
		RECT rc{};
		HWND hParent = ::GetParent(hwnd);
		::GetClientRect(hParent, &rc);

		// If window coordinates are all zero (ie, window is minimised), then show it first.
		if (rc.left == 0 && rc.right == 0 && rc.top == 0 && rc.bottom == 0)
		{
			::ShowWindow(hParent, SW_SHOWNORMAL);
			::GetClientRect(hParent, &rc);
		}

		POINT center{};
		center.x = rc.left + (rc.right - rc.left) / 2;
		center.y = rc.top + (rc.bottom - rc.top) / 2;
		::ClientToScreen(hParent, &center);

		RECT _rc{};
		::GetWindowRect(hwnd, &_rc);
		const int x = center.x - (_rc.right - _rc.left) / 2;
		const int y = center.y - (_rc.bottom - _rc.top) / 2;

		::SetWindowPos(hwnd, HWND_TOP, x, y, _rc.right - _rc.left, _rc.bottom - _rc.top, SWP_SHOWWINDOW);
	}

	wstring getWindowText(HWND hwnd)
	{
		wchar_t text[MAX_PATH]{};
		::GetWindowTextW(hwnd, text, MAX_PATH);
		return text;
	}

	LRESULT CALLBACK fileDlgProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
	{
		if (message == WM_COMMAND && wParam == IDOK)
		{
			HWND fnControl = ::GetDlgItem(hwnd, FileDialog::_dialogFileBoxId);
			const wstring fn = getWindowText(fnControl);

			// Check condition to have the compatibility of default behaviour
			if (!fn.empty() && !::PathIsDirectoryW(fn.c_str()) && !currentExt.empty())
			{
				const wstring fnExt = changeExt(fn, currentExt, false);
				::SetWindowTextW(fnControl, fnExt.c_str());
			}
		}
		return ::CallWindowProcW(oldProc, hwnd, message, wParam, lParam);
	}

	// Set a call back with the handle after init to set the path.
	int CALLBACK BrowseCallbackProc(HWND hwnd, UINT uMsg, LPARAM, LPARAM pData)
	{
		if (uMsg == BFFM_INITIALIZED && pData != 0)
			::SendMessageW(hwnd, BFFM_SETSELECTION, TRUE, pData);
		return 0;
	}

	// Puts the current directory back when it goes out of scope: the dialog
	// changes it as the user goes from folder to folder.
	class CurrentDirBackup
	{
	public:
		CurrentDirBackup()
		{
			::GetCurrentDirectoryW(MAX_PATH, _dir);
		}
		~CurrentDirBackup()
		{
			::SetCurrentDirectoryW(_dir);
		}
	private:
		wchar_t _dir[MAX_PATH]{};
	};
} // anonymous namespace

FileDialog::FileDialog(HWND hwnd) : _hwndOwner(hwnd), _fileName(fileNameBufferLen, L'\0')
{
	_ofn.lStructSize = sizeof(_ofn);
	_ofn.hwndOwner = hwnd;
	_ofn.hInstance = ::GetModuleHandleW(nullptr);
	_ofn.nFilterIndex = 1L;
	_ofn.lpstrFile = _fileName.data();
	_ofn.nMaxFile = static_cast<DWORD>(_fileName.size());
	_ofn.Flags = OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_LONGNAMES | OFN_HIDEREADONLY;
}

void FileDialog::setTitle(const wchar_t* title)
{
	_title = title ? title : L"";
}

void FileDialog::setExtFilter(const wchar_t* extText, const wchar_t* exts)
{
	_filters.push_back({ extText ? extText : L"", exts ? exts : L"" });
}

void FileDialog::setDefExt(const wchar_t* ext)
{
	_defExt = ext ? ext : L"";
}

void FileDialog::setDefFileName(const wchar_t* fn)
{
	if (fn)
		::lstrcpynW(_fileName.data(), fn, static_cast<int>(_fileName.size()));
}

void FileDialog::setFolder(const wchar_t* folder)
{
	_folder = folder ? folder : L"";
}

// The first extension of a file type, without its dot: "bat" for
// "*.bat;*.cmd;*.nt", and nothing for "*.*".
wstring FileDialog::firstExtOf(size_t filterIndex) const
{
	if (filterIndex >= _filters.size())
		return {};

	const wstring& exts = _filters[filterIndex].exts;
	const size_t begin = exts.find(L'.');
	if (begin == wstring::npos)
		return {};
	size_t end = exts.find(L';', begin);
	if (end == wstring::npos)
		end = exts.size();
	wstring ext = exts.substr(begin + 1, end - begin - 1);
	if (ext.find(L'*') != wstring::npos)
		return {};
	return ext;
}

// Gives the file name in the dialog the extension of the selected file type,
// and returns that extension.
wstring FileDialog::addExt(HWND textCtrl, HWND typeCtrl) const
{
	const LRESULT i = ::SendMessageW(typeCtrl, CB_GETCURSEL, 0, 0);
	const wstring ext = i < 0 ? wstring() : firstExtOf(static_cast<size_t>(i));

	const wstring fn = getWindowText(textCtrl);
	if (!fn.empty())
	{
		const wstring fnExt = changeExt(fn, ext);
		::SetWindowTextW(textCtrl, fnExt.c_str());
	}
	return ext;
}

void FileDialog::noteReadOnly(const wstring& path)
{
	const DWORD attributes = ::GetFileAttributesW(path.c_str());
	if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
		_hasReadonly = true;
}

bool FileDialog::show(bool isSave)
{
	// "c/c++ source file (*.c;*.cpp)\0*.c;*.cpp\0" for each file type, and one
	// more null after the last.
	_filterBuffer.clear();
	for (const Filter& filter : _filters)
	{
		_filterBuffer += filter.name;
		_filterBuffer += L" (";
		_filterBuffer += filter.exts;
		_filterBuffer += L")";
		_filterBuffer += L'\0';
		_filterBuffer += filter.exts;
		_filterBuffer += L'\0';
	}
	_filterBuffer += L'\0';
	_ofn.lpstrFilter = _filters.empty() ? nullptr : _filterBuffer.c_str();

	_ofn.lpstrTitle = _title.empty() ? nullptr : _title.c_str();
	_ofn.lpstrInitialDir = _folder.empty() ? nullptr : _folder.c_str();
	_ofn.lpstrDefExt = _defExt.empty() ? nullptr : _defExt.c_str();
	if (_extTypeIndex >= 0 && _extTypeIndex < static_cast<int>(_filters.size()))
		_ofn.nFilterIndex = static_cast<DWORD>(_extTypeIndex) + 1; // the file type list starts from 1
	else
		_extTypeIndex = -1;

	if (_isOldStyle)
	{
		_ofn.Flags |= OFN_ENABLEHOOK | OFN_NOVALIDATE;
		_ofn.lpfnHook = OFNHookProc;
		staticThis = this;
	}

	_hasReadonly = false;

	NppParameters& params = NppParameters::getInstance();
	NppGUI& nppGUI = params.getNppGUI();

	CurrentDirBackup backup;

	const BOOL res = isSave ? ::GetSaveFileNameW(&_ofn) : ::GetOpenFileNameW(&_ofn);

	if (nppGUI._openSaveDir == dir_last)
	{
		// The dialog leaves the current directory in the last folder it showed.
		wchar_t dir[MAX_PATH]{};
		::GetCurrentDirectoryW(MAX_PATH, dir);
		::lstrcpynW(nppGUI._lastUsedDir, dir, MAX_PATH);
		params.setWorkingDir(dir);
	}

	if (_isOldStyle)
	{
		staticThis = nullptr;
		hFileDlg = nullptr;
		oldProc = nullptr;
		currentExt.clear();
	}

	return res != FALSE;
}

wstring FileDialog::doOpenSingleFileDlg()
{
	_ofn.Flags |= OFN_FILEMUSTEXIST;

	if (!show(false))
		return {};

	wstring fn = _fileName.data();
	noteReadOnly(fn);
	return fn;
}

vector<wstring> FileDialog::doOpenMultiFilesDlg()
{
	_ofn.Flags |= OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_ENABLESIZING;

	vector<wstring> fileNames;
	if (!show(false))
		return fileNames;

	// One file comes back as its full path. Several come back as their
	// folder, then each name, every one null terminated and the list ended
	// by one more null.
	const wchar_t* first = _fileName.data();
	const wchar_t* pFn = first + ::lstrlenW(first) + 1;
	if (!*pFn)
	{
		fileNames.emplace_back(first);
	}
	else
	{
		wstring dir = first;
		if (!dir.empty() && dir.back() != L'\\')
			dir += L'\\';

		while (*pFn)
		{
			fileNames.push_back(dir + pFn);
			pFn += ::lstrlenW(pFn) + 1;
		}
	}

	for (const wstring& fn : fileNames)
		noteReadOnly(fn);
	return fileNames;
}

wstring FileDialog::doSaveDlg()
{
	_ofn.Flags |= OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_ENABLESIZING;

	if (!show(true))
		return {};
	return _fileName.data();
}

// The folder dialog Notepad++ had before b58a5cc22 made it IFileDialog's.
wstring FileDialog::pickFolder()
{
	wstring dirStr;

	// SHBrowseForFolder returns a PIDL. The memory for the PIDL is
	// allocated by the shell. Eventually, we will need to free this
	// memory, so we need to get a pointer to the shell malloc COM
	// object that will free the PIDL later on.
	LPMALLOC pShellMalloc = nullptr;
	if (::SHGetMalloc(&pShellMalloc) == NO_ERROR)
	{
		BROWSEINFOW info{};
		info.hwndOwner = _hwndOwner;
		wchar_t szDisplayName[MAX_PATH]{};
		info.pszDisplayName = szDisplayName;
		info.lpszTitle = _title.c_str();
		info.ulFlags = BIF_USENEWUI | BIF_NONEWFOLDERBUTTON;
		info.lpfn = BrowseCallbackProc;
		if (!_folder.empty())
			info.lParam = reinterpret_cast<LPARAM>(_folder.c_str());

		// pidl will be null if they cancel the browse dialog.
		LPITEMIDLIST pidl = ::SHBrowseForFolderW(&info);
		if (pidl)
		{
			wchar_t szDir[MAX_PATH]{};
			if (::SHGetPathFromIDListW(pidl, szDir))
				dirStr = szDir;
			pShellMalloc->Free(pidl);
		}
		pShellMalloc->Release();
	}
	return dirStr;
}

UINT_PTR CALLBACK FileDialog::OFNHookProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
		case WM_INITDIALOG:
		{
			NppParameters& nppParam = NppParameters::getInstance();
			const int index = nppParam.getFileSaveDlgFilterIndex();

			::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(staticThis));
			hFileDlg = ::GetParent(hWnd);
			goToCenter(hFileDlg);

			if (index != -1)
			{
				HWND typeControl = ::GetDlgItem(hFileDlg, cmb1);
				::SendMessageW(typeControl, CB_SETCURSEL, index, 0);
			}
			// Don't touch the following 3 lines, they are cursed !!!
			oldProc = reinterpret_cast<WNDPROC>(::GetWindowLongPtrW(hFileDlg, GWLP_WNDPROC));
			if (oldProc)
				::SetWindowLongPtrW(hFileDlg, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(fileDlgProc));

			return FALSE;
		}

		default:
		{
			FileDialog* pFileDialog = reinterpret_cast<FileDialog*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));
			if (!pFileDialog)
				return FALSE;
			return pFileDialog->run(hWnd, uMsg, wParam, lParam);
		}
	}
}

BOOL FileDialog::run(HWND hWnd, UINT uMsg, WPARAM, LPARAM lParam)
{
	if (uMsg != WM_NOTIFY)
		return FALSE;

	const LPNMHDR pNmhdr = reinterpret_cast<LPNMHDR>(lParam);
	switch (pNmhdr->code)
	{
		case CDN_INITDONE:
		{
			if (_extTypeIndex == -1)
				return TRUE;

			HWND fnControl = ::GetDlgItem(::GetParent(hWnd), _dialogFileBoxId);
			HWND typeControl = ::GetDlgItem(::GetParent(hWnd), cmb1);
			::SendMessageW(typeControl, CB_SETCURSEL, _extTypeIndex, 0);

			currentExt = addExt(fnControl, typeControl);
			return TRUE;
		}

		case CDN_TYPECHANGE:
		{
			HWND fnControl = ::GetDlgItem(::GetParent(hWnd), _dialogFileBoxId);
			HWND typeControl = ::GetDlgItem(::GetParent(hWnd), cmb1);
			currentExt = addExt(fnControl, typeControl);
			return TRUE;
		}

		case CDN_FILEOK:
		{
			HWND typeControl = ::GetDlgItem(::GetParent(hWnd), cmb1);
			const int index = static_cast<int>(::SendMessageW(typeControl, CB_GETCURSEL, 0, 0));
			NppParameters& nppParam = NppParameters::getInstance();
			nppParam.setFileSaveDlgFilterIndex(index);

			// change forward-slash to back-slash directory paths so dialog can interpret
			OPENFILENAMEW* ofn = reinterpret_cast<LPOFNOTIFYW>(lParam)->lpOFN;
			const wchar_t* fileName = ofn->lpstrFile;

			// note: this check is essential, because otherwise we could return True
			//       with a OFN_NOVALIDATE dialog, which leads to opening every file
			//       in the specified directory. Multi-select terminator is \0\0.
			if ((ofn->Flags & OFN_ALLOWMULTISELECT) &&
				(*(fileName + ::lstrlenW(fileName) + 1) != L'\0'))
				return FALSE;

			if (::PathIsDirectoryW(fileName))
			{
				// change to backslash, and insert trailing '\' to indicate directory
				hFileDlg = ::GetParent(hWnd);
				wstring filePath(fileName);
				std::replace(filePath.begin(), filePath.end(), L'/', L'\\');

				if (filePath.empty() || filePath.back() != L'\\')
					filePath += L'\\';

				// There are two or more double backslash, then change it to single
				// (after the two that start a network path)
				for (size_t pos = filePath.find(L"\\\\", 1); pos != wstring::npos; pos = filePath.find(L"\\\\", pos))
					filePath.erase(pos, 1);

				// change the dialog directory selection
				::SendMessageW(hFileDlg, CDM_SETCONTROLTEXT, edt1,
					reinterpret_cast<LPARAM>(filePath.c_str()));
				::PostMessageW(hFileDlg, WM_COMMAND, IDOK, 0);
				::SetWindowLongPtrW(hWnd, DWLP_MSGRESULT, 1);
			}
			return TRUE;
		}

		default:
			return FALSE;
	}
}
