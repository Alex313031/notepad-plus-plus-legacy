// Scintilla source code edit control
/** @file LegacyWin.h
 ** Stand-ins for Win32 functions that are missing on Windows NT 4.
 ** Each one finds the real function at run time and uses it when present,
 ** so behaviour is unchanged on Windows 2000 and later. When it is absent a
 ** fallback is used instead of the process failing to load.
 ** Requires windows.h and WinTypes.h to be included first.
 **/
// The License.txt file describes the conditions under which this software may be distributed.

#ifndef LEGACYWIN_H
#define LEGACYWIN_H

namespace Scintilla::Internal::Legacy {

template<typename T>
inline T User32Function(LPCSTR name) noexcept {
	return DLLFunction<T>(::GetModuleHandleW(L"user32.dll"), name);
}

// Multiple monitor functions: Windows 98 / 2000.
// Without them there is a single monitor, identified by a made up handle.

inline HMONITOR PrimaryMonitor() noexcept {
	// Same value as used by multimon.h
	return reinterpret_cast<HMONITOR>(static_cast<UINT_PTR>(0x12340042));
}

inline HMONITOR MonitorFromWindow(HWND hWnd, DWORD flags) noexcept {
	using Sig = HMONITOR(WINAPI *)(HWND, DWORD);
	static const Sig fn = User32Function<Sig>("MonitorFromWindow");
	return fn ? fn(hWnd, flags) : PrimaryMonitor();
}

inline HMONITOR MonitorFromRect(const RECT *rc, DWORD flags) noexcept {
	using Sig = HMONITOR(WINAPI *)(LPCRECT, DWORD);
	static const Sig fn = User32Function<Sig>("MonitorFromRect");
	return fn ? fn(rc, flags) : PrimaryMonitor();
}

inline HMONITOR MonitorFromPoint(POINT pt, DWORD flags) noexcept {
	using Sig = HMONITOR(WINAPI *)(POINT, DWORD);
	static const Sig fn = User32Function<Sig>("MonitorFromPoint");
	return fn ? fn(pt, flags) : PrimaryMonitor();
}

// Named differently to GetMonitorInfo as that is a macro
inline BOOL MonitorInfo(HMONITOR hMonitor, MONITORINFO *mi) noexcept {
	using Sig = BOOL(WINAPI *)(HMONITOR, LPMONITORINFO);
	static const Sig fn = User32Function<Sig>("GetMonitorInfoW");
	if (fn) {
		return fn(hMonitor, mi);
	}
	if (!mi || (hMonitor != PrimaryMonitor())) {
		return FALSE;
	}
	mi->rcMonitor = { 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };
	if (!::SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi->rcWork, 0)) {
		mi->rcWork = mi->rcMonitor;
	}
	mi->dwFlags = MONITORINFOF_PRIMARY;
	return TRUE;
}

// GetAncestor(GA_ROOT): Windows 98 / NT 4 SP4.
// Without it, walk up the chain of parent windows.

inline HWND RootWindow(HWND hWnd) noexcept {
	using Sig = HWND(WINAPI *)(HWND, UINT);
	static const Sig fn = User32Function<Sig>("GetAncestor");
	if (fn) {
		return fn(hWnd, GA_ROOT);
	}
	HWND hRoot = hWnd;
	while (hRoot && (::GetWindowLongPtr(hRoot, GWL_STYLE) & WS_CHILD)) {
		const HWND hParent = ::GetParent(hRoot);
		if (!hParent) {
			break;
		}
		hRoot = hParent;
	}
	return hRoot;
}

// NotifyWinEvent: Windows 98 / 2000.
// Only assistive technology listens so it can be skipped when absent.

inline void NotifyWinEvent(DWORD event, HWND hWnd, LONG idObject, LONG idChild) noexcept {
	using Sig = void(WINAPI *)(DWORD, HWND, LONG, LONG);
	static const Sig fn = User32Function<Sig>("NotifyWinEvent");
	if (fn) {
		fn(event, hWnd, idObject, idChild);
	}
}

// GdiAlphaBlend: Windows 2000.
// Without it, blend in software. This only handles what SurfaceGDI needs:
// the source is a whole 32 bits per pixel DIB section with premultiplied
// alpha that is drawn unscaled.

inline bool AlphaBlendSoftware(HDC hdcDest, int xDest, int yDest, int width, int height, HDC hdcSrc) noexcept {
	DIBSECTION dsSrc {};
	const HGDIOBJ hbmSrc = ::GetCurrentObject(hdcSrc, OBJ_BITMAP);
	if (!hbmSrc || (::GetObject(hbmSrc, sizeof(dsSrc), &dsSrc) != sizeof(dsSrc))) {
		return false;
	}
	if (!dsSrc.dsBm.bmBits || (dsSrc.dsBm.bmBitsPixel != 32) ||
		(dsSrc.dsBm.bmWidth != width) || (dsSrc.dsBm.bmHeight != height) ||
		(width <= 0) || (height <= 0)) {
		return false;
	}

	// Copy of the destination area with the same layout as the source so
	// pixels in the two buffers match up one to one.
	BITMAPINFO bmi {};
	bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
	bmi.bmiHeader.biWidth = width;
	bmi.bmiHeader.biHeight = dsSrc.dsBmih.biHeight;
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 32;
	bmi.bmiHeader.biCompression = BI_RGB;
	void *bitsDest = nullptr;
	const HDC hdcMem = ::CreateCompatibleDC(hdcDest);
	if (!hdcMem) {
		return false;
	}
	const HBITMAP hbmDest = ::CreateDIBSection(hdcMem, &bmi, DIB_RGB_COLORS, &bitsDest, {}, 0);
	bool drawn = false;
	if (hbmDest && bitsDest) {
		const HGDIOBJ hbmOld = ::SelectObject(hdcMem, hbmDest);
		if (::BitBlt(hdcMem, 0, 0, width, height, hdcDest, xDest, yDest, SRCCOPY)) {
			::GdiFlush();
			const unsigned char *src = static_cast<const unsigned char *>(dsSrc.dsBm.bmBits);
			unsigned char *dest = static_cast<unsigned char *>(bitsDest);
			const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
			for (size_t i = 0; i < pixels; i++, src += 4, dest += 4) {
				// Source is premultiplied: result = source + destination * (1 - alpha)
				const unsigned int remaining = 255U - src[3];
				for (int channel = 0; channel < 3; channel++) {
					const unsigned int blended = src[channel] + (dest[channel] * remaining + 127U) / 255U;
					dest[channel] = static_cast<unsigned char>(blended > 255U ? 255U : blended);
				}
			}
			drawn = ::BitBlt(hdcDest, xDest, yDest, width, height, hdcMem, 0, 0, SRCCOPY) != 0;
		}
		::SelectObject(hdcMem, hbmOld);
	}
	if (hbmDest) {
		::DeleteObject(hbmDest);
	}
	::DeleteDC(hdcMem);
	return drawn;
}

inline bool AlphaBlend(HDC hdcDest, int xDest, int yDest, int widthDest, int heightDest,
	HDC hdcSrc, int xSrc, int ySrc, int widthSrc, int heightSrc, BLENDFUNCTION blend) noexcept {
	using Sig = BOOL(WINAPI *)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);
	static const Sig fn = DLLFunction<Sig>(::GetModuleHandleW(L"gdi32.dll"), "GdiAlphaBlend");
	if (fn) {
		return fn(hdcDest, xDest, yDest, widthDest, heightDest, hdcSrc, xSrc, ySrc, widthSrc, heightSrc, blend) != 0;
	}
	if ((xSrc != 0) || (ySrc != 0) || (widthDest != widthSrc) || (heightDest != heightSrc)) {
		return false;
	}
	return AlphaBlendSoftware(hdcDest, xDest, yDest, widthDest, heightDest, hdcSrc);
}

}

#endif
