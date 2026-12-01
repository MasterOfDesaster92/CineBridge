// CineBridge spike: out-of-process, read-only madVR probe (own filter instance, no graph, no playback).
// Usage: madvr_probe.exe [seconds to keep the instance alive]
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <dshow.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdarg>
#include <string>
#include "mvrInterfaces.h"

static void Log(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); printf("\n"); fflush(stdout); }
static std::string Utf8(const wchar_t *w)
{
	if (w == nullptr) return {};
	const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
	std::string s(n > 0 ? n - 1 : 0, '\0');
	if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
	return s;
}
static std::wstring Wide(const std::string &s)
{
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
	std::wstring w(n > 0 ? n - 1 : 0, L'\0');
	if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
	return w;
}

static std::wstring EnumName(IMadVRSettings2 *s, bool groups, const std::wstring &path, int index, bool &ok)
{
	wchar_t name[512] = L""; int len = 512;
	ok = groups ? s->SettingsEnumProfileGroups(path.c_str(), index, name, &len) != FALSE
	            : s->SettingsEnumProfiles(path.c_str(), index, name, &len) != FALSE;
	return name;
}

static std::string SettingString(IMadVRSettings2 *s, const std::wstring &path)
{
	wchar_t buf[4096] = L""; int len = 4096;
	if (!s->SettingsGetString(path.c_str(), buf, &len)) return "<n/a>";
	return "'" + Utf8(buf) + "'";
}

static void WalkSettings(IMadVRSettings2 *s, const std::wstring &folder, int depth)
{
	bool ok = true;
	for (int g = 0; ok && g < 64; ++g)
	{
		const std::wstring group = EnumName(s, true, folder, g, ok);
		if (!ok) break;
		const std::wstring gp = folder.empty() ? group : folder + L"\\" + group;
		Log("PROFILEGROUP path='%s' autoselected=%d keyToggleProfiles=%s autoselectRules=%s", Utf8(gp.c_str()).c_str(),
			s->SettingsIsProfileAutoselected(gp.c_str()), SettingString(s, gp + L"\\keyToggleProfiles").c_str(), SettingString(s, gp + L"\\autoselectRules").c_str());
		bool pok = true;
		for (int p = 0; pok && p < 128; ++p)
		{
			const std::wstring prof = EnumName(s, false, gp, p, pok);
			if (!pok) break;
			const std::wstring pp = gp + L"\\" + prof;
			Log("  PROFILE '%s' active=%d keyActivateProfile=%s activateCmdline=%s deactivateCmdline=%s", Utf8(prof.c_str()).c_str(),
				s->SettingsIsProfileActive(gp.c_str(), prof.c_str()),
				SettingString(s, pp + L"\\keyActivateProfile").c_str(), SettingString(s, pp + L"\\activateCmdline").c_str(), SettingString(s, pp + L"\\deactivateCmdline").c_str());
		}
	}
	if (depth >= 4) return;
	for (int i = 0; i < 128; ++i)
	{
		wchar_t id[256] = L"", name[256] = L"", type[256] = L""; int il = 256, nl = 256, tl = 256;
		if (!s->SettingsEnumFolders(folder.c_str(), i, id, name, type, &il, &nl, &tl)) break;
		const std::wstring child = folder.empty() ? std::wstring(id) : folder + L"\\" + id;
		if (depth < 2) Log("folder '%s' (%s)", Utf8(child.c_str()).c_str(), Utf8(name).c_str());
		WalkSettings(s, child, depth + 1);
	}
}


static void DumpValues(IMadVRSettings2 *s, const std::wstring &path, int depth)
{
	for (int i = 0; i < 256; ++i)
	{
		wchar_t id[256] = L"", name[256] = L"", type[256] = L""; int il = 256, nl = 256, tl = 256;
		if (!s->SettingsEnumValues(path.c_str(), i, id, name, type, &il, &nl, &tl)) break;
		const std::wstring p = path + L"\\" + id;
		int n = 0; BOOL b = FALSE;
		std::string v;
		if (!wcscmp(type, L"boolean") && s->SettingsGetBoolean(p.c_str(), &b)) v = b ? "true" : "false";
		else if (!wcscmp(type, L"integer") && s->SettingsGetInteger(p.c_str(), &n)) v = std::to_string(n);
		else if (!wcscmp(type, L"string")) v = SettingString(s, p);
		else v = "<binary/other>";
		Log("VALUE %s = %s  (%s, %s)", Utf8(p.c_str()).c_str(), v.c_str(), Utf8(name).c_str(), Utf8(type).c_str());
	}
	for (int i = 0; depth < 4 && i < 64; ++i)
	{
		wchar_t id[256] = L"", name[256] = L"", type[256] = L""; int il = 256, nl = 256, tl = 256;
		if (!s->SettingsEnumFolders(path.c_str(), i, id, name, type, &il, &nl, &tl)) break;
		DumpValues(s, path + L"\\" + id, depth + 1);
	}
}

int main(int argc, char **argv)
{
	SetConsoleOutputCP(CP_UTF8);
	const int seconds = argc > 1 ? atoi(argv[1]) : 0;
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	IBaseFilter *f = nullptr;
	HRESULT hr = CoCreateInstance(CLSID_madVR, nullptr, CLSCTX_INPROC_SERVER, IID_IBaseFilter, reinterpret_cast<void **>(&f));
	Log("pid=%lu CoCreateInstance(CLSID_madVR) hr=0x%08lX", GetCurrentProcessId(), hr);
	if (FAILED(hr)) return 1;
	IMadVRInfo *info = nullptr;
	if (SUCCEEDED(f->QueryInterface(__uuidof(IMadVRInfo), reinterpret_cast<void **>(&info))))
	{
		LPWSTR s = nullptr; int n = 0;
		if (SUCCEEDED(info->GetString("version", &s, &n))) { Log("IMadVRInfo version='%s'", Utf8(s).c_str()); LocalFree(s); }
		info->Release();
	}
	IMadVRSettings2 *set = nullptr;
	hr = f->QueryInterface(__uuidof(IMadVRSettings2), reinterpret_cast<void **>(&set));
	Log("QueryInterface(IMadVRSettings2) hr=0x%08lX", hr);
	if (set)
	{
		LONGLONG rev = 0; set->SettingsGetRevision(&rev);
		Log("settings revision=%lld", rev);
		for (const wchar_t *root : { L"", L"devices", L"processing", L"scalingParent", L"rendering", L"ui" })
		{
			wchar_t id[256] = L"", name[256] = L"", type[256] = L""; int il = 256, nl = 256, tl = 256;
			const BOOL first = set->SettingsEnumFolders(root, 0, id, name, type, &il, &nl, &tl);
			Log("ROOT '%s' enumFolders[0]=%d err=%lu id='%s'", Utf8(root).c_str(), first, first ? 0 : GetLastError(), Utf8(id).c_str());
			WalkSettings(set, root, 0);
		}
		Log("ui\keys\keysOnlyIfFocused / keyDebugOsd:");
		BOOL b = FALSE; if (set->SettingsGetBoolean(L"keysOnlyIfFocused", &b)) Log("  keysOnlyIfFocused=%d", b); else Log("  keysOnlyIfFocused=<n/a>");
		Log("  keyDebugOsd=%s", SettingString(set, L"keyDebugOsd").c_str());
		for (int i = 2; i < argc; ++i)
		{
			wchar_t w[512] = L""; MultiByteToWideChar(CP_ACP, 0, argv[i], -1, w, 511);
			Log("DUMP %s", argv[i]);
			DumpValues(set, w, 0);
		}
		set->Release();
	}
	Log("instance alive for %d s", seconds);
	const ULONGLONG end = GetTickCount64() + 1000ull * seconds;
	while (GetTickCount64() < end)
	{
		MSG m;
		while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
		MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
	}
	f->Release();
	CoUninitialize();
	return 0;
}
