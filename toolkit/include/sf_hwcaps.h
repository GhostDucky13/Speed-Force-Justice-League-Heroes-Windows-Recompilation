/*
 * sf_hwcaps.h - what this PC's graphics card can run, for the settings that
 * depend on it (Speed Force 2.1.3 / 3.0.3).
 *
 * Used by the launcher (to offer only the values that work) and by the game
 * at start (to turn off or lower a value the config file asks for that the
 * card cannot run, with one log line saying why). Windows only; everything
 * is loaded at run time, so nothing new is linked.
 *
 *   DLSS   an NVIDIA RTX card (tensor cores): vendor 0x10DE and "RTX" in the
 *          adapter's name. GTX cards (the GTX 16 series too) cannot run it.
 *   FSR    a Direct3D 12 card with shader model 6.2 (the FidelityFX DX12
 *          upscaler's minimum).
 *   XeSS   a Direct3D 12 card with shader model 6.4 (XeSS's DP4a path).
 *   Resolution scale: the render target and its helpers grow with the
 *          square of the scale; 4x (5120x2880) is kept for cards with at
 *          least 5.5 GB of video memory and 3x for at least 2.5 GB.
 *
 * Under Wine / Proton the same questions go to DXVK and vkd3d-proton, which
 * answer for the real card (DLSS also needs PROTON_ENABLE_NVAPI=1 there, as
 * the Linux launcher sets for it).
 */
#ifndef SF_HWCAPS_H
#define SF_HWCAPS_H

#ifdef _WIN32
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <dxgi.h>
#include <d3d12.h>
#include <wchar.h>
#include <string.h>

typedef struct sf_hw {
    int probed;                 /* 1 once sf_hw_probe ran; 0 = nothing known, allow all */
    UINT vendor;                /* 0x10DE NVIDIA, 0x1002 AMD, 0x8086 Intel */
    unsigned long long vram;    /* dedicated video memory, bytes */
    int sm;                     /* highest D3D12 shader model as 0x60..0x6F, 0 = no D3D12 */
    wchar_t name[128];
} sf_hw;

/* The first adapter (the one the game's device is made on). */
static int sf_hw_probe(sf_hw *h)
{
    typedef HRESULT (WINAPI *create_factory_fn)(REFIID, void **);
    typedef HRESULT (WINAPI *create_d3d12_fn)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
    static const GUID iid_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
    static const GUID iid_device = {0x189819f1, 0x1db6, 0x4b57, {0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7}};
    HMODULE dxgi, d12;
    create_factory_fn cf;
    IDXGIFactory1 *f = NULL;
    IDXGIAdapter1 *a = NULL;
    DXGI_ADAPTER_DESC1 d;

    memset(h, 0, sizeof *h);
    dxgi = LoadLibraryW(L"dxgi.dll");
    cf = dxgi ? (create_factory_fn)(void (*)(void))GetProcAddress(dxgi, "CreateDXGIFactory1") : NULL;
    if (!cf || FAILED(cf(&iid_factory1, (void **)&f)) || !f)
        return 0;
    if (FAILED(IDXGIFactory1_EnumAdapters1(f, 0, &a)) || !a
            || FAILED(IDXGIAdapter1_GetDesc1(a, &d))) {
        if (a) IDXGIAdapter1_Release(a);
        IDXGIFactory1_Release(f);
        return 0;
    }
    h->probed = 1;
    h->vendor = d.VendorId;
    h->vram = (unsigned long long)d.DedicatedVideoMemory;
    wcsncpy(h->name, d.Description, 127);
    d12 = LoadLibraryW(L"d3d12.dll");
    if (d12) {
        create_d3d12_fn cd = (create_d3d12_fn)(void (*)(void))GetProcAddress(d12, "D3D12CreateDevice");
        ID3D12Device *dev = NULL;
        if (cd && SUCCEEDED(cd((IUnknown *)a, D3D_FEATURE_LEVEL_11_0, &iid_device, (void **)&dev)) && dev) {
            static const int models[] = {0x67, 0x66, 0x65, 0x64, 0x63, 0x62, 0x61, 0x60};
            size_t i;
            for (i = 0; i < sizeof models / sizeof models[0]; i++) {
                D3D12_FEATURE_DATA_SHADER_MODEL sm;
                sm.HighestShaderModel = (D3D_SHADER_MODEL)models[i];
                if (SUCCEEDED(ID3D12Device_CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL,
                                                               &sm, sizeof sm))) {
                    h->sm = (int)sm.HighestShaderModel;
                    break;
                }
            }
            ID3D12Device_Release(dev);
        }
    }
    IDXGIAdapter1_Release(a);
    IDXGIFactory1_Release(f);
    return 1;
}

/* Upscaler ("dlss", "fsr", "xess"): 1 if the card can run it, else 0 and why. */
static int sf_hw_upscaler_ok(const sf_hw *h, const char *mode, const char **why)
{
    *why = "";
    if (!h->probed || !mode)
        return 1;
    if (!_stricmp(mode, "dlss")) {
        if (h->vendor != 0x10DE || !wcsstr(h->name, L"RTX")) {
            *why = "DLSS needs an NVIDIA RTX graphics card";
            return 0;
        }
    } else if (!_stricmp(mode, "fsr")) {
        if (h->sm < 0x62) {
            *why = "FSR needs a Direct3D 12 graphics card with shader model 6.2";
            return 0;
        }
    } else if (!_stricmp(mode, "xess")) {
        if (h->sm < 0x64) {
            *why = "XeSS needs a Direct3D 12 graphics card with shader model 6.4";
            return 0;
        }
    }
    return 1;
}

/* The highest resolution scale this card's video memory is kept to. */
static int sf_hw_max_scale(const sf_hw *h)
{
    const unsigned long long gb = 1024ull * 1024ull * 1024ull;
    if (!h->probed || h->vram == 0)
        return 4;
    if (h->vram >= gb * 11 / 2)
        return 4;
    if (h->vram >= gb * 5 / 2)
        return 3;
    return 2;
}
#endif /* _WIN32 */

#endif /* SF_HWCAPS_H */
