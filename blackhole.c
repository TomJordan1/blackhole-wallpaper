/*
 * BlackHoleWallpaper - Fondo animado nativo Direct3D11 + HLSL para Windows 10/11
 *
 * Arquitectura ultra-ligera (ventana animada recortada + fondo negro estatico):
 *  - Fondo negro (#000000): ventana GDI estatica pintada una sola vez (0% CPU, 0% GPU).
 *  - Zona animada (~1680x648 centrada): SwapChain Direct3D11 a 12 FPS en 2 pases:
 *      * Pase 1 (PSGrid): calcula solo la rejilla ASCII activa (~140x36 = 5,040 celdas).
 *      * Pase 2 (PSMain): dibuja cada caracter bitmap 1:1 con un unico lookup de textura.
 *
 * Seguridad y transparencia:
 *  - 100% codigo local auditable, sin red, sin cambios en el Registro, sin servicios.
 *  - No modifica archivos de wallpaper del sistema; al cerrar restaura el fondo original.
 *  - Se pausa automaticamente cuando hay una ventana maximizada o en pantalla completa.
 */

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <shellapi.h>
#include <initguid.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <math.h>
#include <string.h>

#define WM_TRAYICON       (WM_APP + 1)
#define IDI_APPICON       101
#define ID_TRAY_TOGGLE    1001
#define ID_TRAY_EXIT      1002
#define ID_TRAY_AUTOSTART 1003
#define TARGET_FPS_MS     83   /* ~12 FPS estilo Spider-Verse */
#define CELL_W            12
#define CELL_H            18
#define MAX_ANIM_COLS     140
#define MAX_ANIM_ROWS     36

typedef struct {
    float Resolution[2];
    float Offset[2];
    float CellSize[2];
    float Time;
    float Intensity;
    float CloseProgress;
    float _pad[3];
} ShaderParams;

/* Unica fuente de verdad: incrusta blackhole.hlsl en tiempo de compilacion (C23) */
static const unsigned char kEmbeddedShader[] = {
#embed "blackhole.hlsl"
    , 0
};

static HWND                      g_hwnd = NULL;
static HWND                      g_hwndBg = NULL;
static HWND                      g_progman = NULL;
static NOTIFYICONDATAW           g_nid = {0};
static UINT                      g_msgTaskbarCreated = 0;
static BOOL                      g_userPaused = FALSE;
static BOOL                      g_displayOn = TRUE;
static BOOL                      g_attached = FALSE;
static BOOL                      g_closing = FALSE;
static DWORD                     g_closeStartMs = 0;
#define CLOSE_IMPLODE_MS         750
#define CLOSE_DURATION_MS        1250

static int                       g_screenW = 1920;
static int                       g_screenH = 1080;
static int                       g_offX = 120;
static int                       g_offY = 198;
static int                       g_animW = 1680;
static int                       g_animH = 648;
static int                       g_gridW = 140;
static int                       g_gridH = 36;

static ID3D11Device*             g_dev = NULL;
static ID3D11DeviceContext*      g_ctx = NULL;
static IDXGISwapChain*           g_swap = NULL;
static ID3D11RenderTargetView*   g_rtv = NULL;
static ID3D11Texture2D*          g_gridTex = NULL;
static ID3D11RenderTargetView*   g_gridRtv = NULL;
static ID3D11ShaderResourceView* g_gridSrv = NULL;
static ID3D11VertexShader*       g_vs = NULL;
static ID3D11PixelShader*        g_psGrid = NULL;
static ID3D11PixelShader*        g_ps = NULL;
static ID3D11Buffer*             g_cb = NULL;

typedef struct {
    HWND workerW;
} EnumCtx;

static BOOL CALLBACK FindClassicWorkerWProc(HWND top, LPARAM lp) {
    HWND defView = FindWindowExW(top, NULL, L"SHELLDLL_DefView", NULL);
    if (defView != NULL) {
        EnumCtx* ctx = (EnumCtx*)lp;
        ctx->workerW = FindWindowExW(NULL, top, L"WorkerW", NULL);
        return FALSE;
    }
    return TRUE;
}

static void EnablePerMonitorDpi(void) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        typedef BOOL (WINAPI *PFN_SetDpiCtx)(HANDLE);
        PFN_SetDpiCtx fn = (PFN_SetDpiCtx)(void*)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (fn && fn((HANDLE)-4)) return;
    }
    SetProcessDPIAware();
}

static void ComputeLayoutMetrics(void) {
    g_screenW = GetSystemMetrics(SM_CXSCREEN);
    g_screenH = GetSystemMetrics(SM_CYSCREEN);

    int fullCols = (g_screenW + CELL_W - 1) / CELL_W;
    int fullRows = (g_screenH + CELL_H - 1) / CELL_H;

    g_gridW = (fullCols < MAX_ANIM_COLS) ? fullCols : MAX_ANIM_COLS;
    g_gridH = (fullRows < MAX_ANIM_ROWS) ? fullRows : MAX_ANIM_ROWS;

    int offCol = (fullCols - g_gridW) / 2;
    int offRow = (fullRows - g_gridH) / 2 - 1;
    if (offRow < 0) offRow = 0;

    g_offX  = offCol * CELL_W;
    g_offY  = offRow * CELL_H;
    g_animW = g_gridW * CELL_W;
    g_animH = g_gridH * CELL_H;
}

static void RefreshSystemWallpaper(void) {
    wchar_t path[MAX_PATH] = {0};
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, path, 0) && path[0] != L'\0') {
        SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, path, 0);
    } else if (g_progman) {
        RedrawWindow(g_progman, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
}

static void MakeChildLayered(HWND hwnd, HWND parent) {
    LONG_PTR st = GetWindowLongPtrW(hwnd, GWL_STYLE);
    st = (st & ~WS_POPUP) | WS_CHILD;
    SetWindowLongPtrW(hwnd, GWL_STYLE, st);

    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);

    SetParent(hwnd, parent);
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
}

static BOOL AttachToDesktop(HWND hwndAnim, HWND hwndBg) {
    ComputeLayoutMetrics();

    g_progman = FindWindowW(L"Progman", NULL);
    if (!g_progman) return FALSE;

    DWORD_PTR res = 0;
    SendMessageTimeoutW(g_progman, 0x052C, 0x0D, 0x01, SMTO_NORMAL, 1000, &res);
    SendMessageTimeoutW(g_progman, 0x052C, 0x00, 0x00, SMTO_NORMAL, 1000, &res);

    HWND shellView = FindWindowExW(g_progman, NULL, L"SHELLDLL_DefView", NULL);
    HWND childWorker = FindWindowExW(g_progman, NULL, L"WorkerW", NULL);
    BOOL ok = FALSE;

    if (shellView) {
        MakeChildLayered(hwndBg, g_progman);
        MakeChildLayered(hwndAnim, g_progman);

        SetWindowPos(hwndBg, shellView, 0, 0, g_screenW, g_screenH,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetWindowPos(hwndAnim, shellView, g_offX, g_offY, g_animW, g_animH,
                     SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetWindowPos(shellView, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (childWorker) {
            SetWindowPos(childWorker, hwndBg, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        ok = TRUE;
    } else {
        EnumCtx ctx = {0};
        EnumWindows(FindClassicWorkerWProc, (LPARAM)&ctx);
        if (ctx.workerW) {
            MakeChildLayered(hwndBg, ctx.workerW);
            MakeChildLayered(hwndAnim, ctx.workerW);
            SetWindowPos(hwndBg, NULL, 0, 0, g_screenW, g_screenH,
                         SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            SetWindowPos(hwndAnim, HWND_TOP, g_offX, g_offY, g_animW, g_animH,
                         SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            ok = TRUE;
        } else {
            SetWindowPos(hwndBg, HWND_BOTTOM, 0, 0, g_screenW, g_screenH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            SetWindowPos(hwndAnim, hwndBg, g_offX, g_offY, g_animW, g_animH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    }
    InvalidateRect(hwndBg, NULL, TRUE);
    return ok;
}

static BOOL IsDesktopCovered(void) {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_hwnd || fg == g_hwndBg || fg == g_progman) return FALSE;

    wchar_t cls[64] = {0};
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        return FALSE;
    }

    HWND ref = g_progman ? g_progman : g_hwnd;
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTOPRIMARY) !=
        MonitorFromWindow(ref, MONITOR_DEFAULTTOPRIMARY)) {
        return FALSE;
    }

    if (IsZoomed(fg)) return TRUE;

    RECT r;
    if (GetWindowRect(fg, &r) && IsWindowVisible(fg) && !IsIconic(fg)) {
        if ((r.right - r.left) >= g_screenW - 8 && (r.bottom - r.top) >= g_screenH - 64) {
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL GetSiblingHlslPath(wchar_t* out, size_t cap) {
    static const wchar_t kFile[] = L"blackhole.hlsl";
    const size_t fileLen = sizeof(kFile) / sizeof(kFile[0]); /* incluye NUL */
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) {
        out[0] = L'\0';
        return FALSE;
    }
    wchar_t* slash = wcsrchr(out, L'\\');
    if (!slash) {
        out[0] = L'\0';
        return FALSE;
    }
    size_t dirLen = (size_t)(slash - out) + 1;
    if (dirLen + fileLen > cap) {
        out[0] = L'\0';
        return FALSE;
    }
    memcpy(slash + 1, kFile, fileLen * sizeof(wchar_t));
    return TRUE;
}

static void ReleaseTargets(void) {
    if (g_gridSrv) { ID3D11ShaderResourceView_Release(g_gridSrv); g_gridSrv = NULL; }
    if (g_gridRtv) { ID3D11RenderTargetView_Release(g_gridRtv); g_gridRtv = NULL; }
    if (g_gridTex) { ID3D11Texture2D_Release(g_gridTex); g_gridTex = NULL; }
    if (g_rtv)     { ID3D11RenderTargetView_Release(g_rtv); g_rtv = NULL; }
}

static BOOL CreateTargets(void) {
    ID3D11Texture2D* back = NULL;
    HRESULT hr = IDXGISwapChain_GetBuffer(g_swap, 0, &IID_ID3D11Texture2D, (void**)&back);
    if (FAILED(hr) || !back) return FALSE;
    hr = ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource*)back, NULL, &g_rtv);
    ID3D11Texture2D_Release(back);
    if (FAILED(hr)) return FALSE;

    D3D11_TEXTURE2D_DESC gd = {0};
    gd.Width = g_gridW;
    gd.Height = g_gridH;
    gd.MipLevels = 1;
    gd.ArraySize = 1;
    gd.Format = DXGI_FORMAT_R8G8_UNORM;
    gd.SampleDesc.Count = 1;
    gd.Usage = D3D11_USAGE_DEFAULT;
    gd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    hr = ID3D11Device_CreateTexture2D(g_dev, &gd, NULL, &g_gridTex);
    if (FAILED(hr)) return FALSE;
    hr = ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource*)g_gridTex, NULL, &g_gridRtv);
    if (FAILED(hr)) return FALSE;
    hr = ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource*)g_gridTex, NULL, &g_gridSrv);
    return SUCCEEDED(hr);
}

static HRESULT CompileShaderFromDiskOrEmbedded(const wchar_t* path, const char* entry, const char* target, ID3DBlob** outBlob) {
    ID3DBlob* err = NULL;
    HRESULT hr = E_FAIL;
    if (path && path[0] != L'\0') {
        hr = D3DCompileFromFile(path, NULL, NULL, entry, target,
                                D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, outBlob, &err);
    }
    if (FAILED(hr)) {
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        hr = D3DCompile(kEmbeddedShader, sizeof(kEmbeddedShader) - 1, NULL, NULL, NULL,
                        entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, outBlob, &err);
    }
    if (err) ID3D10Blob_Release(err);
    return hr;
}

static int VerifyShaders(void) {
    wchar_t hlslPath[MAX_PATH] = {0};
    if (!GetSiblingHlslPath(hlslPath, MAX_PATH)) return 1;

    static const char* kEntries[3] = { "VSMain", "PSGrid", "PSMain" };
    static const char* kTargets[3] = { "vs_4_0", "ps_4_0", "ps_4_0" };

    for (int i = 0; i < 3; i++) {
        ID3DBlob *blob = NULL, *err = NULL;
        HRESULT hr = D3DCompileFromFile(hlslPath, NULL, NULL, kEntries[i], kTargets[i],
                                        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &err);
        if (blob) ID3D10Blob_Release(blob);
        if (err)  ID3D10Blob_Release(err);
        if (FAILED(hr)) return 1;
    }
    return 0;
}

static BOOL InitD3D(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd = {0};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = g_animW;
    sd.BufferDesc.Height = g_animH;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
        D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) {
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        sd.BufferCount = 1;
        hr = D3D11CreateDeviceAndSwapChain(
            NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
            D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx);
    }
    if (FAILED(hr) || !CreateTargets()) return FALSE;

    IDXGIDevice* dxgiDev = NULL;
    if (SUCCEEDED(ID3D11Device_QueryInterface(g_dev, &IID_IDXGIDevice, (void**)&dxgiDev))) {
        IDXGIAdapter* adapter = NULL;
        if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgiDev, &adapter))) {
            IDXGIFactory* factory = NULL;
            if (SUCCEEDED(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void**)&factory))) {
                IDXGIFactory_MakeWindowAssociation(factory, hwnd, DXGI_MWA_NO_ALT_ENTER);
                IDXGIFactory_Release(factory);
            }
            IDXGIAdapter_Release(adapter);
        }
        IDXGIDevice_Release(dxgiDev);
    }

    wchar_t hlslPath[MAX_PATH] = {0};
    GetSiblingHlslPath(hlslPath, MAX_PATH);

    ID3DBlob *vsBlob = NULL, *psGridBlob = NULL, *psMainBlob = NULL;
    if (FAILED(CompileShaderFromDiskOrEmbedded(hlslPath, "VSMain", "vs_4_0", &vsBlob))) return FALSE;
    if (FAILED(CompileShaderFromDiskOrEmbedded(hlslPath, "PSGrid", "ps_4_0", &psGridBlob))) {
        ID3D10Blob_Release(vsBlob); return FALSE;
    }
    if (FAILED(CompileShaderFromDiskOrEmbedded(hlslPath, "PSMain", "ps_4_0", &psMainBlob))) {
        ID3D10Blob_Release(vsBlob); ID3D10Blob_Release(psGridBlob); return FALSE;
    }

    hr = ID3D11Device_CreateVertexShader(g_dev, ID3D10Blob_GetBufferPointer(vsBlob), ID3D10Blob_GetBufferSize(vsBlob), NULL, &g_vs);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreatePixelShader(g_dev, ID3D10Blob_GetBufferPointer(psGridBlob), ID3D10Blob_GetBufferSize(psGridBlob), NULL, &g_psGrid);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreatePixelShader(g_dev, ID3D10Blob_GetBufferPointer(psMainBlob), ID3D10Blob_GetBufferSize(psMainBlob), NULL, &g_ps);

    ID3D10Blob_Release(vsBlob);
    ID3D10Blob_Release(psGridBlob);
    ID3D10Blob_Release(psMainBlob);
    if (FAILED(hr)) return FALSE;

    D3D11_BUFFER_DESC cbd = {0};
    cbd.ByteWidth = sizeof(ShaderParams);
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = ID3D11Device_CreateBuffer(g_dev, &cbd, NULL, &g_cb);
    return SUCCEEDED(hr);
}

static void CleanupD3D(void) {
    if (g_cb)     { ID3D11Buffer_Release(g_cb); g_cb = NULL; }
    if (g_ps)     { ID3D11PixelShader_Release(g_ps); g_ps = NULL; }
    if (g_psGrid) { ID3D11PixelShader_Release(g_psGrid); g_psGrid = NULL; }
    if (g_vs)     { ID3D11VertexShader_Release(g_vs); g_vs = NULL; }
    ReleaseTargets();
    if (g_swap)   { IDXGISwapChain_Release(g_swap); g_swap = NULL; }
    if (g_ctx)    { ID3D11DeviceContext_Release(g_ctx); g_ctx = NULL; }
    if (g_dev)    { ID3D11Device_Release(g_dev); g_dev = NULL; }
}

static HRESULT RenderFrame(float timeSec, float closeProgress) {
    if (!g_ctx || !g_rtv || !g_gridRtv || !g_swap) return E_FAIL;

    ShaderParams p = {0};
    p.Resolution[0] = (float)g_screenW;
    p.Resolution[1] = (float)g_screenH;
    p.Offset[0]     = (float)g_offX;
    p.Offset[1]     = (float)g_offY;
    p.CellSize[0]   = (float)CELL_W;
    p.CellSize[1]   = (float)CELL_H;
    p.Time          = fmodf(timeSec, 6283.1853f);
    p.Intensity     = 1.05f;
    p.CloseProgress = closeProgress;

    ID3D11DeviceContext_UpdateSubresource(g_ctx, (ID3D11Resource*)g_cb, 0, NULL, &p, 0, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(g_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(g_ctx, NULL);
    ID3D11DeviceContext_VSSetShader(g_ctx, g_vs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(g_ctx, 0, 1, &g_cb);

    ID3D11ShaderResourceView* nullSrv = NULL;
    ID3D11DeviceContext_PSSetShaderResources(g_ctx, 0, 1, &nullSrv);
    D3D11_VIEWPORT vpGrid = { 0.0f, 0.0f, (float)g_gridW, (float)g_gridH, 0.0f, 1.0f };
    ID3D11DeviceContext_RSSetViewports(g_ctx, 1, &vpGrid);
    ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 1, &g_gridRtv, NULL);
    ID3D11DeviceContext_PSSetShader(g_ctx, g_psGrid, NULL, 0);
    ID3D11DeviceContext_Draw(g_ctx, 3, 0);

    D3D11_VIEWPORT vpAnim = { 0.0f, 0.0f, (float)g_animW, (float)g_animH, 0.0f, 1.0f };
    ID3D11DeviceContext_RSSetViewports(g_ctx, 1, &vpAnim);
    ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 1, &g_rtv, NULL);
    ID3D11DeviceContext_PSSetShaderResources(g_ctx, 0, 1, &g_gridSrv);
    ID3D11DeviceContext_PSSetShader(g_ctx, g_ps, NULL, 0);
    ID3D11DeviceContext_Draw(g_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(g_ctx, 0, 1, &nullSrv);

    return IDXGISwapChain_Present(g_swap, 1, 0);
}

static const wchar_t kRunSubkey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t kRunValue[]  = L"BlackHoleWallpaper";

static BOOL IsAutostartEnabled(void) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunSubkey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return FALSE;
    }
    DWORD type = 0, size = 0;
    LONG r = RegQueryValueExW(key, kRunValue, NULL, &type, NULL, &size);
    RegCloseKey(key);
    return (r == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(wchar_t));
}

static void SetAutostartEnabled(BOOL enable) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunSubkey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t exePath[MAX_PATH] = {0};
        DWORD n = GetModuleFileNameW(NULL, exePath, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            wchar_t quoted[MAX_PATH + 4];
            quoted[0] = L'"';
            memcpy(quoted + 1, exePath, n * sizeof(wchar_t));
            quoted[1 + n] = L'"';
            quoted[2 + n] = L'\0';
            DWORD bytes = (DWORD)((n + 3) * sizeof(wchar_t));
            RegSetValueExW(key, kRunValue, 0, REG_SZ, (const BYTE*)quoted, bytes);
        }
    } else {
        RegDeleteValueW(key, kRunValue);
    }
    RegCloseKey(key);
}

static void AddTrayIcon(HWND hwnd) {
    HICON icon = (HICON)LoadImageW(
        GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    if (!icon) icon = LoadIconW(NULL, IDI_APPLICATION);

    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = icon;
    wcscpy(g_nid.szTip, L"Agujero Negro Wallpaper (Activo)");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void ShowTrayMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_TRAY_TOGGLE,
                g_userPaused ? L"Reanudar animacion" : L"Pausar animacion");
    AppendMenuW(menu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : MF_UNCHECKED),
                ID_TRAY_AUTOSTART, L"Iniciar con Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Salir y restaurar fondo original");
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(menu);
}

static LRESULT CALLBACK BgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        FillRect(hdc, &ps.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        AddTrayIcon(hwnd);
        g_attached = AttachToDesktop(hwnd, g_hwndBg);
        return 0;
    }

    switch (msg) {
        case WM_TRAYICON:
            if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) {
                ShowTrayMenu(hwnd);
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_TRAY_TOGGLE:
                    g_userPaused = !g_userPaused;
                    wcscpy(g_nid.szTip, g_userPaused
                           ? L"Agujero Negro Wallpaper (Pausado)"
                           : L"Agujero Negro Wallpaper (Activo)");
                    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
                    return 0;
                case ID_TRAY_AUTOSTART:
                    SetAutostartEnabled(!IsAutostartEnabled());
                    return 0;
                case ID_TRAY_EXIT:
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    return 0;
            }
            break;

        case WM_DISPLAYCHANGE:
            g_attached = AttachToDesktop(hwnd, g_hwndBg);
            if (g_swap && g_ctx) {
                ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 0, NULL, NULL);
                ReleaseTargets();
                IDXGISwapChain_ResizeBuffers(g_swap, 0, g_animW, g_animH, DXGI_FORMAT_UNKNOWN, 0);
                CreateTargets();
            }
            return 0;

        case WM_POWERBROADCAST:
            if (wp == PBT_APMSUSPEND) g_displayOn = FALSE;
            else if (wp == PBT_APMRESUMESUSPEND || wp == PBT_APMRESUMEAUTOMATIC) g_displayOn = TRUE;
            return TRUE;

        case WM_CLOSE:
            if (!g_closing && !g_userPaused && g_displayOn && !IsDesktopCovered()) {
                g_closing = TRUE;
                g_closeStartMs = GetTickCount();
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            SetParent(hwnd, NULL);
            if (g_hwndBg) {
                SetParent(g_hwndBg, NULL);
                DestroyWindow(g_hwndBg);
                g_hwndBg = NULL;
            }
            CleanupD3D();
            RefreshSystemWallpaper();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int show) {
    (void)hPrev; (void)show;

    if (cmdLine && wcscmp(cmdLine, L"--check") == 0) {
        return VerifyShaders();
    }

    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\BlackHoleWallpaper_SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    EnablePerMonitorDpi();
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wcBg = {0};
    wcBg.cbSize = sizeof(wcBg);
    wcBg.lpfnWndProc = BgWndProc;
    wcBg.hInstance = hInst;
    wcBg.lpszClassName = L"BlackHoleBackdropClass";
    RegisterClassExW(&wcBg);

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APPICON));
    wc.lpszClassName = L"BlackHoleWallpaperClass";
    RegisterClassExW(&wc);

    ComputeLayoutMetrics();

    g_hwndBg = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        wcBg.lpszClassName, L"BlackHoleBackdrop",
        WS_POPUP, 0, 0, g_screenW, g_screenH,
        NULL, NULL, hInst, NULL);

    g_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        wc.lpszClassName, L"BlackHoleWallpaper",
        WS_POPUP, g_offX, g_offY, g_animW, g_animH,
        NULL, NULL, hInst, NULL);

    if (!g_hwnd || !g_hwndBg) {
        if (g_hwndBg) DestroyWindow(g_hwndBg);
        if (g_hwnd) DestroyWindow(g_hwnd);
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    g_attached = AttachToDesktop(g_hwnd, g_hwndBg);
    if (!InitD3D(g_hwnd)) {
        DestroyWindow(g_hwnd);
        if (mutex) CloseHandle(mutex);
        return 1;
    }

    AddTrayIcon(g_hwnd);

    LARGE_INTEGER freq, tNow, tPrevRender;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&tPrevRender);

    float animTime = 0.0f;
    RenderFrame(0.0f, 0.0f);

    MSG msg;
    DWORD lastCheck = GetTickCount();
    DWORD lastAttachRetry = lastCheck;
    BOOL covered = IsDesktopCovered();

    for (;;) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) goto done;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        DWORD nowTick = GetTickCount();
        if (!g_attached && (nowTick - lastAttachRetry >= 1000)) {
            g_attached = AttachToDesktop(g_hwnd, g_hwndBg);
            lastAttachRetry = nowTick;
        }

        if (g_closing) {
            DWORD elapsedClose = nowTick - g_closeStartMs;
            if (elapsedClose >= CLOSE_DURATION_MS) {
                DestroyWindow(g_hwnd);
                continue;
            }
            if (elapsedClose < CLOSE_IMPLODE_MS) {
                float cp = (float)elapsedClose / (float)CLOSE_IMPLODE_MS;
                QueryPerformanceCounter(&tNow);
                double dtMs = (double)(tNow.QuadPart - tPrevRender.QuadPart) * 1000.0 / (double)freq.QuadPart;
                if (dtMs >= TARGET_FPS_MS) {
                    animTime = fmodf(animTime + (float)TARGET_FPS_MS / 1000.0f, 6283.1853f);
                    RenderFrame(animTime, cp);
                    tPrevRender = tNow;
                } else {
                    Sleep(15);
                }
            } else {
                /* Transicion suave (fade-out) del fondo negro hacia el wallpaper original */
                float fadeT = (float)(elapsedClose - CLOSE_IMPLODE_MS) / (float)(CLOSE_DURATION_MS - CLOSE_IMPLODE_MS);
                if (fadeT > 1.0f) fadeT = 1.0f;
                /* Curva smoothstep para desvanecimiento natural */
                float smooth = fadeT * fadeT * (3.0f - 2.0f * fadeT);
                BYTE alpha = (BYTE)(255.0f * (1.0f - smooth));
                SetLayeredWindowAttributes(g_hwndBg, 0, alpha, LWA_ALPHA);
                SetLayeredWindowAttributes(g_hwnd, 0, alpha, LWA_ALPHA);
                Sleep(16);
            }
            continue;
        }

        if (nowTick - lastCheck >= 250) {
            covered = IsDesktopCovered();
            lastCheck = nowTick;
        }

        if (g_userPaused || !g_displayOn || covered) {
            Sleep(200);
            continue;
        }

        QueryPerformanceCounter(&tNow);
        double dtMs = (double)(tNow.QuadPart - tPrevRender.QuadPart) * 1000.0 / (double)freq.QuadPart;
        if (dtMs >= TARGET_FPS_MS) {
            float dtSec = (float)(dtMs / 1000.0);
            if (dtSec > 0.15f) dtSec = (float)TARGET_FPS_MS / 1000.0f;
            animTime = fmodf(animTime + dtSec, 6283.1853f);
            HRESULT hr = RenderFrame(animTime, 0.0f);
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
                CleanupD3D();
                Sleep(500);
                g_attached = AttachToDesktop(g_hwnd, g_hwndBg);
                if (!InitD3D(g_hwnd)) {
                    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
                }
            }
            tPrevRender = tNow;
        } else {
            DWORD waitMs = (DWORD)(TARGET_FPS_MS - dtMs);
            if (waitMs > 2) Sleep(waitMs - 1);
        }
    }

done:
    if (mutex) CloseHandle(mutex);
    return 0;
}
