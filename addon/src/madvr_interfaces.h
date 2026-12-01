// CineBridge Add-on – madVR-Schnittstellen, nachdeklariert nach madshi.net `mvrInterfaces.h` v1.0.10 (2017-09-11, BSD).
// Es wird nur das deklariert, was das Add-on braucht; Vtable-Reihenfolge und IIDs müssen exakt der Vorlage entsprechen.
// Die Original-Datei wird bewusst nicht eingecheckt (siehe CLAUDE.md).
#pragma once

#include <windows.h>
#include <unknwn.h>

// {E1A8B82A-32CE-4B0D-BE0D-AA68C772E423}
DEFINE_GUID(CLSID_madVR, 0xe1a8b82a, 0x32ce, 0x4b0d, 0xbe, 0x0d, 0xaa, 0x68, 0xc7, 0x72, 0xe4, 0x23);

namespace madvr {

// Textmeldungen im Bild
MIDL_INTERFACE("ABA34FDA-DD22-4E00-9AB4-4ABF927D0B0C")
IMadVRTextOsd : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE OsdDisplayMessage(LPCWSTR text, DWORD milliseconds) = 0;
    virtual HRESULT STDMETHODCALLTYPE OsdClearMessage() = 0;
};

// Lesende Statuswerte (Strg+J-Teilmenge)
MIDL_INTERFACE("8FAB7F31-06EF-444C-A798-10314E185532")
IMadVRInfo : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetBool(LPCSTR field, bool* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetInt(LPCSTR field, int* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSize(LPCSTR field, SIZE* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRect(LPCSTR field, RECT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetUlonglong(LPCSTR field, ULONGLONG* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDouble(LPCSTR field, double* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetString(LPCSTR field, LPWSTR* value, int* chars) = 0;  // LocalFree
    virtual HRESULT STDMETHODCALLTYPE GetBin(LPCSTR field, LPVOID* value, int* size) = 0;      // LocalFree
};

// Laufzeitbefehle (gelten nur für die laufende Instanz). SIZE/RECT werden per Wert übergeben.
MIDL_INTERFACE("5E9599D1-C5DB-4A84-98A9-09BC5F8F1B79")
IMadVRCommand : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SendCommand(LPCSTR command) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandBool(LPCSTR command, bool parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandInt(LPCSTR command, int parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandSize(LPCSTR command, SIZE parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandRect(LPCSTR command, RECT parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandUlonglong(LPCSTR command, ULONGLONG parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandDouble(LPCSTR command, double parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandString(LPCSTR command, LPWSTR parameter) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommandBin(LPCSTR command, LPVOID parameter, int size) = 0;
};

// Einstellungen (Rückgabe BOOL, nicht HRESULT). Slots 3–12; für die Vtable-Reihenfolge werden alle Methoden deklariert.
MIDL_INTERFACE("6F8A566C-4E19-439E-8F07-20E46ED06DEE")
IMadVRSettings : public IUnknown {
    virtual BOOL STDMETHODCALLTYPE SettingsGetRevision(LONGLONG* revision) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsExport(LPVOID* buf, int* size) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsImport(LPVOID buf, int size) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsSetString(LPCWSTR path, LPCWSTR value) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsSetInteger(LPCWSTR path, int value) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsSetBoolean(LPCWSTR path, BOOL value) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsGetString(LPCWSTR path, LPCWSTR value, int* bufLenInChars) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsGetInteger(LPCWSTR path, int* value) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsGetBoolean(LPCWSTR path, BOOL* value) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsGetBinary(LPCWSTR path, LPVOID* value, int* bufLenInBytes) = 0;
};

MIDL_INTERFACE("1C3E03D6-F422-4D31-9424-75936F663BF7")
IMadVRSettings2 : public IMadVRSettings {
    virtual BOOL STDMETHODCALLTYPE SettingsEnumFolders(LPCWSTR path, int enumIndex, LPCWSTR id, LPCWSTR name, LPCWSTR type,
                                                       int* idLenInChars, int* nameLenInChars, int* typeLenInChars) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsEnumValues(LPCWSTR path, int enumIndex, LPCWSTR id, LPCWSTR name, LPCWSTR type,
                                                      int* idLenInChars, int* nameLenInChars, int* typeLenInChars) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsEnumProfileGroups(LPCWSTR path, int enumIndex, LPCWSTR name, int* nameLenInChars) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsEnumProfiles(LPCWSTR path, int enumIndex, LPCWSTR name, int* nameLenInChars) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsCreateProfileGroup(LPCWSTR path, LPCWSTR settingsPageList, LPCWSTR profileGroupName,
                                                              LPCWSTR firstProfileName) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsDeleteProfileGroup(LPCWSTR path) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsAddProfile(LPCWSTR path, LPCWSTR newProfileName) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsDuplicateProfile(LPCWSTR path, LPCWSTR originalProfileName, LPCWSTR newProfileName) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsDeleteProfile(LPCWSTR path, LPCWSTR profileName) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsIsProfileActive(LPCWSTR path, LPCWSTR profileName) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsActivateProfile(LPCWSTR path, LPCWSTR profileName) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsIsProfileAutoselected(LPCWSTR path) = 0;
    virtual BOOL STDMETHODCALLTYPE SettingsAutoselectProfile(LPCWSTR path) = 0;
};

}  // namespace madvr
