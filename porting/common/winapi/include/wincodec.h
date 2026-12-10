// Win32 compatibility layer: <wincodec.h>. The WIC calls of msi/Preview.cpp (a BMP of the Binary table converted to
// PNG): src/Wic.cpp implements them with a BMP reader and a PNG writer (choc_zlib.h).
#pragma once

#include "objbase.h"

typedef GUID WICPixelFormatGUID;
typedef const GUID& REFWICPixelFormatGUID;

enum WICDecodeOptions { WICDecodeMetadataCacheOnDemand = 0, WICDecodeMetadataCacheOnLoad = 1 };
enum WICBitmapEncoderCacheOption { WICBitmapEncoderCacheInMemory = 0, WICBitmapEncoderCacheTempFile = 1, WICBitmapEncoderNoCache = 2 };

struct IPropertyBag2;
struct IWICPalette;

inline constexpr GUID CLSID_WICImagingFactory{0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
inline constexpr GUID GUID_ContainerFormatPng{0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
inline constexpr GUID GUID_WICPixelFormat24bppBGR{0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0c}};

struct IWICStream : IStream {
    static constexpr GUID iid{0x135ff860, 0x22b7, 0x4ddf, {0xb0, 0xf6, 0x21, 0x8f, 0x4f, 0x29, 0x9a, 0x43}};
    virtual HRESULT InitializeFromMemory(BYTE* buffer, DWORD size) = 0;
};

struct IWICBitmapSource : IUnknown {
    static constexpr GUID iid{0x00000120, 0xa8f2, 0x4877, {0xba, 0x0a, 0xfd, 0x2b, 0x66, 0x45, 0xfb, 0x94}};
    virtual HRESULT GetSize(UINT* width, UINT* height) = 0;
};

struct IWICBitmapFrameDecode : IWICBitmapSource {
    static constexpr GUID iid{0x3b16811b, 0x6a43, 0x4ec9, {0xa8, 0x13, 0x3d, 0x93, 0x0c, 0x13, 0xb9, 0x40}};
};

struct IWICBitmapDecoder : IUnknown {
    static constexpr GUID iid{0x9edde9e7, 0x8dee, 0x47ea, {0x99, 0xdf, 0xe6, 0xfa, 0xf2, 0xed, 0x44, 0xbf}};
    virtual HRESULT GetFrame(UINT index, IWICBitmapFrameDecode** frame) = 0;
};

struct IWICBitmapFrameEncode : IUnknown {
    static constexpr GUID iid{0x00000105, 0xa8f2, 0x4877, {0xba, 0x0a, 0xfd, 0x2b, 0x66, 0x45, 0xfb, 0x94}};
    virtual HRESULT Initialize(IPropertyBag2* options) = 0;
    virtual HRESULT SetSize(UINT width, UINT height) = 0;
    virtual HRESULT SetPixelFormat(WICPixelFormatGUID* format) = 0;
    virtual HRESULT WriteSource(IWICBitmapSource* source, const void* rect) = 0;
    virtual HRESULT Commit() = 0;
};

struct IWICBitmapEncoder : IUnknown {
    static constexpr GUID iid{0x00000103, 0xa8f2, 0x4877, {0xba, 0x0a, 0xfd, 0x2b, 0x66, 0x45, 0xfb, 0x94}};
    virtual HRESULT Initialize(IStream* stream, WICBitmapEncoderCacheOption option) = 0;
    virtual HRESULT CreateNewFrame(IWICBitmapFrameEncode** frame, IPropertyBag2** options) = 0;
    virtual HRESULT Commit() = 0;
};

struct IWICImagingFactory : IUnknown {
    static constexpr GUID iid{0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
    virtual HRESULT CreateDecoderFromStream(IStream* stream, const GUID* vendor, WICDecodeOptions options,
                                            IWICBitmapDecoder** decoder) = 0;
    virtual HRESULT CreateEncoder(REFGUID containerFormat, const GUID* vendor, IWICBitmapEncoder** encoder) = 0;
    virtual HRESULT CreateStream(IWICStream** stream) = 0;
};
