// Explorer thumbnails of ISF shaders (.fs, .isf): a COM thumbnail provider that Explorer loads in its isolated
// thumbnail process. It copies the shader it is given (as a stream) to a temporary folder, under its own name, and runs
// isflab-thumbnail.exe from its own folder on it: a shader may crash or hang the graphics driver, and Qt stays out of
// Explorer. A file that is not an ISF shader keeps Explorer's own icon.
// ISFLab registers it for the current user when it starts (DllRegisterServer, HKEY_CURRENT_USER).
#include <windows.h>
#include <olectl.h>
#include <shlobj.h>
#include <thumbcache.h>
#include <wincodec.h>
#include <cwchar>
#include <new>
#include <string>
#include <vector>

namespace {
HINSTANCE module = nullptr;
long objects = 0, locks = 0;

// {3F0E2C5B-6A1D-4C8E-9B57-2D4A9E1F7C30}
const CLSID providerClass = {0x3f0e2c5b, 0x6a1d, 0x4c8e, {0x9b, 0x57, 0x2d, 0x4a, 0x9e, 0x1f, 0x7c, 0x30}};
const wchar_t providerClassText[] = L"{3F0E2C5B-6A1D-4C8E-9B57-2D4A9E1F7C30}";
const wchar_t thumbnailHandler[] = L"{e357fccd-a995-4576-b01f-234630154e96}"; // IThumbnailProvider
const wchar_t *const extensions[] = {L".fs", L".isf"};
constexpr ULONGLONG maxShaderBytes = 16ull * 1024 * 1024;
constexpr DWORD renderTimeout = 25000; // isflab-thumbnail stops itself after 20 seconds

std::wstring moduleFolder() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(module, path.data(), DWORD(path.size()));
        if (length == 0) return {};
        if (length < path.size()) {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    return path.substr(0, path.find_last_of(L"\\/") + 1);
}

// A folder of its own in %TEMP%, removed with what it holds when the thumbnail is done.
class TemporaryFolder {
public:
    TemporaryFolder() {
        wchar_t base[MAX_PATH + 1];
        if (!GetTempPathW(MAX_PATH + 1, base)) return;
        for (int attempt = 0; attempt < 16 && path.empty(); ++attempt) {
            wchar_t name[64];
            swprintf_s(name, L"isflab-%08lx-%08lx", GetCurrentProcessId(), GetTickCount() + DWORD(attempt));
            const std::wstring candidate = std::wstring(base) + name;
            if (CreateDirectoryW(candidate.c_str(), nullptr)) path = candidate + L"\\";
        }
    }
    ~TemporaryFolder() {
        if (path.empty()) return;
        for (const auto &file : files) DeleteFileW(file.c_str());
        RemoveDirectoryW(path.c_str());
    }
    std::wstring file(const std::wstring &name) {
        files.push_back(path + name);
        return files.back();
    }
    bool valid() const { return !path.empty(); }

private:
    std::wstring path;
    std::vector<std::wstring> files;
};

bool writeFile(const std::wstring &path, const std::vector<char> &bytes) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY,
                                    nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, bytes.data(), DWORD(bytes.size()), &written, nullptr) && written == bytes.size();
    CloseHandle(file);
    return ok;
}

std::wstring quoted(const std::wstring &argument) { return L"\"" + argument + L"\""; }

// Exit status 0: the PNG is written (see src/thumbnail/main.cpp).
bool runRenderer(const std::wstring &shader, const std::wstring &png, UINT size) {
    const std::wstring executable = moduleFolder() + L"isflab-thumbnail.exe";
    std::wstring command = quoted(executable) + L" " + quoted(shader) + L" " + quoted(png) + L" " + std::to_wstring(size);
    STARTUPINFOW startup = {sizeof(startup)};
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process))
        return false;
    DWORD status = 1;
    if (WaitForSingleObject(process.hProcess, renderTimeout) == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &status);
    else TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return status == 0;
}

HRESULT loadBitmap(const std::wstring &png, HBITMAP *bitmap) {
    IWICImagingFactory *factory = nullptr;
    HRESULT result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    IWICBitmapDecoder *decoder = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICFormatConverter *converter = nullptr;
    if (SUCCEEDED(result))
        result = factory->CreateDecoderFromFilename(png.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                    &decoder);
    if (SUCCEEDED(result)) result = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(result)) result = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(result))
        result = converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                       WICBitmapPaletteTypeCustom);
    UINT width = 0, height = 0;
    if (SUCCEEDED(result)) result = converter->GetSize(&width, &height);
    if (SUCCEEDED(result)) {
        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = LONG(width);
        info.bmiHeader.biHeight = -LONG(height); // top-down, as WIC copies the rows
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *pixels = nullptr;
        *bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        result = *bitmap ? converter->CopyPixels(nullptr, width * 4, width * height * 4, static_cast<BYTE *>(pixels))
                         : E_OUTOFMEMORY;
        if (FAILED(result) && *bitmap) {
            DeleteObject(*bitmap);
            *bitmap = nullptr;
        }
    }
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return result;
}

class ThumbnailProvider final : public IThumbnailProvider, public IInitializeWithStream {
public:
    ThumbnailProvider() { InterlockedIncrement(&objects); }

    IFACEMETHODIMP QueryInterface(REFIID id, void **object) override {
        if (!object) return E_POINTER;
        if (id == IID_IUnknown || id == __uuidof(IThumbnailProvider))
            *object = static_cast<IThumbnailProvider *>(this);
        else if (id == __uuidof(IInitializeWithStream))
            *object = static_cast<IInitializeWithStream *>(this);
        else {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&references); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const long count = InterlockedDecrement(&references);
        if (count == 0) delete this;
        return count;
    }

    IFACEMETHODIMP Initialize(IStream *stream, DWORD) override {
        if (!stream) return E_INVALIDARG;
        if (!source.empty()) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        STATSTG stat = {};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT))) {
            if (stat.pwcsName) {
                name = stat.pwcsName;
                CoTaskMemFree(stat.pwcsName);
            }
            if (stat.cbSize.QuadPart > maxShaderBytes) return E_FAIL;
        }
        // The card drawn for a shader that does not render shows this name
        name = name.substr(name.find_last_of(L"\\/") + 1);
        if (name.empty() || name.find_first_of(L"<>:\"|?*") != std::wstring::npos) name = L"shader.fs";
        char buffer[65536];
        for (;;) {
            ULONG read = 0;
            const HRESULT result = stream->Read(buffer, sizeof(buffer), &read);
            if (FAILED(result)) return result;
            source.insert(source.end(), buffer, buffer + read);
            if (source.size() > maxShaderBytes) return E_FAIL;
            if (result == S_FALSE || read == 0) break;
        }
        return source.empty() ? E_FAIL : S_OK;
    }

    IFACEMETHODIMP GetThumbnail(UINT size, HBITMAP *bitmap, WTS_ALPHATYPE *alpha) override {
        if (!bitmap || !alpha) return E_POINTER;
        *bitmap = nullptr;
        TemporaryFolder folder;
        if (!folder.valid()) return E_FAIL;
        const std::wstring shader = folder.file(name), png = folder.file(L"thumbnail.png");
        if (!writeFile(shader, source) || !runRenderer(shader, png, size < 16 ? 16 : size)) return E_FAIL;
        *alpha = WTSAT_RGB;
        return loadBitmap(png, bitmap);
    }

private:
    ~ThumbnailProvider() { InterlockedDecrement(&objects); }
    long references = 1;
    std::vector<char> source;
    std::wstring name;
};

class ClassFactory final : public IClassFactory {
public:
    IFACEMETHODIMP QueryInterface(REFIID id, void **object) override {
        if (!object) return E_POINTER;
        if (id == IID_IUnknown || id == IID_IClassFactory) {
            *object = static_cast<IClassFactory *>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return 2; } // static instance
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }
    IFACEMETHODIMP CreateInstance(IUnknown *outer, REFIID id, void **object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto *provider = new (std::nothrow) ThumbnailProvider();
        if (!provider) return E_OUTOFMEMORY;
        const HRESULT result = provider->QueryInterface(id, object);
        provider->Release();
        return result;
    }
    IFACEMETHODIMP LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&locks);
        else InterlockedDecrement(&locks);
        return S_OK;
    }
};
ClassFactory classFactory;

LSTATUS setValue(const std::wstring &key, const wchar_t *name, const std::wstring &value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                           DWORD((value.size() + 1) * sizeof(wchar_t)));
}

std::wstring currentValue(const std::wstring &key) {
    wchar_t value[MAX_PATH * 2] = {};
    DWORD bytes = sizeof(value) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS)
        return {};
    return value;
}
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *) {
    if (reason == DLL_PROCESS_ATTACH) {
        module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID id, REFIID interfaceId, void **object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (id != providerClass) return CLASS_E_CLASSNOTAVAILABLE;
    return classFactory.QueryInterface(interfaceId, object);
}

STDAPI DllCanUnloadNow() { return objects == 0 && locks == 0 ? S_OK : S_FALSE; }

// For the current user, so that no administrator rights are needed: ISFLab calls it each time it starts, and Explorer
// is told about the change only when the provider moved (a new version is installed elsewhere, or for the first time).
STDAPI DllRegisterServer() {
    std::wstring path(MAX_PATH, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), DWORD(path.size()));
    if (length == 0 || length >= path.size()) return E_FAIL;
    path.resize(length);
    const std::wstring classKey = std::wstring(L"Software\\Classes\\CLSID\\") + providerClassText;
    const std::wstring serverKey = classKey + L"\\InprocServer32";
    bool changed = currentValue(serverKey) != path;
    if (setValue(classKey, nullptr, L"ISFLab shader thumbnails") != ERROR_SUCCESS ||
        setValue(serverKey, nullptr, path) != ERROR_SUCCESS ||
        setValue(serverKey, L"ThreadingModel", L"Apartment") != ERROR_SUCCESS)
        return SELFREG_E_CLASS;
    for (const wchar_t *extension : extensions) {
        const std::wstring handlerKey = std::wstring(L"Software\\Classes\\") + extension + L"\\ShellEx\\" + thumbnailHandler;
        changed = changed || currentValue(handlerKey) != providerClassText;
        if (setValue(handlerKey, nullptr, providerClassText) != ERROR_SUCCESS) return SELFREG_E_CLASS;
    }
    if (changed) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return S_OK;
}

STDAPI DllUnregisterServer() {
    for (const wchar_t *extension : extensions) {
        const std::wstring handlerKey = std::wstring(L"Software\\Classes\\") + extension + L"\\ShellEx\\" + thumbnailHandler;
        if (currentValue(handlerKey) == providerClassText) RegDeleteTreeW(HKEY_CURRENT_USER, handlerKey.c_str());
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\CLSID\\") + providerClassText).c_str());
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return S_OK;
}
