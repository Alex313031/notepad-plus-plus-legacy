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

#include <commdlg.h>

#include <string>
#include <vector>

// Notepad++ Legacy: the file dialog Notepad++ had until v7.9.2, which is
// GetOpenFileName and GetSaveFileName, brought back for the Windows versions
// that have no IFileDialog (XP, Server 2003 and older) and for the "Use new
// style dialog" preference when it is unchecked.
//
// Upstream removed it in e7079d57c. It is not used directly: CustomFileDialog
// keeps the interface the rest of Notepad++ is written against and hands over
// to this class when the old dialog is the one to show. What is restored is
// what the dialog did, with the strings and containers of the current source
// in place of the fixed buffers it used to have.
class FileDialog
{
public:
	explicit FileDialog(HWND hwnd);

	FileDialog(const FileDialog&) = delete;
	FileDialog& operator=(const FileDialog&) = delete;

	void setTitle(const wchar_t* title);

	// One entry of the file type list. `exts` is a pattern list as the dialog
	// takes it, "*.c;*.cpp;*.h".
	void setExtFilter(const wchar_t* extText, const wchar_t* exts);
	void setDefExt(const wchar_t* ext);
	void setDefFileName(const wchar_t* fn);
	void setFolder(const wchar_t* folder);
	void setExtIndex(int extTypeIndex) { _extTypeIndex = extTypeIndex; }

	// Whether the dialog is given the hook that makes it the old style one:
	// centered over its owner, changing the extension of the file name with
	// the file type, and taking a path written with forward slashes.
	void setOldStyle(bool isOldStyle) { _isOldStyle = isOldStyle; }

	// An empty string, or an empty vector, means that the dialog was canceled.
	std::wstring doSaveDlg();
	std::wstring doOpenSingleFileDlg();
	std::vector<std::wstring> doOpenMultiFilesDlg();
	std::wstring pickFolder();

	// Whether any of the files chosen is read-only on disk.
	bool isReadOnly() const { return _hasReadonly; }

	// The control of the dialog that holds the file name.
	static const int _dialogFileBoxId;

protected:
	static UINT_PTR CALLBACK OFNHookProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
	BOOL run(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

private:
	struct Filter
	{
		std::wstring name;
		std::wstring exts;
	};

	bool show(bool isSave);
	std::wstring firstExtOf(size_t filterIndex) const;
	std::wstring addExt(HWND textCtrl, HWND typeCtrl) const;
	void noteReadOnly(const std::wstring& path);

	HWND _hwndOwner = nullptr;
	std::wstring _title;
	std::wstring _defExt;
	std::wstring _folder;
	std::wstring _filterBuffer;       // what OPENFILENAME::lpstrFilter points at
	std::vector<Filter> _filters;
	std::vector<wchar_t> _fileName;   // what OPENFILENAME::lpstrFile points at
	OPENFILENAMEW _ofn{};
	int _extTypeIndex = -1;
	bool _isOldStyle = false;
	bool _hasReadonly = false;

	static FileDialog* staticThis;
};
