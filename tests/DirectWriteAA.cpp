#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include "../dwaa.h"

using Microsoft::WRL::ComPtr;
using namespace DWriteAA;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Failed line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define OK(x) CHECK(SUCCEEDED(x))

static void CheckTexture(IDWriteFactory* factory)
{
	ComPtr<IDWriteFontCollection> fonts;
	OK(factory->GetSystemFontCollection(&fonts));
	UINT32 index;
	BOOL exists;
	OK(fonts->FindFamilyName(L"Segoe UI", &index, &exists));
	CHECK(exists);
	ComPtr<IDWriteFontFamily> family;
	OK(fonts->GetFontFamily(index, &family));
	ComPtr<IDWriteFont> font;
	OK(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
		DWRITE_FONT_STYLE_NORMAL, &font));
	ComPtr<IDWriteFontFace> face;
	OK(font->CreateFontFace(&face));
	UINT32 codepoint = L'A';
	UINT16 glyph;
	OK(face->GetGlyphIndices(&codepoint, 1, &glyph));
	FLOAT advance = 23;
	DWRITE_GLYPH_OFFSET offset = {};
	DWRITE_GLYPH_RUN run = { face.Get(), 23, 1, &glyph, &advance, &offset, FALSE, 0 };
	ComPtr<IDWriteGlyphRunAnalysis> analysis;
	OK(factory->CreateGlyphRunAnalysis(&run, 1, nullptr, DWRITE_RENDERING_MODE_NATURAL,
		DWRITE_MEASURING_MODE_NATURAL, 0, 25, &analysis));
	RECT bounds;
	const auto type = DWRITE_TEXTURE_CLEARTYPE_3x1;
	OK(analysis->GetAlphaTextureBounds(type, &bounds));
	CHECK(bounds.right > bounds.left && bounds.bottom > bounds.top);
	const UINT32 size = 3 * (bounds.right - bounds.left) * (bounds.bottom - bounds.top);
	std::vector<BYTE> pixels(size);
	OK(analysis->CreateAlphaTexture(type, &bounds, pixels.data(), size));
	ApplyMask(Gray, type, &bounds, pixels.data(), size);
	bool smooth = false;
	for (UINT32 i = 0; i < size; i += 3) {
		CHECK(pixels[i] == pixels[i+1] && pixels[i] == pixels[i+2]);
		smooth |= pixels[i] > 0 && pixels[i] < 255;
	}
	CHECK(smooth);
	ApplyMask(Mono, type, &bounds, pixels.data(), size);
	for (BYTE b : pixels)
		CHECK(b == 0 || b == 255);
}

static void CheckModes(DWRITE_RENDERING_MODE1 input)
{
	ComPtr<IDWriteFactory3> dw;
	OK(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory3),
		reinterpret_cast<IUnknown**>(dw.GetAddressOf())));
	CheckTexture(dw.Get());
	ComPtr<IDWriteRenderingParams3> params;
	OK(dw->CreateCustomRenderingParams(1.9f, .3f, .6f, .7f, DWRITE_PIXEL_GEOMETRY_RGB,
		input, DWRITE_GRID_FIT_MODE_DISABLED, &params));
	ComPtr<IWICImagingFactory> wic;
	OK(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
	ComPtr<IWICBitmap> bitmap;
	OK(wic->CreateBitmap(180, 60, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
	ComPtr<ID2D1Factory> factory;
	OK(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
	ComPtr<ID2D1RenderTarget> rt;
	OK(factory->CreateWicBitmapRenderTarget(bitmap.Get(),
		D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE), &rt));
	ComPtr<ID2D1SolidColorBrush> black;
	OK(rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &black));
	ComPtr<IDWriteTextFormat> format;
	OK(dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
		DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 23, L"en-US", &format));

	CHECK(Parse(nullptr) == Inherit && Parse(L"") == Inherit && Parse(L"  ") == Inherit);
	CHECK(Parse(L"abc") == Inherit && Parse(L"0x") == Inherit && Parse(L"9") == Inherit);
	CHECK(Parse(L"-3") == Inherit && Parse(L" 0 ") == Gray);
	const D2D1_TEXT_ANTIALIAS_MODE gray = D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE;
	const D2D1_TEXT_ANTIALIAS_MODE lcd = D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE;
	const D2D1_TEXT_ANTIALIAS_MODE modes[] = { D2D1_TEXT_ANTIALIAS_MODE_ALIASED,
		gray, gray, lcd, lcd, lcd, lcd, gray, lcd, D2D1_TEXT_ANTIALIAS_MODE_DEFAULT };
	for (int i = -1; i <= 8; ++i) {
		auto mode = Parse(std::to_wstring(i).c_str());
		CHECK(mode == i && TextMode(mode) == modes[i+1]);
		const bool bgr = i == 3 || i == 5;
		CHECK(Geometry(mode) == (bgr ? DWRITE_PIXEL_GEOMETRY_BGR :
			(i == 2 || i == 4 ? DWRITE_PIXEL_GEOMETRY_RGB : DWRITE_PIXEL_GEOMETRY_FLAT)));
		ComPtr<IDWriteRenderingParams3> copy;
		copy.Attach(WithAntialias(mode, dw.Get(), params.Get()));
		const auto expectedRendering = mode == SystemDefault ? input : mode == Mono ?
			DWRITE_RENDERING_MODE1_ALIASED : input == DWRITE_RENDERING_MODE1_ALIASED ?
			DWRITE_RENDERING_MODE1_DEFAULT : input;
		CHECK(bool(copy) == (bgr || input != expectedRendering));
		auto current = copy ? copy.Get() : params.Get();
		CHECK(current->GetGamma() == 1.9f && current->GetEnhancedContrast() == .3f &&
			current->GetGrayscaleEnhancedContrast() == .6f && current->GetClearTypeLevel() == .7f &&
			current->GetGridFitMode() == DWRITE_GRID_FIT_MODE_DISABLED &&
			current->GetRenderingMode1() == expectedRendering &&
			current->GetPixelGeometry() == (bgr ? DWRITE_PIXEL_GEOMETRY_BGR : DWRITE_PIXEL_GEOMETRY_RGB));
		rt->SetTextAntialiasMode(TextMode(mode));
		CHECK(rt->GetTextAntialiasMode() == modes[i+1]);
		rt->SetTextRenderingParams(current);
		rt->BeginDraw();
		rt->Clear(D2D1::ColorF(D2D1::ColorF::White));
		rt->DrawText(L"MacType", 7, format.Get(), D2D1::RectF(0, 0, 180, 60), black.Get());
		OK(rt->EndDraw());
		BYTE pixels[180 * 60 * 4];
		OK(bitmap->CopyPixels(nullptr, 180 * 4, sizeof(pixels), pixels));
		bool ink = false;
		for (size_t j = 0; j < sizeof(pixels); j += 4) {
			ink |= pixels[j] != 255;
			if (TextMode(mode) == gray)
				CHECK(pixels[j] == pixels[j+1] && pixels[j] == pixels[j+2]);
			if (mode == Mono)
				CHECK(pixels[j] == 0 || pixels[j] == 255);
		}
		CHECK(ink);
		RECT bounds = { -1, 0, 1, 1 };
		BYTE data[] = { 0, 30, 60, 150, 180, 210, 7 };
		ApplyMask(mode, DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds, data, 5);
		CHECK(data[1] == 30);
		ApplyMask(mode, DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds, data, 7);
		CHECK(data[6] == 7);
		if (mode == Mono)
			CHECK(data[1] == 0 && data[4] == 255);
		else if (TextMode(mode) == gray)
			CHECK(data[0] == 30 && data[2] == 30 && data[3] == 180 && data[5] == 180);
		else
			CHECK(data[0] == 0 && data[2] == 60 && data[4] == 180);
		printf("mode %d OK\n", i);
	}
}

int main()
{
	OK(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
	if (GetModuleHandleW(L"MacType64.Core.dll") || GetModuleHandleW(L"MacType.Core.dll"))
		printf("Existing MacType detected; standalone tests are not isolated.\n");
	CheckModes(DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC);
	CheckModes(DWRITE_RENDERING_MODE1_ALIASED);
	CoUninitialize();
}
