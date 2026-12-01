// CineBridge technical spike - NOT product code.
// ReShade 6.3.3 add-on that (A) probes the effect runtime API and (B) tries to reach the
// live madVR filter inside MPC-HC. Driven by a command file, logs to logs\addon.log.
//
// Command file: <root>\logs\cmd.txt   (one command per line, file is deleted after pickup)
//   ReShade (executed inside reshade_present):
//     preset | uniforms | uget <name> | uset <name> <value> | setpreset <path> | techs
//   madVR (executed on a private MTA worker thread):
//     modules | rot | hook | info | settings | active <group> <profile> | activate <group> <profile>
//     auto <group> | get <path> | zoom <mode> | zx <d> | zy <d>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <psapi.h>
#include <initguid.h>
#include <dshow.h>
#include <d3d9.h>

#include <atomic>
#include <cstdio>
#include <cstdarg>
#include <deque>
#include <mutex>
#include <string>
#include <sstream>
#include <thread>
#include <vector>

#include <reshade.hpp>
#include "mvrInterfaces.h"

extern "C" __declspec(dllexport) const char *NAME = "CineBridge Spike";
extern "C" __declspec(dllexport) const char *DESCRIPTION = "CineBridge technical spike (temporary)";

static const char *const ROOT = "C:\\Users\\fabia\\source\\cinebridge-spikes\\logs\\";
static const char *const EFFECT = "nnDYKOREL_reworked_no_logo.fx";

static HMODULE g_self = nullptr;
static std::mutex g_logMutex, g_queueMutex;
static std::deque<std::string> g_reshadeQueue, g_madvrQueue;
static std::atomic<bool> g_stop{ false };
static std::atomic<bool> g_registered{ false };

static void Log(const char *fmt, ...)
{
	char msg[4096];
	va_list args;
	va_start(args, fmt);
	vsnprintf(msg, sizeof(msg), fmt, args);
	va_end(args);

	SYSTEMTIME t;
	GetLocalTime(&t);
	std::lock_guard<std::mutex> lock(g_logMutex);
	std::string path = std::string(ROOT) + "addon.log";
	if (FILE *f = _fsopen(path.c_str(), "a", _SH_DENYNO))
	{
		fprintf(f, "%02u:%02u:%02u.%03u [pid %lu tid %5lu] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
			GetCurrentProcessId(), GetCurrentThreadId(), msg);
		fclose(f);
	}
}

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

// Split "cmd a b c"; arguments may be quoted.
static std::vector<std::string> Split(const std::string &line)
{
	std::vector<std::string> out;
	std::string cur;
	bool quoted = false, has = false;
	for (char c : line)
	{
		if (c == '"') { quoted = !quoted; has = true; }
		else if (!quoted && (c == ' ' || c == '\t' || c == '\r')) { if (has) out.push_back(cur); cur.clear(); has = false; }
		else { cur += c; has = true; }
	}
	if (has) out.push_back(cur);
	return out;
}

// ------------------------------------------------------------------------------------------------
// ReShade part
// ------------------------------------------------------------------------------------------------
using namespace reshade::api;

static const char *TypeName(format f)
{
	switch (f)
	{
	case format::r32_typeless: return "bool";
	case format::r32_float: return "float";
	case format::r32_sint: return "int";
	case format::r32_uint: return "uint";
	default: return "other";
	}
}

static std::string Annotation(effect_runtime *rt, effect_uniform_variable v, const char *name)
{
	char buf[2048] = "";
	size_t size = sizeof(buf);
	if (!rt->get_annotation_string_from_uniform_variable(v, name, buf, &size))
		return {};
	std::string s(buf, size < sizeof(buf) ? size : sizeof(buf));
	while (!s.empty() && s.back() == '\0') s.pop_back();
	for (char &c : s) if (c == '\0') c = '|'; else if (c == '\n') c = ' ';
	return s;
}

static std::string ValueString(effect_runtime *rt, effect_uniform_variable v)
{
	format type; uint32_t rows = 1, cols = 1, len = 0;
	rt->get_uniform_variable_type(v, &type, &rows, &cols, &len);
	const uint32_t n = std::min<uint32_t>(std::max<uint32_t>(1, rows * cols), 16);
	std::ostringstream out;
	if (type == format::r32_float) { float f[16] = {}; rt->get_uniform_value_float(v, f, n); for (uint32_t i = 0; i < n; ++i) out << (i ? "," : "") << f[i]; }
	else if (type == format::r32_sint) { int32_t x[16] = {}; rt->get_uniform_value_int(v, x, n); for (uint32_t i = 0; i < n; ++i) out << (i ? "," : "") << x[i]; }
	else if (type == format::r32_uint) { uint32_t x[16] = {}; rt->get_uniform_value_uint(v, x, n); for (uint32_t i = 0; i < n; ++i) out << (i ? "," : "") << x[i]; }
	else { bool b[16] = {}; rt->get_uniform_value_bool(v, b, n); for (uint32_t i = 0; i < n; ++i) out << (i ? "," : "") << (b[i] ? 1 : 0); }
	return out.str();
}

static std::string CurrentPreset(effect_runtime *rt)
{
	char path[1024] = "";
	size_t size = sizeof(path);
	rt->get_current_preset_path(path, &size);
	return path;
}

static void DumpUniforms(effect_runtime *rt)
{
	int count = 0;
	rt->enumerate_uniform_variables(EFFECT, [&count](effect_runtime *r, effect_uniform_variable v) {
		char name[256] = ""; size_t ns = sizeof(name);
		r->get_uniform_variable_name(v, name, &ns);
		format type; uint32_t rows = 1, cols = 1, len = 0;
		r->get_uniform_variable_type(v, &type, &rows, &cols, &len);
		float mn = 0, mx = 0;
		const bool hasMin = r->get_annotation_float_from_uniform_variable(v, "ui_min", &mn, 1);
		const bool hasMax = r->get_annotation_float_from_uniform_variable(v, "ui_max", &mx, 1);
		char minmax[64] = "";
		snprintf(minmax, sizeof(minmax), "min=%s max=%s", hasMin ? std::to_string(mn).c_str() : "-", hasMax ? std::to_string(mx).c_str() : "-");
		Log("UNIFORM #%d name=%s type=%s[%ux%u] value=%s ui_type='%s' ui_label='%s' ui_category='%s' ui_items='%s' source='%s' %s",
			++count, name, TypeName(type), rows, cols, ValueString(r, v).c_str(),
			Annotation(r, v, "ui_type").c_str(), Annotation(r, v, "ui_label").c_str(), Annotation(r, v, "ui_category").c_str(),
			Annotation(r, v, "ui_items").c_str(), Annotation(r, v, "source").c_str(), minmax);
	});
	Log("UNIFORM_COUNT %s = %d", EFFECT, count);
}

static void RunReShadeCommand(effect_runtime *rt, const std::vector<std::string> &a)
{
	if (a[0] == "preset")
		Log("preset: current='%s'", CurrentPreset(rt).c_str());
	else if (a[0] == "uniforms")
		DumpUniforms(rt);
	else if (a[0] == "techs")
		rt->enumerate_techniques(nullptr, [](effect_runtime *r, effect_technique t) {
			char name[256] = ""; size_t ns = sizeof(name);
			r->get_technique_name(t, name, &ns);
			if (r->get_technique_state(t)) Log("technique enabled: %s", name);
		});
	else if ((a[0] == "uget" && a.size() > 1) || (a[0] == "uset" && a.size() > 2))
	{
		const effect_uniform_variable v = rt->find_uniform_variable(EFFECT, a[1].c_str());
		if (v == 0) { Log("%s: uniform '%s' not found", a[0].c_str(), a[1].c_str()); return; }
		const std::string before = ValueString(rt, v);
		if (a[0] == "uset")
		{
			format type; rt->get_uniform_variable_type(v, &type);
			if (type == format::r32_float) { const float f = std::stof(a[2]); rt->set_uniform_value_float(v, &f, 1); }
			else if (type == format::r32_sint) { const int32_t i = std::stoi(a[2]); rt->set_uniform_value_int(v, &i, 1); }
			else if (type == format::r32_uint) { const uint32_t u = std::stoul(a[2]); rt->set_uniform_value_uint(v, &u, 1); }
			else { const bool b = a[2] != "0"; rt->set_uniform_value_bool(v, &b, 1); }
			Log("uset %s: before=%s requested=%s readback=%s", a[1].c_str(), before.c_str(), a[2].c_str(), ValueString(rt, v).c_str());
		}
		else
			Log("uget %s = %s", a[1].c_str(), before.c_str());
	}
	else if (a[0] == "setpreset" && a.size() > 1)
	{
		const std::string before = CurrentPreset(rt);
		rt->set_current_preset_path(a[1].c_str());
		Log("setpreset: before='%s' requested='%s' after='%s'", before.c_str(), a[1].c_str(), CurrentPreset(rt).c_str());
	}
	else
		Log("unknown reshade command '%s'", a[0].c_str());
}

static void on_present(effect_runtime *runtime)
{
	static std::atomic<int> logged{ 0 };
	static effect_runtime *seen[8] = {};
	for (int i = 0; i < 8; ++i)
	{
		if (seen[i] == runtime) break;
		if (seen[i] == nullptr)
		{
			seen[i] = runtime;
			RECT r = {}; char cls[128] = "";
			const HWND hwnd = static_cast<HWND>(runtime->get_hwnd());
			GetClassNameA(hwnd, cls, sizeof(cls));
			GetClientRect(hwnd, &r);
			Log("reshade_present: new runtime %p hwnd=%p class='%s' client=%ldx%ld preset='%s'", runtime, hwnd, cls, r.right, r.bottom, CurrentPreset(runtime).c_str());
			break;
		}
	}

	// MPC-HC creates several effect runtimes; only the one on madVR's window matters
	{
		char cls[128] = "";
		GetClassNameA(static_cast<HWND>(runtime->get_hwnd()), cls, sizeof(cls));
		if (strcmp(cls, "madVR") != 0) return;
	}

	std::deque<std::string> work;
	{
		std::lock_guard<std::mutex> lock(g_queueMutex);
		if (g_reshadeQueue.empty()) return;
		work.swap(g_reshadeQueue);
	}
	for (const std::string &line : work)
	{
		const auto a = Split(line);
		if (a.empty()) continue;
		Log("RUN (runtime %p) %s", runtime, line.c_str());
		try { RunReShadeCommand(runtime, a); }
		catch (const std::exception &e) { Log("command failed: %s", e.what()); }
	}
}

static void on_reloaded_effects(effect_runtime *runtime)
{
	Log("reshade_reloaded_effects: runtime=%p preset='%s'", runtime, CurrentPreset(runtime).c_str());
}

// ------------------------------------------------------------------------------------------------
// madVR part
// ------------------------------------------------------------------------------------------------
static std::atomic<IUnknown *> g_live{ nullptr };   // AddRef'ed pointer to the playing madVR filter
static IUnknown *g_own = nullptr;                   // identity of our own probe instance
static std::mutex g_captureMutex;
static void *g_pending = nullptr;
static const char *g_pendingVia = "";

typedef HRESULT(STDMETHODCALLTYPE *QI_t)(void *, REFIID, void **);
typedef HRESULT(STDMETHODCALLTYPE *Void_t)(void *);
typedef HRESULT(STDMETHODCALLTYPE *Run_t)(void *, REFERENCE_TIME);
typedef HRESULT(STDMETHODCALLTYPE *State_t)(void *, DWORD, FILTER_STATE *);

struct VtblPatch { void **slot; void *original; };
static std::vector<VtblPatch> g_patches;
static QI_t o_qi; static Void_t o_stop, o_pause; static Run_t o_run; static State_t o_getstate;
static void *g_ownRaw = nullptr;

static void Remember(void *self, const char *via)
{
	if (self == g_ownRaw || g_live.load() != nullptr) return;
	std::lock_guard<std::mutex> lock(g_captureMutex);
	if (g_pending == nullptr) { g_pending = self; g_pendingVia = via; static_cast<IUnknown *>(self)->AddRef(); }
}

static HRESULT STDMETHODCALLTYPE h_qi(void *self, REFIID iid, void **out) { const HRESULT hr = o_qi(self, iid, out); static thread_local bool inside = false; if (!inside) { inside = true; Remember(self, "IBaseFilter::QueryInterface"); inside = false; } return hr; }
static HRESULT STDMETHODCALLTYPE h_stop(void *self) { Remember(self, "IBaseFilter::Stop"); return o_stop(self); }
static HRESULT STDMETHODCALLTYPE h_pause(void *self) { Remember(self, "IBaseFilter::Pause"); return o_pause(self); }
static HRESULT STDMETHODCALLTYPE h_run(void *self, REFERENCE_TIME t) { Remember(self, "IBaseFilter::Run"); return o_run(self, t); }
static HRESULT STDMETHODCALLTYPE h_getstate(void *self, DWORD ms, FILTER_STATE *s) { Remember(self, "IBaseFilter::GetState"); return o_getstate(self, ms, s); }

static bool Patch(void **vtbl, int index, void *hook, void **original)
{
	DWORD old;
	if (!VirtualProtect(&vtbl[index], sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) return false;
	*original = vtbl[index];
	g_patches.push_back({ &vtbl[index], vtbl[index] });
	InterlockedExchangePointer(&vtbl[index], hook);
	VirtualProtect(&vtbl[index], sizeof(void *), old, &old);
	return true;
}
static void Unpatch()
{
	for (const VtblPatch &p : g_patches)
	{
		DWORD old;
		if (VirtualProtect(p.slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old))
		{
			InterlockedExchangePointer(p.slot, p.original);
			VirtualProtect(p.slot, sizeof(void *), old, &old);
		}
	}
	g_patches.clear();
}

static void CmdModules()
{
	const wchar_t *names[] = { L"madVR64.ax", L"mvrSettings64.dll", L"d3d9.dll", L"madHcNet64.dll", L"quartz.dll" };
	for (const wchar_t *n : names)
		Log("module %s loaded=%s", Utf8(n).c_str(), GetModuleHandleW(n) ? "yes" : "no");
}

static void CmdRot()
{
	IRunningObjectTable *rot = nullptr;
	if (FAILED(GetRunningObjectTable(0, &rot))) { Log("rot: GetRunningObjectTable failed"); return; }
	IEnumMoniker *en = nullptr;
	int total = 0, graphs = 0;
	if (SUCCEEDED(rot->EnumRunning(&en)))
	{
		IMoniker *m = nullptr;
		while (en->Next(1, &m, nullptr) == S_OK)
		{
			++total;
			IBindCtx *ctx = nullptr; CreateBindCtx(0, &ctx);
			LPOLESTR name = nullptr;
			if (SUCCEEDED(m->GetDisplayName(ctx, nullptr, &name)))
			{
				Log("rot entry: %s", Utf8(name).c_str());
				if (wcsstr(name, L"FilterGraph")) ++graphs;
				CoTaskMemFree(name);
			}
			if (ctx) ctx->Release();
			m->Release();
		}
		en->Release();
	}
	rot->Release();
	Log("rot: %d entries, %d FilterGraph entries", total, graphs);
}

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
// Drop the reference again so the player can tear the graph down normally.
static void CmdRelease()
{
	if (IUnknown *u = g_live.exchange(nullptr)) { const ULONG n = u->Release(); Log("released live filter reference, refcount now %lu", n); }
}

static void CmdHook()
{
	if (g_live.load() != nullptr) { Log("hook: live filter already captured"); return; }
	if (!g_patches.empty()) { Log("hook: already installed, waiting for a call"); return; }
	IBaseFilter *own = nullptr;
	const HRESULT hr = CoCreateInstance(CLSID_madVR, nullptr, CLSCTX_INPROC_SERVER, IID_IBaseFilter, reinterpret_cast<void **>(&own));
	Log("hook: CoCreateInstance(CLSID_madVR) probe instance hr=0x%08lX ptr=%p", hr, own);
	if (FAILED(hr)) return;
	g_ownRaw = own;
	void **vtbl = *reinterpret_cast<void ***>(own);
	Patch(vtbl, 0, h_qi, reinterpret_cast<void **>(&o_qi));
	Patch(vtbl, 4, h_stop, reinterpret_cast<void **>(&o_stop));
	Patch(vtbl, 5, h_pause, reinterpret_cast<void **>(&o_pause));
	Patch(vtbl, 6, h_run, reinterpret_cast<void **>(&o_run));
	Patch(vtbl, 7, h_getstate, reinterpret_cast<void **>(&o_getstate));
	Log("hook: patched IBaseFilter vtable %p (%zu slots)", vtbl, g_patches.size());
	own->Release();
}

// Called from the worker loop once a hook delivered a pointer.
static void FinishCapture()
{
	void *raw = nullptr; const char *via = "";
	{
		std::lock_guard<std::mutex> lock(g_captureMutex);
		if (g_pending == nullptr || g_live.load() != nullptr) return;
		raw = g_pending; via = g_pendingVia;
	}
	Unpatch();
	IBaseFilter *f = static_cast<IBaseFilter *>(raw);
	FILTER_INFO info = {};
	const HRESULT hr = f->QueryFilterInfo(&info);
	Log("CAPTURED live madVR filter %p via %s; QueryFilterInfo hr=0x%08lX name='%s' graph=%p", raw, via, hr, Utf8(info.achName).c_str(), info.pGraph);
	if (info.pGraph)
	{
		IEnumFilters *en = nullptr;
		if (SUCCEEDED(info.pGraph->EnumFilters(&en)))
		{
			IBaseFilter *x = nullptr;
			while (en->Next(1, &x, nullptr) == S_OK)
			{
				FILTER_INFO xi = {};
				if (SUCCEEDED(x->QueryFilterInfo(&xi))) { Log("  graph filter: '%s'", Utf8(xi.achName).c_str()); if (xi.pGraph) xi.pGraph->Release(); }
				x->Release();
			}
			en->Release();
		}
		info.pGraph->Release();
	}
	g_live.store(f); // keeps the AddRef taken in Remember()
}

template <typename T> static T *Query(IUnknown *u, const char *what)
{
	T *p = nullptr;
	const HRESULT hr = u->QueryInterface(__uuidof(T), reinterpret_cast<void **>(&p));
	if (FAILED(hr)) Log("QueryInterface(%s) failed 0x%08lX", what, hr);
	return p;
}

static void CmdInfo(IUnknown *u)
{
	IMadVRInfo *i = Query<IMadVRInfo>(u, "IMadVRInfo");
	if (!i) return;
	for (const char *f : { "version", "yuvMatrix" })
	{
		LPWSTR s = nullptr; int n = 0; const HRESULT hr = i->GetString(f, &s, &n);
		Log("info %-22s hr=0x%08lX '%s'", f, hr, SUCCEEDED(hr) ? Utf8(s).c_str() : ""); if (s) LocalFree(s);
	}
	for (const char *f : { "originalVideoSize", "arAdjustedVideoSize", "displayModeSize" })
	{
		SIZE s = {}; const HRESULT hr = i->GetSize(f, &s);
		Log("info %-22s hr=0x%08lX %ldx%ld", f, hr, s.cx, s.cy);
	}
	for (const char *f : { "videoCropRect", "videoOutputRect", "croppedVideoOutputRect", "fullscreenRect" })
	{
		RECT r = {}; const HRESULT hr = i->GetRect(f, &r);
		Log("info %-22s hr=0x%08lX (%ld,%ld,%ld,%ld)", f, hr, r.left, r.top, r.right, r.bottom);
	}
	{ ULONGLONG v = 0; const HRESULT hr = i->GetUlonglong("frameRate", &v); Log("info %-22s hr=0x%08lX %llu (%.4f fps)", "frameRate", hr, v, v ? 10000000.0 / v : 0.0); }
	{ double d = 0; const HRESULT hr = i->GetDouble("refreshRate", &d); Log("info %-22s hr=0x%08lX %.4f", "refreshRate", hr, d); }
	for (const char *f : { "hdrOutput", "exclusiveModeActive", "dxvaDecodingActive", "dxvaScalingActive" })
	{
		bool b = false; const HRESULT hr = i->GetBool(f, &b);
		Log("info %-22s hr=0x%08lX %s", f, hr, b ? "true" : "false");
	}
	i->Release();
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

static void RunMadVRCommand(const std::vector<std::string> &a)
{
	if (a[0] == "modules") { CmdModules(); return; }
	if (a[0] == "rot") { CmdRot(); return; }
	if (a[0] == "hook") { CmdHook(); return; }
	if (a[0] == "rotgraph") { CmdRotGraph(); return; }
	if (a[0] == "release") { CmdRelease(); return; }

	IUnknown *live = g_live.load();
	if (!live) { Log("%s: no live madVR filter captured yet", a[0].c_str()); return; }

	if (a[0] == "info") { CmdInfo(live); return; }

	if (a[0] == "zoom" || a[0] == "zx" || a[0] == "zy")
	{
		IMadVRCommand *c = Query<IMadVRCommand>(live, "IMadVRCommand");
		if (!c || a.size() < 2) return;
		HRESULT hr;
		if (a[0] == "zoom") { std::wstring w = Wide(a[1]); hr = c->SendCommandString("setZoomMode", &w[0]); }
		else hr = c->SendCommandDouble(a[0] == "zx" ? "setZoomFactorX" : "setZoomFactorY", std::stod(a[1]));
		Log("%s %s -> hr=0x%08lX", a[0].c_str(), a[1].c_str(), hr);
		c->SendCommand("redraw");
		c->Release();
		return;
	}

	IMadVRSettings2 *s = Query<IMadVRSettings2>(live, "IMadVRSettings2");
	if (!s) return;
	if (a[0] == "settings")
	{
		LONGLONG rev = 0; s->SettingsGetRevision(&rev);
		Log("settings revision=%lld", rev);
		WalkSettings(s, L"", 0);
		Log("settings walk done");
	}
	else if (a[0] == "get" && a.size() > 1)
	{
		int i = 0; BOOL b = FALSE; const std::wstring p = Wide(a[1]);
		if (s->SettingsGetInteger(p.c_str(), &i)) Log("get %s = int %d", a[1].c_str(), i);
		else if (s->SettingsGetBoolean(p.c_str(), &b)) Log("get %s = bool %d", a[1].c_str(), b);
		else Log("get %s = %s", a[1].c_str(), SettingString(s, p).c_str());
	}
	else if (a[0] == "active" && a.size() > 2)
		Log("active %s / %s = %d (autoselected=%d)", a[1].c_str(), a[2].c_str(), s->SettingsIsProfileActive(Wide(a[1]).c_str(), Wide(a[2]).c_str()), s->SettingsIsProfileAutoselected(Wide(a[1]).c_str()));
	else if (a[0] == "activate" && a.size() > 2)
	{
		const BOOL ok = s->SettingsActivateProfile(Wide(a[1]).c_str(), Wide(a[2]).c_str());
		LONGLONG rev = 0; s->SettingsGetRevision(&rev);
		Log("activate %s / %s -> %d; isActive=%d autoselected=%d revision=%lld", a[1].c_str(), a[2].c_str(), ok,
			s->SettingsIsProfileActive(Wide(a[1]).c_str(), Wide(a[2]).c_str()), s->SettingsIsProfileAutoselected(Wide(a[1]).c_str()), rev);
	}
	else if (a[0] == "auto" && a.size() > 1)
	{
		const BOOL ok = s->SettingsAutoselectProfile(Wide(a[1]).c_str());
		Log("autoselect %s -> %d; autoselected=%d", a[1].c_str(), ok, s->SettingsIsProfileAutoselected(Wide(a[1]).c_str()));
	}
	else
		Log("unknown madvr command '%s'", a[0].c_str());
	s->Release();
}

// ------------------------------------------------------------------------------------------------
// Worker: polls the command file, runs madVR commands
// ------------------------------------------------------------------------------------------------
static bool IsReShadeCommand(const std::string &c)
{
	return c == "preset" || c == "uniforms" || c == "uget" || c == "uset" || c == "setpreset" || c == "techs";
}

static DWORD WINAPI Worker(void *)
{
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	const std::string cmd = std::string(ROOT) + "cmd.txt";
	while (!g_stop.load())
	{
		Sleep(200);
		FinishCapture();
		FILE *f = _fsopen(cmd.c_str(), "r", _SH_DENYWR);
		if (!f) continue;
		std::vector<std::string> lines;
		char line[2048];
		while (fgets(line, sizeof(line), f))
		{
			std::string s = line;
			while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
			if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF) s.erase(0, 3);
			if (!s.empty()) lines.push_back(s);
		}
		fclose(f);
		DeleteFileA(cmd.c_str());
		for (const std::string &s : lines)
		{
			const auto a = Split(s);
			if (a.empty()) continue;
			if (IsReShadeCommand(a[0]))
			{
				std::lock_guard<std::mutex> lock(g_queueMutex);
				g_reshadeQueue.push_back(s);
			}
			else
			{
				Log("RUN %s", s.c_str());
				try { RunMadVRCommand(a); }
				catch (const std::exception &e) { Log("command failed: %s", e.what()); }
			}
		}
	}
	CoUninitialize();
	return 0;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		g_self = module;
		if (!reshade::register_addon(module))
		{
			Log("register_addon FAILED");
			return FALSE;
		}
		g_registered = true;
		reshade::register_event<reshade::addon_event::reshade_present>(on_present);
		reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(on_reloaded_effects);
		reshade::log::message(reshade::log::level::info, "CineBridge spike add-on registered");
		Log("=== add-on attached; madVR64.ax already loaded=%s", GetModuleHandleW(L"madVR64.ax") ? "yes" : "no");
		if (HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr))
			CloseHandle(t);
		// Keep this DLL mapped: the worker thread and vtable hooks must never outlive their code.
		HMODULE pinned = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
	}
	else if (reason == DLL_PROCESS_DETACH && g_registered)
	{
		g_stop = true;
		Unpatch();
		reshade::unregister_addon(module);
	}
	return TRUE;
}
