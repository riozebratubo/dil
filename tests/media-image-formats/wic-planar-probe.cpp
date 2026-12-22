// Probe: does WIC's HEIF decoder hand out planar YCbCr (IWICPlanarBitmapSourceTransform),
// and what does it say about the frame (pixel format, size)? Kept as a record of what
// the HEIF Image Extensions can do on this machine.
//
//   cl /nologo /EHsc /std:c++17 wic-planar-probe.cpp windowscodecs.lib ole32.lib
//   wic-planar-probe <file.heic>

#include <windows.h>
#include <wincodec.h>
#include <stdio.h>
#include <vector>

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* f = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    wchar_t path[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, path, MAX_PATH);
    IWICBitmapDecoder* d = nullptr;
    HRESULT hr = f->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d);
    printf("decoder %08lx\n", hr);
    if (FAILED(hr))
        return 1;
    GUID cf{};
    d->GetContainerFormat(&cf);
    printf("container {%08lx-...}\n", cf.Data1);
    UINT count = 0;
    d->GetFrameCount(&count);
    printf("frames %u\n", count);
    IWICBitmapFrameDecode* fr = nullptr;
    d->GetFrame(0, &fr);
    UINT w = 0, h = 0;
    fr->GetSize(&w, &h);
    WICPixelFormatGUID pf{};
    fr->GetPixelFormat(&pf);
    printf("size %ux%u pixel format {%08lx-%04x-%04x-...} (32bppBGRA %08lx, 32bppPBGRA %08lx)\n", w, h, pf.Data1,
           pf.Data2, pf.Data3, GUID_WICPixelFormat32bppBGRA.Data1, GUID_WICPixelFormat32bppPBGRA.Data1);

    IWICPlanarBitmapSourceTransform* planar = nullptr;
    hr = fr->QueryInterface(IID_PPV_ARGS(&planar));
    printf("planar interface %08lx\n", hr);
    if (SUCCEEDED(planar ? S_OK : E_FAIL))
    {
        const WICPixelFormatGUID fmts[2] = { GUID_WICPixelFormat8bppY, GUID_WICPixelFormat16bppCbCr };
        WICBitmapPlaneDescription desc[2]{};
        UINT pw = w, ph = h;
        BOOL ok = FALSE;
        hr = planar->DoesSupportTransform(&pw, &ph, WICBitmapTransformRotate0, WICPlanarOptionsDefault, fmts, desc, 2, &ok);
        printf("8bppY + 16bppCbCr: %08lx supported %d, planes %ux%u and %ux%u\n", hr, ok, desc[0].Width, desc[0].Height,
               desc[1].Width, desc[1].Height);
        const WICPixelFormatGUID fmts3[3] = { GUID_WICPixelFormat8bppY, GUID_WICPixelFormat8bppCb, GUID_WICPixelFormat8bppCr };
        WICBitmapPlaneDescription desc3[3]{};
        hr = planar->DoesSupportTransform(&pw, &ph, WICBitmapTransformRotate0, WICPlanarOptionsDefault, fmts3, desc3, 3, &ok);
        printf("8bppY + Cb + Cr: %08lx supported %d\n", hr, ok);
    }

    IWICMetadataQueryReader* q = nullptr;
    if (SUCCEEDED(fr->GetMetadataQueryReader(&q)))
    {
        IEnumString* e = nullptr;
        if (SUCCEEDED(q->GetEnumerator(&e)))
        {
            LPOLESTR s = nullptr;
            ULONG n = 0;
            while (e->Next(1, &s, &n) == S_OK)
            {
                wprintf(L"metadata %ls\n", s);
                CoTaskMemFree(s);
            }
        }
        PROPVARIANT v;
        PropVariantInit(&v);
        hr = q->GetMetadataByName(L"System.Photo.Orientation", &v);
        printf("orientation %08lx vt %u value %u\n", hr, v.vt, v.vt == VT_UI2 ? v.uiVal : 0);
    }
    return 0;
}
