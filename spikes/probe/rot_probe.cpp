#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <dshow.h>
#include <d3d9.h>
#include <atomic>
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
static std::atomic<IUnknown *> g_live{ nullptr };
// Preferred route: MPC-HC registers its filter graph in the ROT; find madVR in it.
static void CmdRotGraph()
{
	IRunningObjectTable *rot = nullptr;
	if (FAILED(GetRunningObjectTable(0, &rot))) return;
	IEnumMoniker *en = nullptr;
	if (SUCCEEDED(rot->EnumRunning(&en)))
	{
		IMoniker *m = nullptr;
		while (en->Next(1, &m, nullptr) == S_OK)
		{
			IBindCtx *ctx = nullptr; CreateBindCtx(0, &ctx);
			LPOLESTR name = nullptr;
			IUnknown *obj = nullptr;
			if (SUCCEEDED(m->GetDisplayName(ctx, nullptr, &name)) && wcsstr(name, L"FilterGraph") && SUCCEEDED(rot->GetObject(m, &obj)))
			{
				IFilterGraph *graph = nullptr;
				HRESULT hr = obj->QueryInterface(IID_IFilterGraph, reinterpret_cast<void **>(&graph));
				Log("rotgraph %s: QI(IFilterGraph) hr=0x%08lX", Utf8(name).c_str(), hr);
				IEnumFilters *fe = nullptr;
				if (graph && SUCCEEDED(graph->EnumFilters(&fe)))
				{
					IBaseFilter *f = nullptr;
					while (fe->Next(1, &f, nullptr) == S_OK)
					{
						CLSID id = {}; f->GetClassID(&id);
						FILTER_INFO fi = {};
						if (SUCCEEDED(f->QueryFilterInfo(&fi))) { Log("  filter '%s'%s", Utf8(fi.achName).c_str(), id == CLSID_madVR ? "  <== CLSID_madVR" : ""); if (fi.pGraph) fi.pGraph->Release(); }
						if (id == CLSID_madVR && g_live.load() == nullptr)
						{
							IMadVRInfo *info = nullptr;
							hr = f->QueryInterface(__uuidof(IMadVRInfo), reinterpret_cast<void **>(&info));
							Log("  QI(IMadVRInfo) hr=0x%08lX", hr);
							if (info) { info->Release(); f->AddRef(); g_live.store(f); Log("CAPTURED live madVR filter %p via ROT", f); }
						}
						f->Release();
					}
					fe->Release();
				}
				if (graph) graph->Release();
				obj->Release();
			}
			if (name) CoTaskMemFree(name);
			if (ctx) ctx->Release();
			m->Release();
		}
		en->Release();
	}
	rot->Release();
}
int main()
{
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	Log("out-of-process ROT probe, pid=%lu", GetCurrentProcessId());
	CmdRotGraph();
	Log("captured=%s", g_live.load() ? "yes" : "no");
	if (IUnknown *u = g_live.exchange(nullptr)) u->Release();
	CoUninitialize();
	return 0;
}
